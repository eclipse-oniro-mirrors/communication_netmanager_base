/*
 * Copyright (c) 2025 Huawei Device Co., Ltd.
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

#include <gtest/gtest.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef GTEST_API_
#define private public
#define protected public
#endif

#include "private_dns_resolver.h"

#ifdef FEATURE_PRIVATE_DNS_ENABLE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "dns_param_cache.h"
#include "net_manager_constants.h"
#endif

namespace OHOS {
namespace nmd {
namespace {
using namespace testing::ext;
#ifdef FEATURE_PRIVATE_DNS_ENABLE
constexpr size_t DNS_HEADER_LEN = 12;
constexpr size_t DNS_MAX_QUERY_LEN = 4096;
constexpr uint8_t DNS_FLAG_QR = 0x80;
constexpr uint8_t DNS_RCODE_MASK = 0x0F;
constexpr uint8_t DNS_RCODE_SERVFAIL = 2;
constexpr uint16_t DNS_TYPE_A = 1;
constexpr uint16_t DNS_CLASS_IN = 1;

// Test-only netIds, kept away from the real network ids used by the service.
constexpr uint16_t TEST_NET_ID_LOOPBACK = 1201;
constexpr uint16_t TEST_NET_ID_EMPTY = 1202;
constexpr uint16_t TEST_NET_ID_MIXED = 1203;
constexpr uint16_t TEST_NET_ID_UNREACHABLE = 1204;
constexpr uint16_t TEST_NET_ID_UNCONFIGURED = 65000;

// Build a syntactically valid single-question DNS query so that question parsing
// (the same logic used by ValidateDnsResponse) can be exercised deterministically.
std::vector<uint8_t> BuildDnsQuery(const std::string &hostName, uint16_t qType = DNS_TYPE_A)
{
    std::vector<uint8_t> query = {0x12, 0x34, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    size_t start = 0;
    while (start < hostName.size()) {
        size_t end = hostName.find('.', start);
        if (end == std::string::npos) {
            end = hostName.size();
        }
        query.push_back(static_cast<uint8_t>(end - start));
        query.insert(query.end(), hostName.begin() + start, hostName.begin() + end);
        start = end + 1;
    }
    query.push_back(0);
    query.push_back(static_cast<uint8_t>(qType >> 8));
    query.push_back(static_cast<uint8_t>(qType & 0xFF));
    query.push_back(static_cast<uint8_t>(DNS_CLASS_IN >> 8));
    query.push_back(static_cast<uint8_t>(DNS_CLASS_IN & 0xFF));
    return query;
}

void SetPrivateDnsState(int32_t mode, const std::string &hostName)
{
    auto &cache = DnsParamCache::GetInstance();
    std::lock_guard<std::mutex> lock(cache.privateDnsMutex_);
    cache.privateDnsMode_ = mode;
    cache.privateDnsServerName_ = hostName;
}

// CreateCacheForNet returns -EEXIST when a previous run already registered the netId.
void EnsureCacheForNet(uint16_t netId, bool isVpnNet = false)
{
    int32_t ret = DnsParamCache::GetInstance().CreateCacheForNet(netId, isVpnNet);
    ASSERT_TRUE((ret == 0) || (ret == -EEXIST)) << "CreateCacheForNet failed, ret=" << ret;
}
#endif
} // namespace

class PrivateDnsResolverTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
};

void PrivateDnsResolverTest::SetUpTestCase() {}

void PrivateDnsResolverTest::TearDownTestCase() {}

void PrivateDnsResolverTest::SetUp()
{
#ifdef FEATURE_PRIVATE_DNS_ENABLE
    (void)DnsParamCache::GetInstance().SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
#endif
}

void PrivateDnsResolverTest::TearDown()
{
#ifdef FEATURE_PRIVATE_DNS_ENABLE
    (void)DnsParamCache::GetInstance().SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
    (void)DnsParamCache::GetInstance().DestroyNetworkCache(TEST_NET_ID_LOOPBACK);
    (void)DnsParamCache::GetInstance().DestroyNetworkCache(TEST_NET_ID_EMPTY);
    (void)DnsParamCache::GetInstance().DestroyNetworkCache(TEST_NET_ID_MIXED);
    (void)DnsParamCache::GetInstance().DestroyNetworkCache(TEST_NET_ID_UNREACHABLE);
    PrivateDnsResolver::ClearConnectionCache();
#endif
}

#ifdef FEATURE_PRIVATE_DNS_ENABLE
HWTEST_F(PrivateDnsResolverTest, ResolveShouldReturnFailWhenPrivateDnsDisabled, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, ""), 0);
    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response;
    EXPECT_NE(PrivateDnsResolver::GetInstance().Resolve(query.data(), query.size(), response), 0);
    EXPECT_TRUE(response.empty());
}

HWTEST_F(PrivateDnsResolverTest, ResolveShouldRejectInvalidQuery, TestSize.Level1)
{
    auto &resolver = PrivateDnsResolver::GetInstance();
    std::vector<uint8_t> query(DNS_HEADER_LEN, 0);
    std::vector<uint8_t> response;
    EXPECT_NE(resolver.Resolve(nullptr, DNS_HEADER_LEN, response), 0);
    EXPECT_NE(resolver.Resolve(query.data(), DNS_HEADER_LEN - 1, response), 0);
    std::vector<uint8_t> bigQuery(DNS_MAX_QUERY_LEN + 1, 0);
    EXPECT_NE(resolver.Resolve(bigQuery.data(), bigQuery.size(), response), 0);
    EXPECT_TRUE(response.empty());
}

HWTEST_F(PrivateDnsResolverTest, ResolveShouldClearResponseBeforeHandlingFailure, TestSize.Level1)
{
    // A stale response buffer must not leak into the caller when Resolve rejects the query.
    std::vector<uint8_t> response = {0xAA, 0xBB, 0xCC};
    EXPECT_NE(PrivateDnsResolver::GetInstance().Resolve(nullptr, DNS_HEADER_LEN, response), 0);
    EXPECT_TRUE(response.empty());

    response = {0x11, 0x22};
    std::vector<uint8_t> shortQuery(DNS_HEADER_LEN - 1, 0);
    EXPECT_NE(PrivateDnsResolver::GetInstance().Resolve(shortQuery.data(), shortQuery.size(), response), 0);
    EXPECT_TRUE(response.empty());
}

HWTEST_F(PrivateDnsResolverTest, ResolveShouldBuildServFailWhenStrictModeWithoutHostName, TestSize.Level1)
{
    SetPrivateDnsState(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "");
    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response;
    EXPECT_EQ(PrivateDnsResolver::GetInstance().Resolve(query.data(), query.size(), response), 0);
    ASSERT_EQ(response.size(), query.size());
    EXPECT_NE(static_cast<uint8_t>(response[2] & DNS_FLAG_QR), 0);
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

HWTEST_F(PrivateDnsResolverTest, ResolveShouldBuildServFailWhenStrictModeWithInvalidHostName, TestSize.Level1)
{
    // SetPrivateDnsConfig rejects invalid names, so inject the state directly to prove the
    // resolver re-validates the configured name before attempting any network operation.
    SetPrivateDnsState(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "bad host name");
    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response;
    EXPECT_EQ(PrivateDnsResolver::GetInstance().Resolve(query.data(), query.size(), response), 0);
    ASSERT_EQ(response.size(), query.size());
    EXPECT_NE(static_cast<uint8_t>(response[2] & DNS_FLAG_QR), 0);
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

HWTEST_F(PrivateDnsResolverTest, ResolveShouldBuildServFailWhenAutoModeHasNoNetworkConfig, TestSize.Level1)
{
    ASSERT_EQ(DnsParamCache::GetInstance().SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, ""), 0);
    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response;
    // No resolver config exists for this netId, so AUTO must fall back to SERVFAIL.
    EXPECT_EQ(PrivateDnsResolver::GetInstance().Resolve(query.data(), query.size(), response,
                                                        TEST_NET_ID_UNCONFIGURED), 0);
    ASSERT_EQ(response.size(), query.size());
    EXPECT_NE(static_cast<uint8_t>(response[2] & DNS_FLAG_QR), 0);
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

HWTEST_F(PrivateDnsResolverTest, ResolveShouldBuildServFailWhenAutoModeOnlyHasLoopbackServers, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    EnsureCacheForNet(TEST_NET_ID_LOOPBACK);
    std::vector<std::string> servers = {"127.0.0.1", "0.0.0.0", "::1"};
    ASSERT_EQ(cache.SetResolverConfig(TEST_NET_ID_LOOPBACK, 0, 0, servers, {}), 0);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, ""), 0);

    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response;
    // Loopback servers are filtered out by GetNetworkServers, so no socket is opened.
    EXPECT_EQ(PrivateDnsResolver::GetInstance().Resolve(query.data(), query.size(), response, TEST_NET_ID_LOOPBACK), 0);
    ASSERT_EQ(response.size(), query.size());
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

HWTEST_F(PrivateDnsResolverTest, ResolveShouldBuildServFailWhenAutoModeHasEmptyServerList, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    EnsureCacheForNet(TEST_NET_ID_EMPTY);
    ASSERT_EQ(cache.SetResolverConfig(TEST_NET_ID_EMPTY, 0, 0, {}, {}), 0);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, ""), 0);

    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response;
    EXPECT_EQ(PrivateDnsResolver::GetInstance().Resolve(query.data(), query.size(), response, TEST_NET_ID_EMPTY), 0);
    ASSERT_EQ(response.size(), query.size());
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

HWTEST_F(PrivateDnsResolverTest, ResolveShouldHonorMaxRequestDataLenBoundary, TestSize.Level1)
{
    // MAX_REQUESTDATA_LEN is 4096: exactly 4096 bytes is accepted, 4097 is rejected.
    SetPrivateDnsState(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "");
    std::vector<uint8_t> maxQuery(DNS_MAX_QUERY_LEN, 0); // qdCount == 0, valid header-only query
    std::vector<uint8_t> response;
    EXPECT_EQ(PrivateDnsResolver::GetInstance().Resolve(maxQuery.data(), maxQuery.size(), response), 0);
    EXPECT_EQ(response.size(), DNS_HEADER_LEN);

    std::vector<uint8_t> overQuery(DNS_MAX_QUERY_LEN + 1, 0);
    response.assign(3, 0xFF);
    EXPECT_NE(PrivateDnsResolver::GetInstance().Resolve(overQuery.data(), overQuery.size(), response), 0);
    EXPECT_TRUE(response.empty());
}

HWTEST_F(PrivateDnsResolverTest, MakeServFailResponseShouldPreserveQuestionAndSetFlags, TestSize.Level1)
{
    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    ASSERT_EQ(query.size(), DNS_HEADER_LEN + 13 + 4);
    std::vector<uint8_t> response = PrivateDnsResolver::MakeServFailResponse(query.data(), query.size());
    ASSERT_EQ(response.size(), query.size());
    // ID and question section must be preserved verbatim.
    EXPECT_EQ(response[0], query[0]);
    EXPECT_EQ(response[1], query[1]);
    EXPECT_EQ(std::memcmp(response.data() + DNS_HEADER_LEN, query.data() + DNS_HEADER_LEN,
                          query.size() - DNS_HEADER_LEN), 0);
    // QR set, RCODE == SERVFAIL, answer/authority/additional counts cleared.
    EXPECT_NE(static_cast<uint8_t>(response[2] & DNS_FLAG_QR), 0);
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
    for (size_t i = 6; i < DNS_HEADER_LEN; i++) {
        EXPECT_EQ(response[i], 0) << "count byte " << i << " should be zeroed";
    }
}

HWTEST_F(PrivateDnsResolverTest, MakeServFailResponseShouldRejectInvalidInput, TestSize.Level1)
{
    std::vector<uint8_t> header(DNS_HEADER_LEN, 0);
    EXPECT_TRUE(PrivateDnsResolver::MakeServFailResponse(nullptr, DNS_HEADER_LEN).empty());
    EXPECT_TRUE(PrivateDnsResolver::MakeServFailResponse(header.data(), DNS_HEADER_LEN - 1).empty());

    std::vector<uint8_t> overQuery(DNS_MAX_QUERY_LEN + 1, 0);
    EXPECT_TRUE(PrivateDnsResolver::MakeServFailResponse(overQuery.data(), overQuery.size()).empty());
}

HWTEST_F(PrivateDnsResolverTest, MakeServFailResponseShouldHandleZeroQuestionCount, TestSize.Level1)
{
    std::vector<uint8_t> header(DNS_HEADER_LEN, 0);
    header[0] = 0xAB;
    header[1] = 0xCD;
    std::vector<uint8_t> response = PrivateDnsResolver::MakeServFailResponse(header.data(), header.size());
    ASSERT_EQ(response.size(), DNS_HEADER_LEN);
    EXPECT_EQ(response[0], 0xAB);
    EXPECT_EQ(response[1], 0xCD);
    EXPECT_NE(static_cast<uint8_t>(response[2] & DNS_FLAG_QR), 0);
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

HWTEST_F(PrivateDnsResolverTest, MakeServFailResponseShouldRejectTruncatedQuestion, TestSize.Level1)
{
    // Header claims one question but no question bytes follow.
    std::vector<uint8_t> query(DNS_HEADER_LEN, 0);
    query[5] = 0x01;
    EXPECT_TRUE(PrivateDnsResolver::MakeServFailResponse(query.data(), query.size()).empty());
}

HWTEST_F(PrivateDnsResolverTest, MakeServFailResponseShouldRejectInvalidLabelLength, TestSize.Level1)
{
    // 0x40 is neither a normal label length nor a compression pointer.
    std::vector<uint8_t> query(DNS_HEADER_LEN, 0);
    query[5] = 0x01;
    query.push_back(0x40);
    query.push_back(0x00);
    EXPECT_TRUE(PrivateDnsResolver::MakeServFailResponse(query.data(), query.size()).empty());
}

HWTEST_F(PrivateDnsResolverTest, MakeServFailResponseShouldHandleCompressionPointerInQuestion, TestSize.Level1)
{
    // Question name is a compression pointer (0xC0 0x0C) followed by qtype/qclass.
    std::vector<uint8_t> query(DNS_HEADER_LEN, 0);
    query[5] = 0x01;
    query.push_back(0xC0);
    query.push_back(0x0C);
    query.push_back(0x00);
    query.push_back(0x01);
    query.push_back(0x00);
    query.push_back(0x01);
    std::vector<uint8_t> response = PrivateDnsResolver::MakeServFailResponse(query.data(), query.size());
    ASSERT_EQ(response.size(), DNS_HEADER_LEN + 2 + 4);
    EXPECT_NE(static_cast<uint8_t>(response[2] & DNS_FLAG_QR), 0);
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

HWTEST_F(PrivateDnsResolverTest, ClearConnectionCacheShouldBeIdempotent, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    EnsureCacheForNet(TEST_NET_ID_LOOPBACK);
    ASSERT_EQ(cache.SetResolverConfig(TEST_NET_ID_LOOPBACK, 0, 0, {"127.0.0.1"}, {}), 0);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, ""), 0);

    // Clearing an empty/populated cache repeatedly must not crash or corrupt later behaviour.
    PrivateDnsResolver::ClearConnectionCache();
    PrivateDnsResolver::ClearConnectionCache();
    PrivateDnsResolver::ClearConnectionCache();

    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response = PrivateDnsResolver::MakeServFailResponse(query.data(), query.size());
    ASSERT_EQ(response.size(), query.size());
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

HWTEST_F(PrivateDnsResolverTest, ResolveShouldBeThreadSafeUnderConcurrentCalls, TestSize.Level1)
{
    ASSERT_EQ(DnsParamCache::GetInstance().SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, ""), 0);
    const std::vector<uint8_t> query = BuildDnsQuery("example.com");
    constexpr int32_t threadCount = 8;
    constexpr int32_t iterations = 50;
    std::atomic<int32_t> failures {0};
    std::vector<std::thread> threads;
    threads.reserve(threadCount);
    for (int32_t t = 0; t < threadCount; t++) {
        threads.emplace_back([&query, &failures]() {
            for (int32_t i = 0; i < iterations; i++) {
                std::vector<uint8_t> response;
                int32_t ret = PrivateDnsResolver::GetInstance().Resolve(query.data(), query.size(), response);
                if ((ret == 0) || !response.empty()) {
                    failures.fetch_add(1);
                }
                std::vector<uint8_t> servFail =
                    PrivateDnsResolver::MakeServFailResponse(query.data(), query.size());
                if (servFail.size() != query.size()) {
                    failures.fetch_add(1);
                }
                if ((i % 10) == 0) {
                    PrivateDnsResolver::ClearConnectionCache();
                }
            }
        });
    }
    for (auto &thread : threads) {
        thread.join();
    }
    EXPECT_EQ(failures.load(), 0);
}

HWTEST_F(PrivateDnsResolverTest, IsValidPrivateDnsHostNameShouldAcceptValidNames, TestSize.Level1)
{
    EXPECT_TRUE(NetManagerStandard::IsValidPrivateDnsHostName("dot.pub"));
    EXPECT_TRUE(NetManagerStandard::IsValidPrivateDnsHostName("1dot1dot1dot1.cloudflare-dns.com"));
    EXPECT_TRUE(NetManagerStandard::IsValidPrivateDnsHostName("8.8.8.8"));
    EXPECT_TRUE(NetManagerStandard::IsValidPrivateDnsHostName("::1"));
    EXPECT_TRUE(NetManagerStandard::IsValidPrivateDnsHostName("2001:db8::1"));
    EXPECT_TRUE(NetManagerStandard::IsValidPrivateDnsHostName("a-b"));
    // A single trailing root dot is normalized away before the label check.
    EXPECT_TRUE(NetManagerStandard::IsValidPrivateDnsHostName("dot.pub."));
    // A 63-byte label is the maximum allowed.
    EXPECT_TRUE(NetManagerStandard::IsValidPrivateDnsHostName(std::string(63, 'a')));
    // 253 bytes total is the maximum allowed.
    std::string maxName;
    for (int i = 0; i < 3; i++) {
        maxName.append(std::string(63, 'a'));
        maxName.push_back('.');
    }
    maxName.append(std::string(61, 'a'));
    ASSERT_EQ(maxName.size(), 253);
    EXPECT_TRUE(NetManagerStandard::IsValidPrivateDnsHostName(maxName));
}

HWTEST_F(PrivateDnsResolverTest, IsValidPrivateDnsHostNameShouldRejectInvalidNames, TestSize.Level1)
{
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName(""));
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName(".dot.pub"));
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName("."));
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName("dot.pub.."));
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName("a..b"));
    // A colon is only legal inside an IPv6 literal, never as a host:port separator.
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName("dot.pub:853"));
    // Underscore is no longer a legal host-name character.
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName("a-b_c"));
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName("_"));
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName(std::string(64, 'a')));
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName(std::string(254, 'a')));
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName("bad host"));
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName("dot/pub"));
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName("dot!pub"));
}

/**
 * @tc.name  : NormalizePrivateDnsHostNameShouldTrimSingleTrailingDot
 * @tc.number: PrivateDnsResolverTest_PrivateDns_006
 * @tc.desc  : A single trailing root dot is removed from an FQDN; a lone dot, the empty string and
 *             an already-normalized name are returned unchanged.
 */
