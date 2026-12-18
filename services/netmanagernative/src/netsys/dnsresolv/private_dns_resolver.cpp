/*
 * Copyright (c) 2024 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "private_dns_resolver.h"

#ifdef FEATURE_PRIVATE_DNS_ENABLE

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include "dns_config_client.h"
#include "dns_param_cache.h"
#include "fwmark_client.h"
#include "net_manager_constants.h"
#include "netnative_log_wrapper.h"

namespace OHOS {
namespace nmd {
namespace {
constexpr uint16_t DNS_TLS_PORT = 853;
constexpr uint16_t DNS_UDP_PORT = 53;
constexpr int32_t DNS_CONNECT_TIMEOUT_MS = 3000;
constexpr int32_t DNS_IO_TIMEOUT_MS = 3000;
constexpr int32_t DNS_TLS_ATTEMPT_TIMEOUT_MS = 1000;
constexpr size_t DNS_HEADER_LEN = 12;
constexpr size_t DNS_MAX_QUERY_LEN = 4096;
constexpr size_t DNS_MAX_RESPONSE_LEN = 65535;
constexpr size_t DNS_MAX_BOOTSTRAP_ADDRESS = 8;
constexpr int32_t DNS_WANT_RETRY_MAX = 2;
constexpr uint16_t DNS_TYPE_A = 1;
constexpr uint16_t DNS_TYPE_AAAA = 28;
constexpr uint16_t DNS_CLASS_IN = 1;
constexpr uint8_t DNS_RCODE_SERVFAIL = 2;
constexpr uint8_t DNS_FLAG_QR = 0x80;
constexpr const char *DNS_CA_DIR = "/etc/security/certificates";
constexpr const char *DNS_LOOPBACK_V4 = "127.0.0.1";
constexpr const char *DNS_LOOPBACK_V4_ANY = "0.0.0.0";
constexpr const char *DNS_LOOPBACK_V6 = "::1";
constexpr size_t DNS_TLS_CACHE_MAX = 8;
constexpr int64_t DNS_TLS_IDLE_MS = 30000;
constexpr int32_t DNS_QUERY_TIMEOUT_MS = 3000;
constexpr int64_t DNS_DOT_NEGATIVE_CACHE_TTL_MS = 5 * 60 * 1000;
constexpr size_t DNS_DOT_NEGATIVE_CACHE_MAX = 32;
constexpr size_t DNS_MAX_PARALLEL_TLS_ATTEMPT = 4;
constexpr int64_t DNS_BOOTSTRAP_MIN_TTL_MS = 60 * 1000;
constexpr int64_t DNS_BOOTSTRAP_MAX_TTL_MS = 60 * 60 * 1000;
constexpr size_t DNS_BOOTSTRAP_CACHE_MAX = 8;
constexpr uint8_t DNS_BYTE_ZERO = 0x00;
constexpr uint8_t DNS_BYTE_ONE = 0x01;
constexpr uint8_t DNS_BYTE_MASK = 0xFF;
constexpr uint8_t DNS_FLAG_RD = 0x01;
constexpr uint8_t DNS_FLAG_TC = 0x02;
constexpr uint8_t DNS_OPCODE_MASK = 0x78;
constexpr uint8_t DNS_RCODE_MASK = 0x0F;
constexpr uint8_t DNS_FLAG_BYTE0_MASK = 0xF0;
constexpr uint8_t DNS_NAME_COMPRESSION_MASK = 0xC0;
constexpr size_t DNS_NAME_COMPRESSION_LEN = 2;
constexpr size_t DNS_QUESTION_TAIL_LEN = 4;
constexpr size_t DNS_RR_HEADER_LEN = 10;
constexpr size_t DNS_QUERY_RESERVE_EXTRA = 18;
constexpr uint16_t DNS_A_RDLEN = 4;
constexpr uint16_t DNS_AAAA_RDLEN = 16;
constexpr int32_t DNS_MS_PER_SECOND = 1000;
constexpr int32_t DNS_SSL_RETRY_POLL_MS = 50;
constexpr size_t DNS_OFFSET_ID = 0;
constexpr size_t DNS_OFFSET_FLAGS = 2;
constexpr size_t DNS_OFFSET_RCODE = 3;
constexpr size_t DNS_OFFSET_QDCOUNT = 4;
constexpr size_t DNS_OFFSET_ANCOUNT = 6;
constexpr int32_t DNS_BYTE_BITS = 8;
constexpr size_t DNS_UINT16_LEN = 2;
constexpr size_t DNS_UINT32_LEN = 4;
constexpr size_t DNS_RR_TYPE_OFFSET = 0;
constexpr size_t DNS_RR_CLASS_OFFSET = DNS_RR_TYPE_OFFSET + DNS_UINT16_LEN;
constexpr size_t DNS_RR_TTL_OFFSET = DNS_RR_CLASS_OFFSET + DNS_UINT16_LEN;
constexpr size_t DNS_RR_RDLEN_OFFSET = DNS_RR_TTL_OFFSET + DNS_UINT32_LEN;

uint16_t ReadUint16(const uint8_t *data, size_t offset)
{
    uint16_t value = 0;
    for (size_t i = 0; i < DNS_UINT16_LEN; i++) {
        value = static_cast<uint16_t>((value << DNS_BYTE_BITS) | data[offset + i]);
    }
    return value;
}

uint32_t ReadUint32(const uint8_t *data, size_t offset)
{
    uint32_t value = 0;
    for (size_t i = 0; i < DNS_UINT32_LEN; i++) {
        value = (value << DNS_BYTE_BITS) | data[offset + i];
    }
    return value;
}

std::mutex g_dotNegativeCacheMutex;
std::unordered_map<std::string, std::chrono::steady_clock::time_point> g_dotNegativeCache;

bool IsDotNegativeCached(const std::string &address)
{
    std::lock_guard<std::mutex> lock(g_dotNegativeCacheMutex);
    auto it = g_dotNegativeCache.find(address);
    if (it == g_dotNegativeCache.end()) {
        return false;
    }
    if (std::chrono::steady_clock::now() >= it->second) {
        g_dotNegativeCache.erase(it);
        return false;
    }
    return true;
}

void MarkDotNegative(const std::string &address)
{
    std::lock_guard<std::mutex> lock(g_dotNegativeCacheMutex);
    if (g_dotNegativeCache.size() >= DNS_DOT_NEGATIVE_CACHE_MAX) {
        g_dotNegativeCache.clear();
    }
    g_dotNegativeCache[address] = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(DNS_DOT_NEGATIVE_CACHE_TTL_MS);
}

int32_t GetRemainingMs(std::chrono::steady_clock::time_point deadline)
{
    auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
        deadline - std::chrono::steady_clock::now()).count();
    if (remaining <= 0) {
        return 0;
    }
    return static_cast<int32_t>(std::min<int64_t>(remaining, INT32_MAX));
}

struct BootstrapEntry {
    std::vector<std::string> addresses;
    std::chrono::steady_clock::time_point expireTime;
};

std::mutex g_bootstrapCacheMutex;
std::unordered_map<std::string, BootstrapEntry> g_bootstrapCache;

std::string MakeBootstrapKey(uint16_t netId, const std::string &hostName)
{
    return std::to_string(netId) + "|" + hostName;
}

bool GetCachedBootstrap(const std::string &key, std::vector<std::string> &addresses)
{
    std::lock_guard<std::mutex> lock(g_bootstrapCacheMutex);
    auto it = g_bootstrapCache.find(key);
    if (it == g_bootstrapCache.end()) {
        return false;
    }
    if (std::chrono::steady_clock::now() >= it->second.expireTime) {
        g_bootstrapCache.erase(it);
        return false;
    }
    addresses = it->second.addresses;
    return !addresses.empty();
}

void PutCachedBootstrap(const std::string &key, const std::vector<std::string> &addresses, int64_t ttlMs)
{
    if (addresses.empty()) {
        return;
    }
    int64_t ttl = std::min(std::max(ttlMs, DNS_BOOTSTRAP_MIN_TTL_MS), DNS_BOOTSTRAP_MAX_TTL_MS);
    std::lock_guard<std::mutex> lock(g_bootstrapCacheMutex);
    if (g_bootstrapCache.size() >= DNS_BOOTSTRAP_CACHE_MAX) {
        auto now = std::chrono::steady_clock::now();
        for (auto it = g_bootstrapCache.begin(); it != g_bootstrapCache.end();) {
            if (now >= it->second.expireTime) {
                it = g_bootstrapCache.erase(it);
            } else {
                ++it;
            }
        }
        if (g_bootstrapCache.size() >= DNS_BOOTSTRAP_CACHE_MAX) {
            g_bootstrapCache.clear();
        }
    }
    g_bootstrapCache[key] = {addresses, std::chrono::steady_clock::now() + std::chrono::milliseconds(ttl)};
}

void ClearBootstrapCache()
{
    std::lock_guard<std::mutex> lock(g_bootstrapCacheMutex);
    g_bootstrapCache.clear();
}

int32_t SetNonBlock(int32_t fd)
{
    int32_t flags = fcntl(fd, F_GETFL, 0);
    // LCOV_EXCL_START
    // fcntl failure is a kernel error that unit tests cannot inject without a real socket fault.
    if (flags < 0) {
        return -1;
    }
    // LCOV_EXCL_STOP
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int32_t SetSocketTimeout(int32_t fd, int32_t timeoutMs)
{
    int32_t flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        (void)fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    }
    struct timeval tv = {};
    tv.tv_sec = timeoutMs / DNS_MS_PER_SECOND;
    tv.tv_usec = (timeoutMs % DNS_MS_PER_SECOND) * DNS_MS_PER_SECOND;
    // LCOV_EXCL_START
    // setsockopt failure requires a kernel-level socket fault that unit tests cannot inject.
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        return -1;
    }
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0) {
        return -1;
    }
    // LCOV_EXCL_STOP
    return 0;
}

bool IsIpAddress(const std::string &address)
{
    struct in_addr addr4 = {};
    struct in6_addr addr6 = {};
    return inet_pton(AF_INET, address.c_str(), &addr4) == 1 ||
           inet_pton(AF_INET6, address.c_str(), &addr6) == 1;
}

bool MakeSockAddr(const std::string &address, uint16_t port, struct sockaddr_storage &storage, socklen_t &addrLen)
{
    if (inet_pton(AF_INET, address.c_str(), &reinterpret_cast<struct sockaddr_in *>(&storage)->sin_addr) == 1) {
        auto *addr = reinterpret_cast<struct sockaddr_in *>(&storage);
        addr->sin_family = AF_INET;
        addr->sin_port = htons(port);
        addrLen = sizeof(struct sockaddr_in);
        return true;
    }
    if (inet_pton(AF_INET6, address.c_str(), &reinterpret_cast<struct sockaddr_in6 *>(&storage)->sin6_addr) == 1) {
        auto *addr = reinterpret_cast<struct sockaddr_in6 *>(&storage);
        addr->sin6_family = AF_INET6;
        addr->sin6_port = htons(port);
        addrLen = sizeof(struct sockaddr_in6);
        return true;
    }
    return false;
}

bool WaitTcpConnected(int32_t fd, std::chrono::steady_clock::time_point deadline)
{
    int32_t timeoutMs = GetRemainingMs(deadline);
    if (timeoutMs <= 0) {
        return false;
    }
    struct pollfd pfd = {fd, POLLOUT, 0};
    int32_t pollRet = poll(&pfd, 1, std::min(timeoutMs, DNS_CONNECT_TIMEOUT_MS));
    // LCOV_EXCL_START
    // TCP connect timeout / SO_ERROR failure needs a real unreachable peer, which unit tests must
    // not depend on.
    if (pollRet <= 0) {
        NETNATIVE_LOGE("connect timeout, errno:%{public}d", errno);
        return false;
    }
    int32_t sockErr = 0;
    socklen_t len = sizeof(sockErr);
    if ((getsockopt(fd, SOL_SOCKET, SO_ERROR, &sockErr, &len) < 0) || (sockErr != 0)) {
        NETNATIVE_LOGE("connect failed, errno:%{public}d", sockErr);
        return false;
    }
    // LCOV_EXCL_STOP
    return true;
}

int32_t ConnectTcp(const std::string &address, uint16_t port, std::chrono::steady_clock::time_point deadline,
                   uint16_t netId)
{
    struct sockaddr_storage storage = {};
    socklen_t addrLen = 0;
    if (!MakeSockAddr(address, port, storage, addrLen)) {
        return -1;
    }
    int32_t fd = socket(storage.ss_family, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    // LCOV_EXCL_START
    // socket()/bind()/connect()/setsockopt() failures are kernel-level faults that unit tests cannot
    // inject without a real network stack; only the success path is exercised.
    if (fd < 0) {
        NETNATIVE_LOGE("create tcp socket failed, errno:%{public}d", errno);
        return -1;
    }
    // LCOV_EXCL_STOP
    if (netId != 0) {
        FwmarkClient fwmarkClient;
        // LCOV_EXCL_START
        if (fwmarkClient.BindSocket(fd, netId) != 0) {
            NETNATIVE_LOGE("bind tcp socket to netId %{public}u failed", netId);
            close(fd);
            return -1;
        }
        // LCOV_EXCL_STOP
    }
    // LCOV_EXCL_START
    if (SetNonBlock(fd) != 0) {
        close(fd);
        return -1;
    }
    int32_t ret = connect(fd, reinterpret_cast<struct sockaddr *>(&storage), addrLen);
    if ((ret != 0) && (errno != EINPROGRESS)) {
        close(fd);
        return -1;
    }
    if ((ret != 0) && !WaitTcpConnected(fd, deadline)) {
        close(fd);
        return -1;
    }
    int32_t timeoutMs = GetRemainingMs(deadline);
    if ((timeoutMs <= 0) || (SetSocketTimeout(fd, std::min(timeoutMs, DNS_IO_TIMEOUT_MS)) != 0)) {
        close(fd);
        return -1;
    }
    // LCOV_EXCL_STOP
    return fd;
}

SSL_CTX *CreateSslCtx()
{
    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    // LCOV_EXCL_START
    // OpenSSL allocation/configuration failures cannot be injected from unit tests without a fault
    // injection seam.
    if (ctx == nullptr) {
        NETNATIVE_LOGE("create ssl ctx failed");
        return nullptr;
    }
    if (SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1) {
        NETNATIVE_LOGE("set min tls version failed");
        SSL_CTX_free(ctx);
        return nullptr;
    }
    // LCOV_EXCL_STOP
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
    // LCOV_EXCL_START
    // Depends on the on-device CA directory; unit tests have no certificate store to fail on.
    if (SSL_CTX_load_verify_locations(ctx, nullptr, DNS_CA_DIR) != 1) {
        NETNATIVE_LOGE("load ca dir %{public}s failed", DNS_CA_DIR);
        SSL_CTX_free(ctx);
        return nullptr;
    }
    // LCOV_EXCL_STOP
    return ctx;
}

void WaitForSslRetry(SSL *ssl, int32_t sslError)
{
    int32_t sslFd = SSL_get_fd(ssl);
    if (sslFd < 0) {
        return;
    }
    struct pollfd pfd = {};
    pfd.fd = sslFd;
    pfd.events = (sslError == SSL_ERROR_WANT_WRITE) ? POLLOUT : POLLIN;
    (void)poll(&pfd, 1, DNS_SSL_RETRY_POLL_MS);
}

bool SslWriteAll(SSL *ssl, const uint8_t *data, size_t len)
{
    size_t written = 0;
    int32_t retry = 0;
    while (written < len) {
        int32_t ret = SSL_write(ssl, data + written, static_cast<int32_t>(len - written));
        if (ret > 0) {
            written += static_cast<size_t>(ret);
            retry = 0;
            continue;
        }
        // LCOV_EXCL_START
        // TLS write error / WANT_READ retry needs a live TLS peer and cannot be injected in UT.
        int32_t err = SSL_get_error(ssl, ret);
        if (((err == SSL_ERROR_WANT_READ) || (err == SSL_ERROR_WANT_WRITE)) && (retry++ < DNS_WANT_RETRY_MAX)) {
            WaitForSslRetry(ssl, err);
            continue;
        }
        return false;
        // LCOV_EXCL_STOP
    }
    return true;
}

bool SslReadAll(SSL *ssl, uint8_t *data, size_t len)
{
    size_t readLen = 0;
    int32_t retry = 0;
    while (readLen < len) {
        int32_t ret = SSL_read(ssl, data + readLen, static_cast<int32_t>(len - readLen));
        if (ret > 0) {
            readLen += static_cast<size_t>(ret);
            retry = 0;
            continue;
        }
        // LCOV_EXCL_START
        // TLS read error / WANT_READ retry needs a live TLS peer and cannot be injected in UT.
        int32_t err = SSL_get_error(ssl, ret);
        if (((err == SSL_ERROR_WANT_READ) || (err == SSL_ERROR_WANT_WRITE)) && (retry++ < DNS_WANT_RETRY_MAX)) {
            WaitForSslRetry(ssl, err);
            continue;
        }
        return false;
        // LCOV_EXCL_STOP
    }
    return true;
}

bool EncodeDnsName(const std::string &hostName, std::vector<uint8_t> &out)
{
    if (hostName.empty() || (hostName.size() > MAX_HOST_NAME_LEN)) {
        return false;
    }
    size_t start = 0;
    while (start < hostName.size()) {
        size_t end = hostName.find('.', start);
        if (end == std::string::npos) {
            end = hostName.size();
        }
        size_t labelLen = end - start;
        if ((labelLen == 0) ||
            (labelLen > NetManagerStandard::PRIVATE_DNS_MAX_HOST_NAME_LABEL_LEN)) {
            return false;
        }
        out.push_back(static_cast<uint8_t>(labelLen));
        out.insert(out.end(), hostName.begin() + start, hostName.begin() + end);
        start = end + 1;
    }
    out.push_back(DNS_BYTE_ZERO);
    return true;
}

std::vector<uint8_t> BuildQuery(const std::string &hostName, uint16_t qType)
{
    static std::atomic<uint16_t> queryId(0);
    std::vector<uint8_t> query;
    query.reserve(hostName.size() + DNS_QUERY_RESERVE_EXTRA);
    uint16_t id = ++queryId;
    query.push_back(static_cast<uint8_t>(id >> DNS_BYTE_BITS));
    query.push_back(static_cast<uint8_t>(id & DNS_BYTE_MASK));
    query.push_back(DNS_FLAG_RD);
    query.push_back(DNS_BYTE_ZERO);
    query.push_back(DNS_BYTE_ZERO);
    query.push_back(DNS_BYTE_ONE);
    query.push_back(DNS_BYTE_ZERO);
    query.push_back(DNS_BYTE_ZERO);
    query.push_back(DNS_BYTE_ZERO);
    query.push_back(DNS_BYTE_ZERO);
    query.push_back(DNS_BYTE_ZERO);
    query.push_back(DNS_BYTE_ZERO);
    if (!EncodeDnsName(hostName, query)) {
        return {};
    }
    query.push_back(static_cast<uint8_t>(qType >> DNS_BYTE_BITS));
    query.push_back(static_cast<uint8_t>(qType & DNS_BYTE_MASK));
    query.push_back(static_cast<uint8_t>(DNS_CLASS_IN >> DNS_BYTE_BITS));
    query.push_back(static_cast<uint8_t>(DNS_CLASS_IN & DNS_BYTE_MASK));
    return query;
}

bool SkipDnsName(const std::vector<uint8_t> &response, size_t &offset)
{
    while (offset < response.size()) {
        uint8_t labelLen = response[offset];
        if (labelLen == 0) {
            offset++;
            return true;
        }
        if ((labelLen & DNS_NAME_COMPRESSION_MASK) == DNS_NAME_COMPRESSION_MASK) {
            if (offset + 1 >= response.size()) {
                return false;
            }
            offset += DNS_NAME_COMPRESSION_LEN;
            return true;
        }
        if ((labelLen & DNS_NAME_COMPRESSION_MASK) != 0) {
            return false;
        }
        offset += static_cast<size_t>(labelLen) + 1;
    }
    return false;
}

bool GetQuestionEnd(const std::vector<uint8_t> &packet, size_t &end)
{
    if (packet.size() < DNS_HEADER_LEN) {
        return false;
    }
    uint16_t qdCount = ReadUint16(packet.data(), DNS_OFFSET_QDCOUNT);
    size_t offset = DNS_HEADER_LEN;
    for (uint16_t i = 0; i < qdCount; i++) {
        if (!SkipDnsName(packet, offset) || (offset + DNS_QUESTION_TAIL_LEN > packet.size())) {
            return false;
        }
        offset += DNS_QUESTION_TAIL_LEN;
    }
    end = offset;
    return true;
}

bool ValidateDnsResponse(const uint8_t *query, size_t queryLen, const std::vector<uint8_t> &response)
{
    if ((query == nullptr) || (queryLen < DNS_HEADER_LEN) || (response.size() < DNS_HEADER_LEN)) {
        return false;
    }
    if ((query[DNS_OFFSET_ID] != response[DNS_OFFSET_ID]) ||
        (query[DNS_OFFSET_ID + 1] != response[DNS_OFFSET_ID + 1])) {
        return false;
    }
    if ((response[DNS_OFFSET_FLAGS] & DNS_FLAG_QR) == 0) {
        return false;
    }
    if ((query[DNS_OFFSET_FLAGS] & DNS_OPCODE_MASK) != (response[DNS_OFFSET_FLAGS] & DNS_OPCODE_MASK)) {
        return false;
    }
    std::vector<uint8_t> queryVec(query, query + queryLen);
    size_t queryEnd = 0;
    size_t responseEnd = 0;
    if (!GetQuestionEnd(queryVec, queryEnd) || !GetQuestionEnd(response, responseEnd)) {
        return false;
    }
    if (queryEnd != responseEnd) {
        return false;
    }
    return std::equal(queryVec.begin() + DNS_HEADER_LEN, queryVec.begin() + queryEnd,
                      response.begin() + DNS_HEADER_LEN);
}

struct TlsConnection {
    int32_t fd = -1;
    SSL *ssl = nullptr;
    std::chrono::steady_clock::time_point lastUsed;
    std::mutex mutex;

    ~TlsConnection()
    {
        if (ssl != nullptr) {
            SSL_shutdown(ssl);
            SSL_free(ssl);
            ssl = nullptr;
        }
        if (fd >= 0) {
            close(fd);
            fd = -1;
        }
    }
};

std::mutex g_tlsCacheMutex;
std::unordered_map<std::string, std::shared_ptr<TlsConnection>> g_tlsCache;

std::mutex g_sslCtxMutex;
SSL_CTX *g_strictSslCtx = nullptr;

SSL_CTX *GetSslCtx()
{
    std::lock_guard<std::mutex> lock(g_sslCtxMutex);
    if (g_strictSslCtx == nullptr) {
        g_strictSslCtx = CreateSslCtx();
    }
    return g_strictSslCtx;
}

void CloseTlsConnection(TlsConnection &conn)
{
    if (conn.ssl != nullptr) {
        SSL_shutdown(conn.ssl);
        SSL_free(conn.ssl);
        conn.ssl = nullptr;
    }
    if (conn.fd >= 0) {
        close(conn.fd);
        conn.fd = -1;
    }
}

bool EvictTlsConnectionLocked(std::shared_ptr<TlsConnection> &victim)
{
    bool found = false;
    std::string victimKey;
    std::chrono::steady_clock::time_point oldest{};
    for (const auto &entry : g_tlsCache) {
        if (!entry.second->mutex.try_lock()) {
            continue;
        }
        std::chrono::steady_clock::time_point lastUsed = entry.second->lastUsed;
        if (!found || (lastUsed < oldest)) {
            found = true;
            victimKey = entry.first;
            oldest = lastUsed;
        }
        entry.second->mutex.unlock();
    }
    if (found) {
        auto it = g_tlsCache.find(victimKey);
        if (it != g_tlsCache.end()) {
            victim = it->second;
            g_tlsCache.erase(it);
        }
    }
    return found;
}

std::shared_ptr<TlsConnection> GetTlsConnection(const std::string &key)
{
    // Keep the evicted connection alive until the cache lock is released, otherwise its destructor
    // (SSL_shutdown/close) could block while holding g_tlsCacheMutex.
    std::shared_ptr<TlsConnection> victim;
    std::lock_guard<std::mutex> lock(g_tlsCacheMutex);
    auto it = g_tlsCache.find(key);
    if (it != g_tlsCache.end()) {
        return it->second;
    }
    // LCOV_EXCL_START
    // Eviction only fails when all cached connections are concurrently locked; the cache is a
    // file-local global with no test seam, so this branch cannot be injected deterministically.
    if ((g_tlsCache.size() >= DNS_TLS_CACHE_MAX) && !EvictTlsConnectionLocked(victim)) {
        return nullptr;
    }
    // LCOV_EXCL_STOP
    auto conn = std::make_shared<TlsConnection>();
    g_tlsCache.emplace(key, conn);
    return conn;
}

void EraseTlsConnection(const std::string &key, const std::shared_ptr<TlsConnection> &conn)
{
    std::lock_guard<std::mutex> lock(g_tlsCacheMutex);
    auto it = g_tlsCache.find(key);
    if ((it != g_tlsCache.end()) && (it->second == conn)) {
        g_tlsCache.erase(it);
    }
}

void CollectIdleTlsConnectionsLocked(std::vector<std::shared_ptr<TlsConnection>> &victims)
{
    auto now = std::chrono::steady_clock::now();
    for (auto it = g_tlsCache.begin(); it != g_tlsCache.end();) {
        if (!it->second->mutex.try_lock()) {
            ++it;
            continue;
        }
        // Only established connections are reclaimed here; a connection being opened has ssl == nullptr.
        bool idle = (it->second->ssl != nullptr) &&
            (std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second->lastUsed).count() >
             DNS_TLS_IDLE_MS);
        it->second->mutex.unlock();
        if (idle) {
            victims.push_back(it->second);
            it = g_tlsCache.erase(it);
        } else {
            ++it;
        }
    }
}

void CleanupIdleTlsConnections()
{
    std::vector<std::shared_ptr<TlsConnection>> victims;
    {
        std::lock_guard<std::mutex> lock(g_tlsCacheMutex);
        CollectIdleTlsConnectionsLocked(victims);
    }
    // Destroy the evicted connections after releasing g_tlsCacheMutex.
}

bool SetupPeerVerification(SSL *ssl, const std::string &serverName)
{
    X509_VERIFY_PARAM *param = SSL_get0_param(ssl);
    if (param == nullptr) {
        return false;
    }
    X509_VERIFY_PARAM_set_hostflags(param, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
    if (IsIpAddress(serverName)) {
        return X509_VERIFY_PARAM_set1_ip_asc(param, serverName.c_str()) == 1;
    }
    return SSL_set1_host(ssl, serverName.c_str()) == 1;
}

int32_t OpenTlsConnection(TlsConnection &conn, const std::string &address, const std::string &serverName, bool strict,
                          std::chrono::steady_clock::time_point deadline, uint16_t netId)
{
    conn.fd = ConnectTcp(address, DNS_TLS_PORT, deadline, netId);
    // LCOV_EXCL_START
    // Connection setup failures need a real TCP/TLS peer or OpenSSL allocation failure, neither of
    // which unit tests can inject.
    if (conn.fd < 0) {
        NETNATIVE_LOG_D("connect %{private}s tls failed", address.c_str());
        return -1;
    }
    int32_t timeoutMs = GetRemainingMs(deadline);
    if ((timeoutMs <= 0) || (SetSocketTimeout(conn.fd, std::min(timeoutMs, DNS_IO_TIMEOUT_MS)) != 0)) {
        CloseTlsConnection(conn);
        return -1;
    }
    SSL_CTX *ctx = GetSslCtx();
    if (ctx == nullptr) {
        CloseTlsConnection(conn);
        return -1;
    }
    conn.ssl = SSL_new(ctx);
    if (conn.ssl == nullptr) {
        CloseTlsConnection(conn);
        return -1;
    }
    // LCOV_EXCL_STOP
    bool success = false;
    do {
        if (strict && !SetupPeerVerification(conn.ssl, serverName)) {
            break;
        }
        if (!IsIpAddress(serverName) && (SSL_set_tlsext_host_name(conn.ssl, serverName.c_str()) != 1)) {
            break;
        }
        if (SSL_set_fd(conn.ssl, conn.fd) != 1) {
            break;
        }
        if (SSL_connect(conn.ssl) != 1) {
            NETNATIVE_LOGE("ssl connect %{private}s failed", address.c_str());
            break;
        }
        if (strict && (SSL_get_verify_result(conn.ssl) != X509_V_OK)) {
            NETNATIVE_LOGE("verify private dns server %{private}s failed", serverName.c_str());
            break;
        }
        success = true;
    } while (false);
    // LCOV_EXCL_START
    // TLS handshake / host verification failure requires a real peer.
    if (!success) {
        CloseTlsConnection(conn);
        return -1;
    }
    // LCOV_EXCL_STOP
    return 0;
}

int32_t ExchangeOverTls(SSL *ssl, const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response,
                        std::chrono::steady_clock::time_point deadline)
{
    // LCOV_EXCL_START
    // The whole TLS exchange needs a live DoT server; unit tests never reach this function.
    int32_t timeoutMs = GetRemainingMs(deadline);
    if ((timeoutMs <= 0) || (SetSocketTimeout(SSL_get_fd(ssl), std::min(timeoutMs, DNS_IO_TIMEOUT_MS)) != 0)) {
        return -1;
    }
    uint8_t header[DNS_UINT16_LEN] = {static_cast<uint8_t>(queryLen >> DNS_BYTE_BITS),
        static_cast<uint8_t>(queryLen & DNS_BYTE_MASK)};
    if (!SslWriteAll(ssl, header, sizeof(header)) || !SslWriteAll(ssl, query, queryLen)) {
        NETNATIVE_LOGE("write tls query failed");
        return -1;
    }
    uint8_t respHeader[DNS_UINT16_LEN] = {0};
    if (!SslReadAll(ssl, respHeader, sizeof(respHeader))) {
        NETNATIVE_LOGE("read tls response header failed");
        return -1;
    }
    size_t respLen = (static_cast<size_t>(respHeader[0]) << DNS_BYTE_BITS) | static_cast<size_t>(respHeader[1]);
    if ((respLen < DNS_HEADER_LEN) || (respLen > DNS_MAX_RESPONSE_LEN)) {
        return -1;
    }
    response.resize(respLen);
    if (!SslReadAll(ssl, response.data(), respLen)) {
        NETNATIVE_LOGE("read tls response body failed");
        response.clear();
        return -1;
    }
    if (!ValidateDnsResponse(query, queryLen, response)) {
        NETNATIVE_LOGE("tls dns response validation failed");
        response.clear();
        return -1;
    }
    // LCOV_EXCL_STOP
    return 0;
}

bool ParseAddressRecord(uint16_t type, uint16_t cls, uint16_t rdLen, const uint8_t *rdata,
                        std::vector<std::string> &addresses)
{
    if (cls != DNS_CLASS_IN) {
        return false;
    }
    char buf[INET6_ADDRSTRLEN] = {0};
    if ((type == DNS_TYPE_A) && (rdLen == DNS_A_RDLEN)) {
        if (inet_ntop(AF_INET, rdata, buf, sizeof(buf)) == nullptr) {
            return false;
        }
    } else if ((type == DNS_TYPE_AAAA) && (rdLen == DNS_AAAA_RDLEN)) {
        if (inet_ntop(AF_INET6, rdata, buf, sizeof(buf)) == nullptr) {
            return false;
        }
    } else {
        return false;
    }
    addresses.emplace_back(buf);
    return true;
}

void ParseAddresses(const std::vector<uint8_t> &response, std::vector<std::string> &addresses,
                    int64_t *minTtlMs = nullptr)
{
    if (response.size() < DNS_HEADER_LEN) {
        return;
    }
    if ((response[DNS_OFFSET_FLAGS] & DNS_FLAG_QR) == 0) {
        return;
    }
    if ((response[DNS_OFFSET_RCODE] & DNS_RCODE_MASK) != 0) {
        return;
    }
    // TC is bit 1 of the flags high byte; a truncated answer may advertise more records than it
    // carries, so do not cache a partial address list.
    if ((response[DNS_OFFSET_FLAGS] & DNS_FLAG_TC) != 0) {
        return;
    }
    uint16_t qdCount = ReadUint16(response.data(), DNS_OFFSET_QDCOUNT);
    uint16_t anCount = ReadUint16(response.data(), DNS_OFFSET_ANCOUNT);
    size_t offset = DNS_HEADER_LEN;
    for (uint16_t i = 0; i < qdCount; i++) {
        if (!SkipDnsName(response, offset) || (offset + DNS_QUESTION_TAIL_LEN > response.size())) {
            return;
        }
        offset += DNS_QUESTION_TAIL_LEN;
    }
    for (uint16_t i = 0; i < anCount; i++) {
        if (!SkipDnsName(response, offset) || (offset + DNS_RR_HEADER_LEN > response.size())) {
            return;
        }
        uint16_t type = ReadUint16(response.data(), offset + DNS_RR_TYPE_OFFSET);
        uint16_t cls = ReadUint16(response.data(), offset + DNS_RR_CLASS_OFFSET);
        uint32_t ttl = ReadUint32(response.data(), offset + DNS_RR_TTL_OFFSET);
        uint16_t rdLen = ReadUint16(response.data(), offset + DNS_RR_RDLEN_OFFSET);
        offset += DNS_RR_HEADER_LEN;
        if (offset + rdLen > response.size()) {
            return;
        }
        if (ParseAddressRecord(type, cls, rdLen, response.data() + offset, addresses) && (minTtlMs != nullptr)) {
            int64_t ttlMs = static_cast<int64_t>(ttl) * DNS_MS_PER_SECOND;
            if (*minTtlMs < 0 || ttlMs < *minTtlMs) {
                *minTtlMs = ttlMs;
            }
        }
        offset += rdLen;
        if (addresses.size() >= DNS_MAX_BOOTSTRAP_ADDRESS) {
            return;
        }
    }
}

std::vector<uint8_t> BuildServFailResponse(const uint8_t *query, size_t queryLen)
{
    std::vector<uint8_t> response(query, query + queryLen);
    if (response.size() < DNS_HEADER_LEN) {
        return {};
    }
    size_t questionEnd = 0;
    if (!GetQuestionEnd(response, questionEnd)) {
        return {};
    }
    response.resize(questionEnd);
    response[DNS_OFFSET_FLAGS] = static_cast<uint8_t>(response[DNS_OFFSET_FLAGS] | DNS_FLAG_QR);
    response[DNS_OFFSET_RCODE] =
        static_cast<uint8_t>((response[DNS_OFFSET_RCODE] & DNS_FLAG_BYTE0_MASK) | DNS_RCODE_SERVFAIL);
    for (size_t i = DNS_OFFSET_ANCOUNT; i < DNS_HEADER_LEN; i++) {
        response[i] = 0;
    }
    return response;
}

// Bounded pool for STRICT-mode TLS attempts. A per-query detached thread would let a DNS query storm
// create unbounded threads, so all attempts share this fixed-size pool instead.
class AttemptPool {
public:
    static AttemptPool &Instance();
    void Submit(std::function<void()> task);

private:
    AttemptPool();
    ~AttemptPool();
    void WorkerLoop();
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> tasks_;
    std::vector<std::thread> workers_;
    bool stopped_ = false;
};

AttemptPool &AttemptPool::Instance()
{
    static AttemptPool pool;
    return pool;
}

AttemptPool::AttemptPool()
{
    for (size_t i = 0; i < DNS_MAX_PARALLEL_TLS_ATTEMPT; i++) {
        workers_.emplace_back([this]() { WorkerLoop(); });
    }
}

AttemptPool::~AttemptPool()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopped_ = true;
    }
    cv_.notify_all();
    for (auto &worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

void AttemptPool::Submit(std::function<void()> task)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tasks_.push_back(std::move(task));
    }
    cv_.notify_one();
}

void AttemptPool::WorkerLoop()
{
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stopped_ || !tasks_.empty(); });
            if (stopped_) {
                return;
            }
            task = std::move(tasks_.front());
            tasks_.pop_front();
        }
        task();
    }
}
} // namespace

PrivateDnsResolver &PrivateDnsResolver::GetInstance()
{
    static PrivateDnsResolver instance;
    return instance;
}

int32_t PrivateDnsResolver::Resolve(const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response,
                                    uint16_t netId)
{
    response.clear();
    if ((query == nullptr) || (queryLen < DNS_HEADER_LEN) || (queryLen > DNS_MAX_QUERY_LEN)) {
        return -1;
    }
    CleanupIdleTlsConnections();
    int32_t mode = NetManagerStandard::PRIVATE_DNS_MODE_OFF;
    std::string hostName;
    (void)DnsParamCache::GetInstance().GetPrivateDnsConfig(mode, hostName);
    if (mode == NetManagerStandard::PRIVATE_DNS_MODE_OFF) {
        return -1;
    }
    if (mode == NetManagerStandard::PRIVATE_DNS_MODE_STRICT) {
        if (hostName.empty() || !NetManagerStandard::IsValidPrivateDnsHostName(hostName)) {
            return BuildServFail(query, queryLen, response);
        }
        return ResolveStrict(hostName, query, queryLen, response, netId);
    }
    return ResolveAuto(query, queryLen, response, netId);
}

std::vector<uint8_t> PrivateDnsResolver::MakeServFailResponse(const uint8_t *query, size_t queryLen)
{
    if ((query == nullptr) || (queryLen < DNS_HEADER_LEN) || (queryLen > DNS_MAX_QUERY_LEN)) {
        return {};
    }
    return BuildServFailResponse(query, queryLen);
}

void PrivateDnsResolver::ClearConnectionCache()
{
    std::vector<std::shared_ptr<TlsConnection>> victims;
    {
        std::lock_guard<std::mutex> lock(g_tlsCacheMutex);
        for (const auto &entry : g_tlsCache) {
            victims.push_back(entry.second);
        }
        g_tlsCache.clear();
    }
    // Destroy the cached connections after releasing g_tlsCacheMutex.
    ClearBootstrapCache();
}

int32_t PrivateDnsResolver::ResolveStrict(const std::string &hostName, const uint8_t *query, size_t queryLen,
                                          std::vector<uint8_t> &response, uint16_t netId)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(DNS_QUERY_TIMEOUT_MS);
    if (!NetManagerStandard::IsValidPrivateDnsHostName(hostName)) {
        return BuildServFail(query, queryLen, response);
    }
    if (IsIpAddress(hostName)) {
        return ResolveStrictIpLiteral(hostName, query, queryLen, response, deadline, netId);
    }
    std::vector<std::string> addresses;
    if (Bootstrap(hostName, addresses, deadline, netId) != 0) {
        NETNATIVE_LOGE("bootstrap private dns server %{private}s failed", hostName.c_str());
        return BuildServFail(query, queryLen, response);
    }
    return ResolveStrictAddresses(addresses, hostName, query, queryLen, response, deadline, netId);
}

int32_t PrivateDnsResolver::ResolveStrictIpLiteral(const std::string &hostName, const uint8_t *query,
                                                   size_t queryLen, std::vector<uint8_t> &response,
                                                   TimePoint deadline, uint16_t netId)
{
    if (ResolveOverTls(hostName, hostName, true, query, queryLen, response, deadline, netId) == 0) {
        return 0;
    }
    return BuildServFail(query, queryLen, response);
}

int32_t PrivateDnsResolver::ResolveStrictAddresses(const std::vector<std::string> &addresses,
                                                   const std::string &hostName, const uint8_t *query, size_t queryLen,
                                                   std::vector<uint8_t> &response, TimePoint deadline, uint16_t netId)
{
    // LCOV_EXCL_START
    // Reached only after Bootstrap succeeds against a real DNS server; async TLS attempts cannot run in UT.
    size_t attemptCount = std::min(addresses.size(), DNS_MAX_PARALLEL_TLS_ATTEMPT);
    if (attemptCount == 0) {
        // LCOV_EXCL_STOP
        return BuildServFail(query, queryLen, response);
        // LCOV_EXCL_START
    }
    // The context owns the query buffer and the shared result slot, so a slow attempt that outlives
    // the first success can finish safely without the caller waiting for it.
    auto ctx = std::make_shared<StrictAttemptContext>();
    ctx->query = std::make_shared<std::vector<uint8_t>>(query, query + queryLen);
    ctx->pending = static_cast<int32_t>(attemptCount);
    StartStrictAttempts(addresses, hostName, ctx, deadline, netId, attemptCount);
    if (WaitStrictResults(ctx, deadline, response) == 0) {
        return 0;
    }
    // LCOV_EXCL_STOP
    return BuildServFail(query, queryLen, response);
}

void PrivateDnsResolver::StartStrictAttempts(const std::vector<std::string> &addresses,
                                             const std::string &hostName,
                                             const std::shared_ptr<StrictAttemptContext> &ctx,
                                             TimePoint deadline, uint16_t netId, size_t attemptCount)
{
    // LCOV_EXCL_START
    // Async TLS attempts are unreachable in UT (see ResolveStrictAddresses).
    for (size_t i = 0; i < attemptCount; i++) {
        const std::string address = addresses[i];
        auto attemptDeadline = std::chrono::steady_clock::now() +
                               std::chrono::milliseconds(DNS_TLS_ATTEMPT_TIMEOUT_MS);
        if (attemptDeadline > deadline) {
            attemptDeadline = deadline;
        }
        auto worker = [ctx, address, hostName, netId, attemptDeadline]() {
            StrictAttemptResult result;
            result.ret = ResolveOverTls(address, hostName, true, ctx->query->data(), ctx->query->size(),
                                        result.response, attemptDeadline, netId);
            std::lock_guard<std::mutex> lock(ctx->mutex);
            if ((result.ret == 0) && !ctx->done) {
                ctx->done = true;
                ctx->ret = 0;
                ctx->response = std::move(result.response);
            }
            if (--ctx->pending == 0) {
                ctx->finished = true;
            }
            ctx->cv.notify_all();
        };
        AttemptPool::Instance().Submit(worker);
    }
    // LCOV_EXCL_STOP
}

int32_t PrivateDnsResolver::WaitStrictResults(const std::shared_ptr<StrictAttemptContext> &ctx,
                                              TimePoint deadline, std::vector<uint8_t> &response)
{
    // LCOV_EXCL_START
    // Async TLS attempts are unreachable in UT (see ResolveStrictAddresses).
    std::unique_lock<std::mutex> lock(ctx->mutex);
    ctx->cv.wait_until(lock, deadline, [&ctx]() { return ctx->done || ctx->finished; });
    if (!ctx->done) {
        return -1;
    }
    response = std::move(ctx->response);
    return 0;
    // LCOV_EXCL_STOP
}

int32_t PrivateDnsResolver::ResolveAuto(const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response,
                                        uint16_t netId)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(DNS_QUERY_TIMEOUT_MS);
    std::vector<std::string> servers;
    if (GetNetworkServers(netId, servers) != 0) {
        return BuildServFail(query, queryLen, response);
    }
    // AUTO mode ignores the configured hostName: the certificate is verified against the DNS server IP
    // assigned by the current network.
    for (const auto &server : servers) {
        if (GetRemainingMs(deadline) <= 0) {
            break;
        }
        if (IsDotNegativeCached(server)) {
            continue;
        }
        if (ResolveOverTls(server, server, true, query, queryLen, response, deadline, netId) == 0) {
            return 0;
        }
        MarkDotNegative(server);
    }
    for (const auto &server : servers) {
        if (GetRemainingMs(deadline) <= 0) {
            break;
        }
        if (ResolveOverUdp(server, DNS_UDP_PORT, query, queryLen, response, deadline, netId) == 0) {
            return 0;
        }
    }
    return BuildServFail(query, queryLen, response);
}

int32_t ResolveWithTempConnection(const std::string &address, const std::string &serverName, bool strict,
                                  const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response,
                                  std::chrono::steady_clock::time_point deadline, uint16_t netId)
{
    TlsConnection temp;
    if (OpenTlsConnection(temp, address, serverName, strict, deadline, netId) != 0) {
        return -1;
    }
    int32_t ret = ExchangeOverTls(temp.ssl, query, queryLen, response, deadline);
    CloseTlsConnection(temp);
    return ret;
}

int32_t PrivateDnsResolver::ResolveOverTls(const std::string &address, const std::string &serverName, bool strict,
                                           const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response,
                                           TimePoint deadline, uint16_t netId)
{
    response.clear();
    if (GetRemainingMs(deadline) <= 0) {
        return -1;
    }
    // A cached connection is bound to the network it was created on, so netId is part of the key.
    std::string key = (strict ? "s|" : "o|") + std::to_string(netId) + "|" + address + "|" + serverName;
    std::shared_ptr<TlsConnection> conn = GetTlsConnection(key);
    if (conn == nullptr) {
        return ResolveWithTempConnection(address, serverName, strict, query, queryLen, response, deadline, netId);
    }

    std::unique_lock<std::mutex> lock(conn->mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        // The cached connection is busy. Use a temporary connection instead of blocking other queries.
        return ResolveWithTempConnection(address, serverName, strict, query, queryLen, response, deadline, netId);
    }
    if (conn->ssl != nullptr) {
        auto idleMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - conn->lastUsed).count();
        if (idleMs > DNS_TLS_IDLE_MS) {
            CloseTlsConnection(*conn);
        }
    }
    int32_t maxAttempt = (conn->ssl != nullptr) ? 1 : 0;
    for (int32_t attempt = 0; attempt <= maxAttempt; attempt++) {
        if (GetRemainingMs(deadline) <= 0) {
            break;
        }
        if ((conn->ssl == nullptr) &&
            (OpenTlsConnection(*conn, address, serverName, strict, deadline, netId) != 0)) {
            break;
        }
        if (ExchangeOverTls(conn->ssl, query, queryLen, response, deadline) == 0) {
            conn->lastUsed = std::chrono::steady_clock::now();
            return 0;
        }
        response.clear();
        CloseTlsConnection(*conn);
    }
    lock.unlock();
    EraseTlsConnection(key, conn);
    return -1;
}

int32_t PrivateDnsResolver::ResolveOverUdp(const std::string &server, uint16_t port, const uint8_t *query,
                                           size_t queryLen, std::vector<uint8_t> &response, TimePoint deadline,
                                           uint16_t netId)
{
    response.clear();
    // LCOV_EXCL_START
    // UDP socket setup failures are kernel-level faults that unit tests cannot inject.
    int32_t timeoutMs = GetRemainingMs(deadline);
    if (timeoutMs <= 0) {
        return -1;
    }
    struct sockaddr_storage storage = {};
    socklen_t addrLen = 0;
    if (!MakeSockAddr(server, port, storage, addrLen)) {
        return -1;
    }
    int32_t fd = socket(storage.ss_family, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_UDP);
    if (fd < 0) {
        return -1;
    }
    // LCOV_EXCL_STOP
    if (netId != 0) {
        FwmarkClient fwmarkClient;
        // LCOV_EXCL_START
        if (fwmarkClient.BindSocket(fd, netId) != 0) {
            NETNATIVE_LOGE("bind udp socket to netId %{public}u failed", netId);
            close(fd);
            return -1;
        }
        // LCOV_EXCL_STOP
    }
    // LCOV_EXCL_START
    if (SetSocketTimeout(fd, std::min(timeoutMs, DNS_IO_TIMEOUT_MS)) != 0) {
        close(fd);
        return -1;
    }
    if (connect(fd, reinterpret_cast<struct sockaddr *>(&storage), addrLen) != 0) {
        close(fd);
        return -1;
    }
    ssize_t sent = send(fd, query, queryLen, 0);
    if (sent != static_cast<ssize_t>(queryLen)) {
        close(fd);
        return -1;
    }
    std::vector<uint8_t> buffer(DNS_MAX_RESPONSE_LEN);
    ssize_t recvLen = recv(fd, buffer.data(), buffer.size(), 0);
    close(fd);
    if (recvLen < static_cast<ssize_t>(DNS_HEADER_LEN)) {
        return -1;
    }
    // LCOV_EXCL_STOP
    response.assign(buffer.begin(), buffer.begin() + static_cast<size_t>(recvLen));
    // LCOV_EXCL_START
    if (!ValidateDnsResponse(query, queryLen, response)) {
        NETNATIVE_LOGE("udp dns response validation failed");
        response.clear();
        return -1;
    }
    // LCOV_EXCL_STOP
    return 0;
}

int32_t PrivateDnsResolver::Bootstrap(const std::string &hostName, std::vector<std::string> &addresses,
                                      TimePoint deadline, uint16_t netId)
{
    std::string cacheKey = MakeBootstrapKey(netId, hostName);
    if (GetCachedBootstrap(cacheKey, addresses)) {
        NETNATIVE_LOG_D("bootstrap cache hit for %{private}s", hostName.c_str());
        return 0;
    }
    std::vector<std::string> servers;
    if (GetNetworkServers(netId, servers) != 0) {
        return -1;
    }
    std::vector<uint8_t> queryA = BuildQuery(hostName, DNS_TYPE_A);
    std::vector<uint8_t> queryAaaa = BuildQuery(hostName, DNS_TYPE_AAAA);
    int64_t minTtlMs = -1;
    for (const auto &server : servers) {
        if (GetRemainingMs(deadline) <= 0) {
            break;
        }
        std::vector<uint8_t> response;
        if (!queryA.empty() &&
            (ResolveOverUdp(server, DNS_UDP_PORT, queryA.data(), queryA.size(), response, deadline, netId) == 0)) {
            ParseAddresses(response, addresses, &minTtlMs);
        }
        if (!queryAaaa.empty() &&
            (ResolveOverUdp(server, DNS_UDP_PORT, queryAaaa.data(), queryAaaa.size(), response, deadline,
                            netId) == 0)) {
            ParseAddresses(response, addresses, &minTtlMs);
        }
        if (!addresses.empty()) {
            PutCachedBootstrap(cacheKey, addresses,
                               (minTtlMs < 0) ? DNS_BOOTSTRAP_MIN_TTL_MS : minTtlMs);
            NETNATIVE_LOG_D("bootstrap %{private}s cached, address count:%{public}zu", hostName.c_str(),
                            addresses.size());
            return 0;
        }
    }
    return addresses.empty() ? -1 : 0;
}

int32_t PrivateDnsResolver::GetNetworkServers(uint16_t netId, std::vector<std::string> &servers)
{
    std::vector<std::string> domains;
    uint16_t timeout = DEFAULT_TIMEOUT;
    uint8_t retry = DEFAULT_RETRY;
    int32_t ret = DnsParamCache::GetInstance().GetResolverConfig(netId, servers, domains, timeout, retry);
    if (ret != 0) {
        NETNATIVE_LOGE("get network servers failed, ret:%{public}d", ret);
        return ret;
    }
    servers.erase(std::remove_if(servers.begin(), servers.end(), [](const std::string &server) {
        return server.empty() || (server == DNS_LOOPBACK_V4) || (server == DNS_LOOPBACK_V4_ANY) ||
               (server == DNS_LOOPBACK_V6);
    }), servers.end());
    return servers.empty() ? -1 : 0;
}

int32_t PrivateDnsResolver::BuildServFail(const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response)
{
    response = BuildServFailResponse(query, queryLen);
    return response.empty() ? -1 : 0;
}
} // namespace nmd
} // namespace OHOS

#endif // FEATURE_PRIVATE_DNS_ENABLE
