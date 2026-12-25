/*
 * Copyright (c) 2022-2024 Huawei Device Co., Ltd.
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

#include <algorithm>
#include <cerrno>
#include <netinet/ip.h>
#include <netinet/udp.h>
#include <thread>
#include <pthread.h>
#include <unistd.h>
#include <sys/epoll.h>
#include <algorithm>

#include "dns_config_client.h"
#include "dns_param_cache.h"
#include "netnative_log_wrapper.h"
#include "netsys_udp_transfer.h"
#include "singleton.h"
#include "ffrt.h"
#ifdef FEATURE_PRIVATE_DNS_ENABLE
#include "net_manager_constants.h"
#include "private_dns_resolver.h"
#endif

#include "dns_proxy_listen.h"

namespace OHOS {
namespace nmd {
uint16_t DnsProxyListen::netId_ = 0;
std::atomic_bool DnsProxyListen::proxyListenSwitch_ = false;
std::mutex DnsProxyListen::listenerMutex_;
constexpr uint16_t DNS_PROXY_PORT = 53;
constexpr uint8_t RESPONSE_FLAG = 0x80;
constexpr uint8_t RESPONSE_FLAG_USED = 80;
constexpr size_t FLAG_BUFF_LEN = 1;
constexpr size_t FLAG_BUFF_OFFSET = 2;
constexpr size_t DNS_HEAD_LENGTH = 12;
constexpr int32_t EPOLL_TASK_NUMBER = 10;
constexpr int32_t EPOLL_LOOP_EXIT = 1;
constexpr uint32_t EPOLL_LOOP_ADDR = 16777343;
DnsProxyListen::DnsProxyListen() : proxySockFd_(-1), proxySockFd6_(-1) {}
DnsProxyListen::~DnsProxyListen()
{
    if (proxySockFd_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(proxySockFd_, NETMANAGER_FDSAN_TAG);
        proxySockFd_ = -1;
    }
    if (proxySockFd6_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(proxySockFd6_, NETMANAGER_FDSAN_TAG);
        proxySockFd6_ = -1;
    }
    if (epollFd_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(epollFd_, NETMANAGER_FDSAN_TAG);
        epollFd_ = -1;
    }
    if (exitFd_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(exitFd_, NETMANAGER_FDSAN_TAG);
        exitFd_ = -1;
    }
    serverIdxOfSocket.clear();
}

void DnsProxyListen::DnsParseBySocket(std::unique_ptr<RecvBuff> &recvBuff, std::unique_ptr<AlignedSockAddr> &clientSock)
{
    int32_t clientFamily = clientSock->sa.sa_family;
    if (clientFamily != AF_INET && clientFamily != AF_INET6) {
        NETNATIVE_LOGE("current clientSock type is error! family:%{public}d", clientFamily);
        return;
    }
    // The outbound socket follows the upstream server family. The client family only selects
    // which listen socket the answer is sent back on. In hotspot scenarios the upstream may
    // only provide IPv6 servers while the client only holds an IPv4 address, so the query has
    // to be forwarded across families instead of being dropped.
    std::vector<std::string> servers;
    FetchProxyServers(servers);
    int32_t upstreamFamily = GetUpstreamFamily(servers, clientFamily);
    int32_t socketFd = socket(upstreamFamily, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_UDP);
    if (socketFd < 0) {
        NETNATIVE_LOGE("socketFd create socket failed %{public}d", errno);
        return;
    }
    NETMANAGER_FDSAN_EXCHANGE(socketFd, NETMANAGER_FDSAN_TAG);
    if (!PollUdpDataTransfer::MakeUdpNonBlock(socketFd)) {
        NETNATIVE_LOGE("MakeNonBlock error %{public}d: %{public}s", errno, strerror(errno));
        NETMANAGER_FDSAN_CLOSE(socketFd, NETMANAGER_FDSAN_TAG);
        return;
    }
    serverIdxOfSocket.emplace(std::piecewise_construct, std::forward_as_tuple(socketFd),
                              std::forward_as_tuple(socketFd, std::move(clientSock), std::move(recvBuff),
                                                    upstreamFamily));
    SendRequest2Server(socketFd);
}

void DnsProxyListen::FetchProxyServers(std::vector<std::string> &servers)
{
    // GetResolverConfig assigns the list on success and leaves it untouched when the netId has
    // no entry, so the vector is not cleared here. Every caller passes a fresh vector.
    std::vector<std::string> domains;
    uint16_t baseTimeoutMsec = 0;
    uint8_t retryCount = 0;
    DnsParamCache::GetInstance().GetResolverConfig(DnsProxyListen::netId_, servers, domains, baseTimeoutMsec,
                                                   retryCount);
}

int32_t DnsProxyListen::GetServerAddrFamily(const std::string &server)
{
    if (server.find(':') != std::string::npos) {
        return AF_INET6;
    }
    if (server.find('.') != std::string::npos) {
        return AF_INET;
    }
    return AF_UNSPEC;
}

void DnsProxyListen::KeepServersOfFamily(std::vector<std::string> &servers, int32_t family)
{
    if (family != AF_INET && family != AF_INET6) {
        return;
    }
    servers.erase(std::remove_if(servers.begin(), servers.end(),
                                 [family](const std::string &server) {
                                     return GetServerAddrFamily(server) != family;
                                 }),
                  servers.end());
}

// The upstream family is decided once when the outbound socket is created, and the retry loop in
// SendRequest2Server keeps reusing it. If a resolver config refresh removes every server of that
// family, GetDnsProxyServers returns false and the query is dropped instead of being retried over
// the other family, because switching family needs the socket and its epoll entry rebuilt.
int32_t DnsProxyListen::GetUpstreamFamily(const std::vector<std::string> &servers, int32_t clientFamily)
{
    int32_t clientSockFamily = (clientFamily == AF_INET6) ? AF_INET6 : AF_INET;
    for (const auto &server : servers) {
        if (GetServerAddrFamily(server) == clientSockFamily) {
            return clientSockFamily;
        }
    }
    // No server shares the client family. Keep the client family as the fallback when the list
    // is empty, otherwise use the family the configured servers actually carry.
    for (const auto &server : servers) {
        int32_t family = GetServerAddrFamily(server);
        if (family == AF_INET || family == AF_INET6) {
            return family;
        }
    }
    return clientSockFamily;
}

bool DnsProxyListen::GetDnsProxyServers(std::vector<std::string> &servers, size_t serverIdx, int32_t family)
{
    FetchProxyServers(servers);
    KeepServersOfFamily(servers, family);
    if (serverIdx >= servers.size()) {
        NETNATIVE_LOGE("no server useful, netId:%{public}d family:%{public}d idx:%{public}zu count:%{public}zu",
                       DnsProxyListen::netId_, family, serverIdx, servers.size());
        return false;
    }
    return true;
}

bool DnsProxyListen::MakeAddrInfo(const std::string &server, AlignedSockAddr &addrParse)
{
    // The address family comes from the server itself. Gating it on the client family is what
    // dropped every query whenever the client and the upstream servers used different families.
    if (server.find(':') != std::string::npos) {
        addrParse.sin6.sin6_family = AF_INET6;
        addrParse.sin6.sin6_port = htons(DNS_PROXY_PORT);
        if (inet_pton(AF_INET6, server.c_str(), &(addrParse.sin6.sin6_addr)) != 1) {
            NETNATIVE_LOGE("Input ipv6 dns server %{private}s is not correct!", server.c_str());
            return false;
        }
        // LCOV_EXCL_START
        if (IN6_IS_ADDR_UNSPECIFIED(&addrParse.sin6.sin6_addr)) {
            NETNATIVE_LOGE("Input ipv6 dns server %{private}s is not correct!", server.c_str());
            return false;
        }
        // LCOV_EXCL_STOP
        return true;
    }
    if (server.find('.') == std::string::npos) {
        NETNATIVE_LOGE("Input dns server %{private}s has no address family!", server.c_str());
        return false;
    }
    addrParse.sin.sin_family = AF_INET;
    addrParse.sin.sin_port = htons(DNS_PROXY_PORT);
    addrParse.sin.sin_addr.s_addr = inet_addr(server.c_str());
    if (addrParse.sin.sin_addr.s_addr == INADDR_NONE) {
        NETNATIVE_LOGE("Input ipv4 dns server %{private}s is not correct!", server.c_str());
        return false;
    }
    return true;
}

void DnsProxyListen::SendRequest2Server(int32_t socketFd)
{
    auto iter = serverIdxOfSocket.find(socketFd);
    if (iter == serverIdxOfSocket.end()) {
        NETNATIVE_LOGE("no idx found");
        return;
    }
#ifdef FEATURE_PRIVATE_DNS_ENABLE
    int32_t privateDnsMode = NetManagerStandard::PRIVATE_DNS_MODE_OFF;
    std::string privateDnsHostName;
    (void)DnsParamCache::GetInstance().GetPrivateDnsConfig(privateDnsMode, privateDnsHostName);
    // Private DNS only applies to the local device. Queries from network share clients must keep
    // using plain UDP forwarding.
    if (privateDnsMode != NetManagerStandard::PRIVATE_DNS_MODE_OFF &&
        IsLoopbackClient(iter->second.GetClientSock())) {
        SendRequest2PrivateDnsServer(iter);
        return;
    }
#endif
    auto serverIdx = iter->second.GetIdx();
    std::vector<std::string> servers;
    int32_t upstreamFamily = iter->second.GetFamily();
    if (!GetDnsProxyServers(servers, serverIdx, upstreamFamily)) {
        serverIdxOfSocket.erase(iter);
        return;
    }
    iter->second.IncreaseIdx();
    if ((epoll_ctl(epollFd_, EPOLL_CTL_DEL, socketFd, nullptr) < 0) && (errno != ENOENT)) {
        NETNATIVE_LOGE("epoll del sock %{public}d failed, errno: %{public}d", socketFd, errno);
    }
    socklen_t addrLen = 0;
    AlignedSockAddr &addrParse = iter->second.GetAddr();
    AlignedSockAddr &clientSock = iter->second.GetClientSock();
    if (clientSock.sin.sin_addr.s_addr == EPOLL_LOOP_ADDR) {
        serverIdxOfSocket.erase(iter);
        return;
    }
    // LCOV_EXCL_START
    if (!MakeAddrInfo(servers[serverIdx], addrParse)) {
        return SendRequest2Server(socketFd);
    }
    if (PollUdpDataTransfer::PollUdpSendData(socketFd, iter->second.GetRecvBuff().questionsBuff,
                                             iter->second.GetRecvBuff().questionLen, addrParse, addrLen) < 0) {
        NETNATIVE_LOGE("send failed %{public}d: %{public}s", errno, strerror(errno));
        return SendRequest2Server(socketFd);
    }
    iter->second.endTime = std::chrono::system_clock::now() + std::chrono::milliseconds(EPOLL_TIMEOUT);
    if (epoll_ctl(epollFd_, EPOLL_CTL_ADD, socketFd, iter->second.GetEventPtr()) < 0) {
        NETNATIVE_LOGE("epoll add sock %{public}d failed, errno: %{public}d", socketFd, errno);
        serverIdxOfSocket.erase(iter);
    }
    // LCOV_EXCL_STOP
}

#ifdef FEATURE_PRIVATE_DNS_ENABLE
void DnsProxyListen::SendRequest2PrivateDnsServer(std::map<int32_t, DnsProxyRequestSocket>::iterator iter)
{
    int32_t socketFd = iter->first;
    RecvBuff &recvBuff = iter->second.GetRecvBuff();
    AlignedSockAddr clientSock = iter->second.GetClientSock();
    int32_t proxySockFd = (clientSock.sa.sa_family == AF_INET) ? proxySockFd_ : proxySockFd6_;
    if (recvBuff.questionLen <= 0) {
        NETNATIVE_LOGE("private dns invalid questionLen %{public}d", recvBuff.questionLen);
        serverIdxOfSocket.erase(iter);
        return;
    }
    size_t queryLen = static_cast<size_t>(std::min<int32_t>(recvBuff.questionLen,
                                                            static_cast<int32_t>(MAX_REQUESTDATA_LEN)));
    std::vector<uint8_t> query(reinterpret_cast<uint8_t *>(recvBuff.questionsBuff),
                               reinterpret_cast<uint8_t *>(recvBuff.questionsBuff) + queryLen);
    if ((epoll_ctl(epollFd_, EPOLL_CTL_DEL, socketFd, nullptr) < 0) && (errno != ENOENT)) {
        NETNATIVE_LOGE("epoll del sock %{public}d failed, errno: %{public}d", socketFd, errno);
    }
    serverIdxOfSocket.erase(iter);
    // Local private DNS must use the device default network, not the network share upstream netId.
    uint16_t localNetId = static_cast<uint16_t>(DnsParamCache::GetInstance().GetDefaultNetwork());
    // Keep our own descriptor for the response: StopListen may close the listen socket while the
    // async task is still running, and a duplicated fd cannot be reused by another socket.
    int32_t sendFd = dup(proxySockFd);
    if (sendFd < 0) {
        NETNATIVE_LOGE("dup private dns proxy fd failed, errno: %{public}d", errno);
        return;
    }
    ffrt::submit([sendFd, clientSock, query, localNetId]() mutable {
        std::vector<uint8_t> response;
        int32_t ret = PrivateDnsResolver::GetInstance().Resolve(query.data(), query.size(), response,
                                                                localNetId);
        if ((ret != 0) || response.empty() ||
            !CheckDnsResponse(reinterpret_cast<char *>(response.data()), response.size())) {
            NETNATIVE_LOGE("private dns resolve failed, ret:%{public}d", ret);
            response = PrivateDnsResolver::MakeServFailResponse(query.data(), query.size());
        }
        if (!response.empty()) {
            DnsSendRecvParseData(sendFd, reinterpret_cast<char *>(response.data()),
                                 static_cast<int32_t>(response.size()), clientSock);
        }
        close(sendFd);
    }, {}, {}, ffrt::task_attr().name("PrivateDnsQuery"));
}
#endif

// LCOV_EXCL_START
void DnsProxyListen::SendDnsBack2Client(int32_t socketFd)
{
    NETNATIVE_LOG_D("epoll send back to client.");
    auto iter = serverIdxOfSocket.find(socketFd);
    if (iter == serverIdxOfSocket.end()) {
        NETNATIVE_LOGE("no idx found");
        return;
    }
    AlignedSockAddr &addrParse = iter->second.GetAddr();
    AlignedSockAddr &clientSock = iter->second.GetClientSock();
    // The answer goes back through the listen socket of the client family, while the receive
    // buffer length has to match the upstream socket, which may be of the other family.
    int32_t proxySocket = (clientSock.sa.sa_family == AF_INET) ? proxySockFd_ : proxySockFd6_;
    socklen_t addrLen = (iter->second.GetFamily() == AF_INET) ? sizeof(sockaddr_in) : sizeof(sockaddr_in6);
    char requesData[MAX_REQUESTDATA_LEN] = {0};
    int32_t resLen =
        PollUdpDataTransfer::PollUdpRecvData(socketFd, requesData, MAX_REQUESTDATA_LEN, addrParse, addrLen);
    if (resLen > 0 && CheckDnsResponse(requesData, MAX_REQUESTDATA_LEN)) {
        NETNATIVE_LOG_D("send %{public}d back to client.", socketFd);
        DnsSendRecvParseData(proxySocket, requesData, resLen, iter->second.GetClientSock());
        serverIdxOfSocket.erase(iter);
        return;
    }
    NETNATIVE_LOGE("response not correct, retry for next server.");
    SendRequest2Server(socketFd);
}

void DnsProxyListen::DnsSendRecvParseData(int32_t clientSocket, char *requesData, int32_t resLen,
                                          AlignedSockAddr &proxyAddr)
{
    socklen_t addrLen = 0;
    if (proxyAddr.sa.sa_family == AF_INET) {
        addrLen = sizeof(sockaddr_in);
    } else {
        addrLen = sizeof(sockaddr_in6);
    }
    if (PollUdpDataTransfer::PollUdpSendData(clientSocket, requesData, resLen, proxyAddr, addrLen) < 0) {
        NETNATIVE_LOGE("send failed %{public}d: %{public}s", errno, strerror(errno));
    }
}

void DnsProxyListen::StartListen(std::function<void(bool)> listenResult)
{
    {
        std::lock_guard<std::mutex> lock(listenExitMutex_);
        listenThreadRunning_ = true;
    }
    auto markStopped = [this]() {
        {
            std::lock_guard<std::mutex> lock(listenExitMutex_);
            listenThreadRunning_ = false;
        }
        listenExitCv_.notify_all();
    };
    NETNATIVE_LOGI("StartListen proxySockFd_ : %{public}d, proxySockFd6_ : %{public}d", proxySockFd_, proxySockFd6_);
    epoll_event proxyEvent;
    epoll_event proxy6Event;
    bool initResult = InitForListening(proxyEvent, proxy6Event);
    if (listenResult) {
        listenResult(initResult);
    }
    if (!initResult) {
        markStopped();
        return;
    }
    epoll_event eventsReceived[EPOLL_TASK_NUMBER];
    while (true) {
        bool end = false;
        int32_t nfds =
            epoll_wait(epollFd_, eventsReceived, EPOLL_TASK_NUMBER, serverIdxOfSocket.empty() ? -1 : EPOLL_TIMEOUT);
        NETNATIVE_LOG_D("now socket num: %{public}zu", serverIdxOfSocket.size());
        if (nfds < 0) {
            NETNATIVE_LOG_D("epoll errno: %{public}d", errno);
            continue; // now ignore all errno.
        }
        if (nfds == 0) {
            // dns timeout
            EpollTimeout();
            continue;
        }
        for (int i = 0; i < nfds; ++i) {
            if (eventsReceived[i].data.fd == proxySockFd_ || eventsReceived[i].data.fd == proxySockFd6_) {
                int32_t family = (eventsReceived[i].data.fd == proxySockFd_) ? AF_INET : AF_INET6;
                GetRequestAndTransmit(family);
            } else if (eventsReceived[i].data.fd == exitFd_) {
                end = GetExitFlag();
                break;
            } else {
                SendDnsBack2Client(eventsReceived[i].data.fd);
            }
        }
        if (end) {
            break;
        }
        CollectSocks();
    }
    clearResource();
    markStopped();
    NETNATIVE_LOGI("DnsProxyListen stop");
}
// LCOV_EXCL_STOP

void DnsProxyListen::GetRequestAndTransmit(int32_t family)
{
    NETNATIVE_LOG_D("epoll got request from client.");
    auto recvBuff = std::make_unique<RecvBuff>();
    if (recvBuff == nullptr) {
        NETNATIVE_LOGE("recvBuff mem failed");
        return;
    }
    (void)memset_s(recvBuff->questionsBuff, MAX_REQUESTDATA_LEN, 0, MAX_REQUESTDATA_LEN);

    auto clientAddr = std::make_unique<AlignedSockAddr>();
    if (clientAddr == nullptr) {
        NETNATIVE_LOGE("clientAddr mem failed");
        return;
    }

    if (family == AF_INET) {
        socklen_t len = sizeof(sockaddr_in);
        recvBuff->questionLen = recvfrom(proxySockFd_, recvBuff->questionsBuff, MAX_REQUESTDATA_LEN, 0,
                                         reinterpret_cast<sockaddr *>(&(clientAddr->sin)), &len);
    } else {
        socklen_t len = sizeof(sockaddr_in6);
        recvBuff->questionLen = recvfrom(proxySockFd6_, recvBuff->questionsBuff, MAX_REQUESTDATA_LEN, 0,
                                         reinterpret_cast<sockaddr *>(&(clientAddr->sin6)), &len);
    }
    if (recvBuff->questionLen <= 0) {
        NETNATIVE_LOGE("read errno %{public}d", errno);
        return;
    }
    if (!CheckDnsQuestion(recvBuff->questionsBuff, MAX_REQUESTDATA_LEN)) {
        NETNATIVE_LOGE("read buff is not dns question");
        return;
    }
    DnsParseBySocket(recvBuff, clientAddr);
}

// LCOV_EXCL_START
bool DnsProxyListen::GetExitFlag()
{
    uint64_t val;
    read(exitFd_, &val, sizeof(val));
    if (val == EPOLL_LOOP_EXIT) {
        return true;
    }
    return false;
}
// LCOV_EXCL_STOP

void DnsProxyListen::InitListenForIpv4()
{
    std::lock_guard<std::mutex> lock(listenerMutex_);
    if (proxySockFd_ < 0) {
        proxySockFd_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (proxySockFd_ < 0) {
            NETNATIVE_LOGE("proxySockFd_ create socket failed %{public}d", errno);
            return;
        }
        NETMANAGER_FDSAN_EXCHANGE(proxySockFd_, NETMANAGER_FDSAN_TAG);
    }
    int on = 1;
    // LCOV_EXCL_START
    if (setsockopt(proxySockFd_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)) < 0) {
        NETNATIVE_LOGE("setsockopt Ipv4 SO_REUSEADDR failed errno:%{public}d", errno);
        NETMANAGER_FDSAN_CLOSE(proxySockFd_, NETMANAGER_FDSAN_TAG);
        proxySockFd_ = -1;
        return;
    }
    // LCOV_EXCL_STOP
    sockaddr_in proxyAddr{};
    proxyAddr.sin_family = AF_INET;
    proxyAddr.sin_addr.s_addr = htonl(bindLoopbackOnly_.load() ? INADDR_LOOPBACK : INADDR_ANY);
    proxyAddr.sin_port = htons(DNS_PROXY_PORT);
    if (bind(proxySockFd_, (sockaddr *)&proxyAddr, sizeof(proxyAddr)) == -1) {
        NETNATIVE_LOGE("bind errno %{public}d: %{public}s", errno, strerror(errno));
        NETMANAGER_FDSAN_CLOSE(proxySockFd_, NETMANAGER_FDSAN_TAG);
        proxySockFd_ = -1;
        return;
    }
}

void DnsProxyListen::InitListenForIpv6()
{
    std::lock_guard<std::mutex> lock(listenerMutex_);
    if (proxySockFd6_ < 0) {
        proxySockFd6_ = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
        if (proxySockFd6_ < 0) {
            NETNATIVE_LOGE("proxySockFd6_ create socket failed %{public}d", errno);
            return;
        }
        NETMANAGER_FDSAN_EXCHANGE(proxySockFd6_, NETMANAGER_FDSAN_TAG);
    }
    sockaddr_in6 proxyAddr6{};
    proxyAddr6.sin6_family = AF_INET6;
    proxyAddr6.sin6_addr = bindLoopbackOnly_.load() ? in6addr_loopback : in6addr_any;
    proxyAddr6.sin6_port = htons(DNS_PROXY_PORT);
    int on = 1;
    // LCOV_EXCL_START
    if (setsockopt(proxySockFd6_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)) < 0) {
        NETNATIVE_LOGE("setsockopt Ipv6 SO_REUSEADDR failed errno:%{public}d", errno);
        NETMANAGER_FDSAN_CLOSE(proxySockFd6_, NETMANAGER_FDSAN_TAG);
        proxySockFd6_ = -1;
        return;
    }
    if (setsockopt(proxySockFd6_, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof(on)) < 0) {
        NETNATIVE_LOGE("setsockopt failed");
        NETMANAGER_FDSAN_CLOSE(proxySockFd6_, NETMANAGER_FDSAN_TAG);
        proxySockFd6_ = -1;
        return;
    }
    // LCOV_EXCL_STOP
    if (bind(proxySockFd6_, (sockaddr *)&proxyAddr6, sizeof(proxyAddr6)) == -1) {
        NETNATIVE_LOGE("bind6 errno %{public}d: %{public}s", errno, strerror(errno));
        NETMANAGER_FDSAN_CLOSE(proxySockFd6_, NETMANAGER_FDSAN_TAG);
        proxySockFd6_ = -1;
        return;
    }
}

bool DnsProxyListen::InitExitFdforListening()
{
    // LCOV_EXCL_START
    if (exitFd_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(exitFd_, NETMANAGER_FDSAN_TAG);
        exitFd_ = -1;
    }
    exitFd_ = eventfd(0, EFD_NONBLOCK);
    if (exitFd_ < 0) {
        NETNATIVE_LOGE("eventfd errno %{public}d: %{public}s", errno, strerror(errno));
        return false;
    } else {
        NETMANAGER_FDSAN_EXCHANGE(exitFd_, NETMANAGER_FDSAN_TAG);
        epoll_event exitEvent;
        exitEvent.data.fd = exitFd_;
        exitEvent.events = EPOLLIN;
        if (epoll_ctl(epollFd_, EPOLL_CTL_ADD, exitFd_, &exitEvent) < 0) {
            NETNATIVE_LOGE("EPOLL_CTL_ADD proxy errno %{public}d: %{public}s", errno, strerror(errno));
            return false;
        }
    }
    // LCOV_EXCL_STOP
    return true;
}

bool DnsProxyListen::InitForListening(epoll_event &proxyEvent, epoll_event &proxy6Event)
{
    InitListenForIpv4();
    InitListenForIpv6();
    // LCOV_EXCL_START
    if (epollFd_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(epollFd_, NETMANAGER_FDSAN_TAG);
        epollFd_ = -1;
    }
    epollFd_ = epoll_create1(0);
    if (epollFd_ < 0) {
        NETNATIVE_LOGE("epoll_create1 errno %{public}d: %{public}s", errno, strerror(errno));
        clearResource();
        return false;
    }
    NETMANAGER_FDSAN_EXCHANGE(epollFd_, NETMANAGER_FDSAN_TAG);
    if (proxySockFd_ >= 0) {
        proxyEvent.data.fd = proxySockFd_;
        proxyEvent.events = EPOLLIN;
        if (epoll_ctl(epollFd_, EPOLL_CTL_ADD, proxySockFd_, &proxyEvent) < 0) {
            NETNATIVE_LOGE("EPOLL_CTL_ADD proxy errno %{public}d: %{public}s", errno, strerror(errno));
            clearResource();
            return false;
        }
    }
    if (proxySockFd6_ > 0) {
        proxy6Event.data.fd = proxySockFd6_;
        proxy6Event.events = EPOLLIN;
        if (epoll_ctl(epollFd_, EPOLL_CTL_ADD, proxySockFd6_, &proxy6Event) < 0) {
            NETNATIVE_LOGE("EPOLL_CTL_ADD proxy6 errno %{public}d: %{public}s", errno, strerror(errno));
            clearResource();
            return false;
        }
    }
    if (proxySockFd_ < 0 && proxySockFd6_ < 0) {
        NETNATIVE_LOGE("InitForListening ipv4/ipv6 error!");
        clearResource();
        return false;
    }
    // LCOV_EXCL_STOP
    if (!InitExitFdforListening()) {
        clearResource();
        return false;
    }
    collectTime = std::chrono::system_clock::now() + std::chrono::milliseconds(EPOLL_TIMEOUT);
    return true;
}

// LCOV_EXCL_START
void DnsProxyListen::CollectSocks()
{
    if (std::chrono::system_clock::now() >= collectTime) {
        NETNATIVE_LOG_D("collect socks");
        std::list<int32_t> sockTemp;
        for (const auto &[sock, request] : serverIdxOfSocket) {
            if (std::chrono::system_clock::now() >= request.endTime) {
                sockTemp.push_back(sock);
            }
        }
        for (const auto sock : sockTemp) {
            SendRequest2Server(sock);
        }
        collectTime = std::chrono::system_clock::now() + std::chrono::milliseconds(EPOLL_TIMEOUT);
    }
}

void DnsProxyListen::EpollTimeout()
{
    NETNATIVE_LOGE("epoll timeout, try next server.");
    if (serverIdxOfSocket.size() > 0) {
        std::list<int32_t> sockTemp;
        std::transform(serverIdxOfSocket.cbegin(), serverIdxOfSocket.cend(), std::back_inserter(sockTemp),
                       [](auto &iter) { return iter.first; });
        for (const auto sock : sockTemp) {
            SendRequest2Server(sock);
        }
    }
    collectTime = std::chrono::system_clock::now() + std::chrono::milliseconds(EPOLL_TIMEOUT);
}
// LCOV_EXCL_STOP

bool DnsProxyListen::CheckDnsQuestion(char *recBuff, size_t recLen)
{
    if (recLen < DNS_HEAD_LENGTH) {
        return false;
    }
    char *recFlagBuff = recBuff + FLAG_BUFF_OFFSET;
    uint8_t flagBuff = static_cast<uint8_t>(*recFlagBuff);
    int reqFlag = (flagBuff & RESPONSE_FLAG) / RESPONSE_FLAG_USED;
    if (reqFlag) {
        return false; // answer
    } else {
        return true; // question
    }
}

bool DnsProxyListen::CheckDnsResponse(char *recBuff, size_t recLen)
{
    if (recLen < FLAG_BUFF_LEN + FLAG_BUFF_OFFSET) {
        return false;
    }
    char *recFlagBuff = recBuff + FLAG_BUFF_OFFSET;
    uint8_t flagBuff = static_cast<uint8_t>(*recFlagBuff);
    int reqFlag = (flagBuff & RESPONSE_FLAG) / RESPONSE_FLAG_USED;
    if (reqFlag) {
        return true; // answer
    } else {
        return false; // question
    }
}

bool DnsProxyListen::IsLoopbackClient(const AlignedSockAddr &clientSock)
{
    if (clientSock.sa.sa_family == AF_INET) {
        return clientSock.sin.sin_addr.s_addr == EPOLL_LOOP_ADDR;
    }
    if (clientSock.sa.sa_family == AF_INET6) {
        return IN6_IS_ADDR_LOOPBACK(&clientSock.sin6.sin6_addr);
    }
    return false;
}

void DnsProxyListen::OnListen()
{
    DnsProxyListen::proxyListenSwitch_ = true;
    NETNATIVE_LOGI("DnsProxy OnListen");
}

void DnsProxyListen::OffListen()
{
    DnsProxyListen::proxyListenSwitch_ = false;
    if (proxySockFd_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(proxySockFd_, NETMANAGER_FDSAN_TAG);
        proxySockFd_ = -1;
    }
    if (proxySockFd6_ > 0) {
        NETMANAGER_FDSAN_CLOSE(proxySockFd6_, NETMANAGER_FDSAN_TAG);
        proxySockFd6_ = -1;
    }
    uint64_t val = EPOLL_LOOP_EXIT;
    if (exitFd_ > 0) {
        write(exitFd_, &val, sizeof(val));
    }
    NETNATIVE_LOGI("DnsProxy OffListen");
}

void DnsProxyListen::SetParseNetId(uint16_t netId)
{
    DnsProxyListen::netId_ = netId;
    NETNATIVE_LOGI("SetParseNetId");
}

void DnsProxyListen::SetBindLoopbackOnly(bool loopbackOnly)
{
    bindLoopbackOnly_.store(loopbackOnly);
}

bool DnsProxyListen::IsBindLoopbackOnly() const
{
    return bindLoopbackOnly_.load();
}

bool DnsProxyListen::IsListening() const
{
    return DnsProxyListen::proxyListenSwitch_.load();
}

bool DnsProxyListen::WaitListenStopped(int32_t timeoutMs)
{
    if (timeoutMs < 0) {
        timeoutMs = 0;
    }
    std::unique_lock<std::mutex> lock(listenExitMutex_);
    return listenExitCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                                  [this]() { return !listenThreadRunning_.load(); });
}

void DnsProxyListen::clearResource()
{
    if (proxySockFd_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(proxySockFd_, NETMANAGER_FDSAN_TAG);
        proxySockFd_ = -1;
    }
    if (proxySockFd6_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(proxySockFd6_, NETMANAGER_FDSAN_TAG);
        proxySockFd6_ = -1;
    }
    if (epollFd_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(epollFd_, NETMANAGER_FDSAN_TAG);
        epollFd_ = -1;
    }
    if (exitFd_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(exitFd_, NETMANAGER_FDSAN_TAG);
        exitFd_ = -1;
    }
    serverIdxOfSocket.clear();
}

template<typename... Args>
auto DnsProxyListen::DnsSocketHolder::emplace(Args&&... args) ->
decltype(DnsSocketHolderBase::emplace(std::forward<Args>(args)...))
{
    if (size() >= MAX_SOCKET_CAPACITY) {
        NETNATIVE_LOG_D("Socket num over capacity, throw oldest socket.");
        DnsSocketHolderBase::erase(lruCache.front());
        lruCache.pop_front();
    }
    auto iter = DnsSocketHolderBase::emplace(std::forward<Args>(args)...);
    iter.first->second.SetLruIterator(lruCache.insert(lruCache.end(), iter.first));
    return iter;
}

auto DnsProxyListen::DnsSocketHolder::erase(iterator position) -> decltype(DnsSocketHolderBase::erase(position))
{
    lruCache.erase(position->second.GetLruIterator());
    return DnsSocketHolderBase::erase(position);
}

auto DnsProxyListen::DnsSocketHolder::clear() -> decltype(DnsSocketHolderBase::clear())
{
    lruCache.clear();
    return DnsSocketHolderBase::clear();
}
} // namespace nmd
} // namespace OHOS