HWTEST_F(PrivateDnsResolverTest, NormalizePrivateDnsHostNameShouldTrimSingleTrailingDot, TestSize.Level1)
{
    EXPECT_EQ(NetManagerStandard::NormalizePrivateDnsHostName("dot.pub."), "dot.pub");
    EXPECT_EQ(NetManagerStandard::NormalizePrivateDnsHostName("dot.pub"), "dot.pub");
    EXPECT_EQ(NetManagerStandard::NormalizePrivateDnsHostName("."), ".");
    EXPECT_EQ(NetManagerStandard::NormalizePrivateDnsHostName(""), "");
    // Only one trailing dot is trimmed; a second root dot leaves an empty label behind.
    EXPECT_EQ(NetManagerStandard::NormalizePrivateDnsHostName("dot.pub.."), "dot.pub.");
}

HWTEST_F(PrivateDnsResolverTest, SetPrivateDnsConfigShouldValidateModeAndHostName, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    EXPECT_EQ(cache.SetPrivateDnsConfig(0, ""), -EINVAL);
    EXPECT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT + 1, ""), -EINVAL);
    EXPECT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, ""), -EINVAL);
    EXPECT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "bad host"), -EINVAL);
    EXPECT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, "dot.pub"), 0);
    int32_t mode = NetManagerStandard::PRIVATE_DNS_MODE_OFF;
    std::string hostName;
    ASSERT_EQ(cache.GetPrivateDnsConfig(mode, hostName), 0);
    EXPECT_EQ(mode, NetManagerStandard::PRIVATE_DNS_MODE_AUTO);
    EXPECT_EQ(hostName, "dot.pub");
}

/**
 * @tc.name  : ResolveStrictShouldBuildServFailWhenValidHostHasNoNetworkConfig
 * @tc.number: PrivateDnsResolverTest_PrivateDns_001
 * @tc.desc  : A valid STRICT host name with no resolver config for the netId fails bootstrap and
 *             must return SERVFAIL without opening any socket.
 */
HWTEST_F(PrivateDnsResolverTest, ResolveStrictShouldBuildServFailWhenValidHostHasNoNetworkConfig, TestSize.Level1)
{
    SetPrivateDnsState(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub");
    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response;
    EXPECT_EQ(PrivateDnsResolver::GetInstance().Resolve(query.data(), query.size(), response,
                                                        TEST_NET_ID_UNCONFIGURED), 0);
    ASSERT_EQ(response.size(), query.size());
    EXPECT_NE(static_cast<uint8_t>(response[2] & DNS_FLAG_QR), 0);
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

/**
 * @tc.name  : MakeServFailResponseShouldHandleMultipleQuestions
 * @tc.number: PrivateDnsResolverTest_PrivateDns_002
 * @tc.desc  : A query with two questions is parsed through the full question loop and preserved
 *             verbatim in the SERVFAIL response.
 */
HWTEST_F(PrivateDnsResolverTest, MakeServFailResponseShouldHandleMultipleQuestions, TestSize.Level1)
{
    std::vector<uint8_t> query(DNS_HEADER_LEN, 0);
    query[5] = 0x02; // qdCount = 2
    for (int i = 0; i < 2; i++) {
        query.push_back(0x03);
        query.push_back('a');
        query.push_back('b');
        query.push_back('c');
        query.push_back(0x00);
        query.push_back(0x00);
        query.push_back(0x01);
        query.push_back(0x00);
        query.push_back(0x01);
    }
    std::vector<uint8_t> response = PrivateDnsResolver::MakeServFailResponse(query.data(), query.size());
    ASSERT_EQ(response.size(), query.size());
    EXPECT_NE(static_cast<uint8_t>(response[2] & DNS_FLAG_QR), 0);
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

/**
 * @tc.name  : MakeServFailResponseShouldRejectTruncatedName
 * @tc.number: PrivateDnsResolverTest_PrivateDns_003
 * @tc.desc  : A label length that runs past the packet end must be rejected.
 */
HWTEST_F(PrivateDnsResolverTest, MakeServFailResponseShouldRejectTruncatedName, TestSize.Level1)
{
    std::vector<uint8_t> query(DNS_HEADER_LEN, 0);
    query[5] = 0x01;
    query.push_back(0x05);
    query.push_back('a');
    query.push_back('b');
    EXPECT_TRUE(PrivateDnsResolver::MakeServFailResponse(query.data(), query.size()).empty());
}

/**
 * @tc.name  : MakeServFailResponseShouldRejectTruncatedCompressionPointer
 * @tc.number: PrivateDnsResolverTest_PrivateDns_004
 * @tc.desc  : A compression pointer with no second byte must be rejected.
 */
HWTEST_F(PrivateDnsResolverTest, MakeServFailResponseShouldRejectTruncatedCompressionPointer, TestSize.Level1)
{
    std::vector<uint8_t> query(DNS_HEADER_LEN, 0);
    query[5] = 0x01;
    query.push_back(0xC0);
    EXPECT_TRUE(PrivateDnsResolver::MakeServFailResponse(query.data(), query.size()).empty());
}

/**
 * @tc.name  : IsValidPrivateDnsHostNameShouldRejectSingleOverlongLabel
 * @tc.number: PrivateDnsResolverTest_PrivateDns_005
 * @tc.desc  : A 253-byte single label passes the total-length check but exceeds the 63-byte label
 *             limit, so it must be rejected by the per-label length branch.
 */
HWTEST_F(PrivateDnsResolverTest, IsValidPrivateDnsHostNameShouldRejectSingleOverlongLabel, TestSize.Level1)
{
    // Branch: IsValidPrivateDnsHostName total-length check passes (size == 253), then
    // IsValidHostNameLabel rejects label.size() > 63.
    std::string singleLabelHost(253, 'a');
    ASSERT_EQ(singleLabelHost.size(), 253);
    EXPECT_FALSE(NetManagerStandard::IsValidPrivateDnsHostName(singleLabelHost));
}
namespace {
// Bind a UDP socket on 127.0.0.1 with an ephemeral port; returns the fd or -1.
int32_t BindLoopbackUdp(uint16_t &port)
{
    int32_t fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        return -1;
    }
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    socklen_t len = sizeof(addr);
    if (getsockname(fd, reinterpret_cast<struct sockaddr *>(&addr), &len) != 0) {
        close(fd);
        return -1;
    }
    port = ntohs(addr.sin_port);
    return fd;
}

// Wait for one datagram on fd (bounded by a short receive timeout) and reply with response.
void ServeOneUdpResponse(int32_t fd, const std::vector<uint8_t> &response)
{
    struct timeval tv = {0, 500 * 1000};
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    std::vector<uint8_t> request(512);
    struct sockaddr_storage peer = {};
    socklen_t peerLen = sizeof(peer);
    ssize_t recvLen = recvfrom(fd, request.data(), request.size(), 0,
                               reinterpret_cast<struct sockaddr *>(&peer), &peerLen);
    if (recvLen <= 0) {
        return;
    }
    (void)sendto(fd, response.data(), response.size(), 0,
                 reinterpret_cast<struct sockaddr *>(&peer), peerLen);
}

// Reply that ValidateDnsResponse accepts for any query: same ID/question, QR set, RCODE 0.
std::vector<uint8_t> BuildNoErrorResponse(const std::vector<uint8_t> &query)
{
    std::vector<uint8_t> response = query;
    response[2] = static_cast<uint8_t>(response[2] | DNS_FLAG_QR);
    response[3] = static_cast<uint8_t>(response[3] & 0xF0);
    response[6] = 0;
    response[7] = 0;
    response[8] = 0;
    response[9] = 0;
    response[10] = 0;
    response[11] = 0;
    return response;
}
} // namespace

HWTEST_F(PrivateDnsResolverTest, GetNetworkServersShouldReturnErrorWhenNetIdUnconfigured, TestSize.Level1)
{
    std::vector<std::string> servers;
    EXPECT_NE(PrivateDnsResolver::GetNetworkServers(TEST_NET_ID_UNCONFIGURED, servers), 0);
}

HWTEST_F(PrivateDnsResolverTest, GetNetworkServersShouldFilterLoopbackAndKeepValidServers, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    EnsureCacheForNet(TEST_NET_ID_MIXED);
    ASSERT_EQ(cache.SetResolverConfig(TEST_NET_ID_MIXED, 0, 0,
        {"127.0.0.1", "0.0.0.0", "::1", "", "8.8.8.8", "2001:4860:4860::8888"}, {}), 0);

    std::vector<std::string> servers;
    ASSERT_EQ(PrivateDnsResolver::GetNetworkServers(TEST_NET_ID_MIXED, servers), 0);
    ASSERT_EQ(servers.size(), 2U);
    for (const auto &server : servers) {
        EXPECT_NE(server, "127.0.0.1");
        EXPECT_NE(server, "0.0.0.0");
        EXPECT_NE(server, "::1");
        EXPECT_FALSE(server.empty());
    }
}

HWTEST_F(PrivateDnsResolverTest, GetNetworkServersShouldReturnErrorWhenOnlyLoopbackConfigured, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    EnsureCacheForNet(TEST_NET_ID_LOOPBACK);
    ASSERT_EQ(cache.SetResolverConfig(TEST_NET_ID_LOOPBACK, 0, 0, {"127.0.0.1", "0.0.0.0", "::1"}, {}), 0);
    std::vector<std::string> servers;
    EXPECT_NE(PrivateDnsResolver::GetNetworkServers(TEST_NET_ID_LOOPBACK, servers), 0);
}

HWTEST_F(PrivateDnsResolverTest, BuildServFailShouldReturnErrorOnShortOrTruncatedQuery, TestSize.Level1)
{
    std::vector<uint8_t> response = {0xAA};
    std::vector<uint8_t> shortQuery(DNS_HEADER_LEN - 1, 0);
    EXPECT_EQ(PrivateDnsResolver::BuildServFail(shortQuery.data(), shortQuery.size(), response), -1);
    EXPECT_TRUE(response.empty());

    response = {0xBB};
    std::vector<uint8_t> truncated(DNS_HEADER_LEN, 0);
    truncated[5] = 0x01; // qdCount = 1 but no question bytes follow.
    EXPECT_EQ(PrivateDnsResolver::BuildServFail(truncated.data(), truncated.size(), response), -1);
    EXPECT_TRUE(response.empty());
}

HWTEST_F(PrivateDnsResolverTest, ResolveOverTlsShouldFailWhenDeadlineAlreadyExpired, TestSize.Level1)
{
    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response = {0x01, 0x02, 0x03};
    auto deadline = std::chrono::steady_clock::now() - std::chrono::milliseconds(1);
    EXPECT_EQ(PrivateDnsResolver::ResolveOverTls("127.0.0.1", "127.0.0.1", true, query.data(), query.size(),
                                                 response, deadline, 0), -1);
    EXPECT_TRUE(response.empty());
}

HWTEST_F(PrivateDnsResolverTest, ResolveOverTlsShouldFailWhenLoopbackPortNotListening, TestSize.Level1)
{
    // DNS_TLS_PORT (853) is used internally; a closed loopback port refuses the connection quickly,
    // exercising the temporary-connection failure and cleanup path.
    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(800);
    EXPECT_EQ(PrivateDnsResolver::ResolveOverTls("127.0.0.1", "127.0.0.1", true, query.data(), query.size(),
                                                 response, deadline, 0), -1);
    EXPECT_TRUE(response.empty());
}

HWTEST_F(PrivateDnsResolverTest, ResolveStrictShouldServFailForIpLiteralWhenTlsFails, TestSize.Level1)
{
    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response;
    EXPECT_EQ(PrivateDnsResolver::ResolveStrict("127.0.0.1", query.data(), query.size(), response, 0), 0);
    ASSERT_EQ(response.size(), query.size());
    EXPECT_NE(static_cast<uint8_t>(response[2] & DNS_FLAG_QR), 0);
    EXPECT_EQ(static_cast<uint8_t>(response[3] & DNS_RCODE_MASK), DNS_RCODE_SERVFAIL);
}

HWTEST_F(PrivateDnsResolverTest, BootstrapShouldFailWhenNetIdUnconfigured, TestSize.Level1)
{
    std::vector<std::string> addresses;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    EXPECT_EQ(PrivateDnsResolver::Bootstrap("dot.pub", addresses, deadline, TEST_NET_ID_UNCONFIGURED), -1);
    EXPECT_TRUE(addresses.empty());
}

HWTEST_F(PrivateDnsResolverTest, BootstrapShouldFailWhenConfiguredServerUnreachable, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    EnsureCacheForNet(TEST_NET_ID_UNREACHABLE);
    // 192.0.2.0/24 is TEST-NET-1 (RFC 5737): guaranteed not to be a real DoT server, and the short
    // deadline bounds the UDP attempt so this test never waits on the default DNS timeout.
    ASSERT_EQ(cache.SetResolverConfig(TEST_NET_ID_UNREACHABLE, 0, 0, {"192.0.2.1"}, {}), 0);

    std::vector<std::string> addresses;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
    EXPECT_EQ(PrivateDnsResolver::Bootstrap("bootstrap.example", addresses, deadline, TEST_NET_ID_UNREACHABLE), -1);
    EXPECT_TRUE(addresses.empty());
}

HWTEST_F(PrivateDnsResolverTest, ResolveOverUdpShouldAcceptValidResponse, TestSize.Level1)
{
    uint16_t port = 0;
    int32_t fd = BindLoopbackUdp(port);
    ASSERT_GE(fd, 0);

    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> reply = BuildNoErrorResponse(query);
    std::thread server([fd, &reply]() { ServeOneUdpResponse(fd, reply); });

    std::vector<uint8_t> response;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    int32_t ret = PrivateDnsResolver::ResolveOverUdp("127.0.0.1", port, query.data(), query.size(),
                                                     response, deadline, 0);
    server.join();
    close(fd);
    EXPECT_EQ(ret, 0);
    EXPECT_EQ(response, reply);
}

HWTEST_F(PrivateDnsResolverTest, ResolveOverUdpShouldRejectShortResponse, TestSize.Level1)
{
    uint16_t port = 0;
    int32_t fd = BindLoopbackUdp(port);
    ASSERT_GE(fd, 0);

    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> shortReply(DNS_HEADER_LEN - 1, 0x00);
    std::thread server([fd, &shortReply]() { ServeOneUdpResponse(fd, shortReply); });

    std::vector<uint8_t> response;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    int32_t ret = PrivateDnsResolver::ResolveOverUdp("127.0.0.1", port, query.data(), query.size(),
                                                     response, deadline, 0);
    server.join();
    close(fd);
    EXPECT_EQ(ret, -1);
    EXPECT_TRUE(response.empty());
}

HWTEST_F(PrivateDnsResolverTest, ResolveOverUdpShouldRejectIdMismatch, TestSize.Level1)
{
    uint16_t port = 0;
    int32_t fd = BindLoopbackUdp(port);
    ASSERT_GE(fd, 0);

    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> reply = BuildNoErrorResponse(query);
    reply[0] = static_cast<uint8_t>(reply[0] ^ 0xFF);
    std::thread server([fd, &reply]() { ServeOneUdpResponse(fd, reply); });

    std::vector<uint8_t> response;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    int32_t ret = PrivateDnsResolver::ResolveOverUdp("127.0.0.1", port, query.data(), query.size(),
                                                     response, deadline, 0);
    server.join();
    close(fd);
    EXPECT_EQ(ret, -1);
    EXPECT_TRUE(response.empty());
}

HWTEST_F(PrivateDnsResolverTest, ResolveOverUdpShouldFailOnNoResponse, TestSize.Level1)
{
    uint16_t port = 0;
    int32_t fd = BindLoopbackUdp(port);
    ASSERT_GE(fd, 0);
    // Keep the port bound but never reply so the bounded receive timeout drives the failure.
    std::vector<uint8_t> query = BuildDnsQuery("example.com");
    std::vector<uint8_t> response;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(120);
    int32_t ret = PrivateDnsResolver::ResolveOverUdp("127.0.0.1", port, query.data(), query.size(),
                                                     response, deadline, 0);
    close(fd);
    EXPECT_EQ(ret, -1);
    EXPECT_TRUE(response.empty());
}

#endif
} // namespace nmd
} // namespace OHOS
