/*
 * Copyright (c) 2022-2023 Huawei Device Co., Ltd.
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
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>

#include <poll.h>
#include <fcntl.h>

#include "iservice_registry.h"
#include "dns_param_cache.h"
#include "net_manager_constants.h"

#include <memory>
#include <tuple>
#include <utility>

#include "net_conn_manager_test_util.h"
#include "netsys_native_service_proxy.h"
#include "system_ability_definition.h"
#include "securec.h"
#include "dns_config_client.h"
#include "netnative_log_wrapper.h"

#define private public
#include "dns_proxy_listen.h"
#include "netmanager_base_log.h"

namespace OHOS {
namespace NetsysNative {
using namespace testing::ext;
using namespace OHOS::nmd;
using namespace NetManagerStandard::NetConnManagerTestUtil;
constexpr uint8_t RESPONSE_FLAG = 0x80;
static constexpr const int32_t CLIENT_SOCKET = 99999;
static constexpr const int32_t TEST_SOCKET = 123;
static constexpr const uint32_t MAX_REQUESTDATA_LEN = 512;
static constexpr const size_t DNS_HEAD_LEN = 12;
class DnsProxyListenTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
    static inline std::shared_ptr<DnsProxyListen> instance_ = nullptr;
};

void DnsProxyListenTest::SetUpTestCase() {}

void DnsProxyListenTest::TearDownTestCase() {}

void DnsProxyListenTest::SetUp()
{
    instance_ = std::make_shared<DnsProxyListen>();
}

void DnsProxyListenTest::TearDown() {}

HWTEST_F(DnsProxyListenTest, StartListenTest, TestSize.Level1)
{
    NETNATIVE_LOGI("StartListenTest enter");
    DnsProxyListen listener;
    listener.OnListen();
    listener.OffListen();
    listener.clearResource();

    listener.SetParseNetId(0);
    EXPECT_EQ(listener.netId_, 0);
}

HWTEST_F(DnsProxyListenTest, OffListenTest, TestSize.Level1)
{
    DnsProxyListen listener;
    listener.proxySockFd_ = CLIENT_SOCKET;
    listener.exitFd_ = TEST_SOCKET;
    listener.OffListen();
    listener.clearResource();
    EXPECT_EQ(listener.proxySockFd_, -1);
    EXPECT_FALSE(listener.proxyListenSwitch_);
    EXPECT_EQ(listener.exitFd_, -1);
}

HWTEST_F(DnsProxyListenTest, DnsProxyListenTest01, TestSize.Level1)
{
    // A stack object lets the destructor run exactly once, when the scope ends. Reading members after
    // an explicit destructor call is undefined behaviour, so the sockets are checked while the object
    // is still alive and the destructor closes them on the way out.
    DnsProxyListen listener;
    listener.proxySockFd_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    listener.proxySockFd6_ = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    listener.epollFd_ = epoll_create1(0);
    EXPECT_GE(listener.proxySockFd_, 0);
    EXPECT_GE(listener.proxySockFd6_, 0);
    EXPECT_GE(listener.epollFd_, 0);
    if (listener.proxySockFd_ >= 0) {
        NETMANAGER_FDSAN_EXCHANGE(listener.proxySockFd_, NETMANAGER_FDSAN_TAG);
    }
    if (listener.proxySockFd6_ >= 0) {
        NETMANAGER_FDSAN_EXCHANGE(listener.proxySockFd6_, NETMANAGER_FDSAN_TAG);
    }
    if (listener.epollFd_ >= 0) {
        NETMANAGER_FDSAN_EXCHANGE(listener.epollFd_, NETMANAGER_FDSAN_TAG);
    }
}

HWTEST_F(DnsProxyListenTest, GetDnsProxyServersTest01, TestSize.Level1)
{
    std::vector<std::string> servers = {"servers"};
    size_t serverIdx = 1;

    bool ret = instance_->GetDnsProxyServers(servers, serverIdx, AF_UNSPEC);
    EXPECT_FALSE(ret);
    serverIdx = 0;
    ret = instance_->GetDnsProxyServers(servers, serverIdx, AF_UNSPEC);
    EXPECT_TRUE(ret);
}

HWTEST_F(DnsProxyListenTest, MakeAddrInfoTest01, TestSize.Level1)
{
    AlignedSockAddr addrParse{};
    bool ret = instance_->MakeAddrInfo("servers", addrParse);
    EXPECT_FALSE(ret);
    ret = instance_->MakeAddrInfo("172.0.0.1", addrParse);
    EXPECT_TRUE(ret);
    EXPECT_EQ(addrParse.sin.sin_family, AF_INET);
    ret = instance_->MakeAddrInfo("2400:c600:152a::1", addrParse);
    EXPECT_TRUE(ret);
    EXPECT_EQ(addrParse.sin6.sin6_family, AF_INET6);
    ret = instance_->MakeAddrInfo("INET6:172.0.0.1", addrParse);
    EXPECT_FALSE(ret);
}

HWTEST_F(DnsProxyListenTest, InitForListeningTest01, TestSize.Level1)
{
    epoll_event proxyEvent;
    epoll_event proxy6Event;

    instance_->InitListenForIpv4();
    bool ret = instance_->InitForListening(proxyEvent, proxy6Event);
    EXPECT_TRUE(ret);

    instance_->InitListenForIpv6();
    instance_->InitForListening(proxyEvent, proxy6Event);

    instance_->OffListen();
    instance_->clearResource();
    instance_->InitForListening(proxyEvent, proxy6Event);
}

HWTEST_F(DnsProxyListenTest, CheckDnsQuestionTest01, TestSize.Level1)
{
    char recBuff[] = "10101010101012";
    size_t recLen = 1;
    bool ret = instance_->CheckDnsQuestion(recBuff, recLen);
    EXPECT_FALSE(ret);

    recLen = strlen(recBuff);
    ret = instance_->CheckDnsQuestion(recBuff, recLen);
    EXPECT_TRUE(ret);
}

HWTEST_F(DnsProxyListenTest, CheckDnsResponseTest01, TestSize.Level1)
{
    char recBuff[] = "120212";
    size_t recLen = 1;
    bool ret = instance_->CheckDnsResponse(recBuff, recLen);
    EXPECT_FALSE(ret);

    recLen = strlen(recBuff);
    ret = instance_->CheckDnsResponse(recBuff, recLen);
    EXPECT_FALSE(ret);
}

HWTEST_F(DnsProxyListenTest, OffListenTest01, TestSize.Level1)
{
    instance_->proxySockFd6_ = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    instance_->OffListen();
    instance_->clearResource();
    EXPECT_EQ(instance_->proxySockFd6_, -1);
}

HWTEST_F(DnsProxyListenTest, clearResourceTest01, TestSize.Level1)
{
    instance_->InitListenForIpv4();
    instance_->InitListenForIpv6();
    instance_->clearResource();
    EXPECT_EQ(instance_->proxySockFd_, -1);
    EXPECT_EQ(instance_->proxySockFd6_, -1);
}

/**
 * @tc.name  : IsLoopbackClientClassifiesIpv4LoopbackAndNonLoopback
 * @tc.number: DnsProxyListenTest_PrivateDns_001
 * @tc.desc  : Only 127.0.0.1 is treated as a local private DNS client; any other IPv4 address is a
 *             network share client and must keep plain UDP forwarding.
 */
HWTEST_F(DnsProxyListenTest, IsLoopbackClientClassifiesIpv4LoopbackAndNonLoopback, TestSize.Level1)
{
    AlignedSockAddr loopback{};
    loopback.sa.sa_family = AF_INET;
    loopback.sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    EXPECT_TRUE(DnsProxyListen::IsLoopbackClient(loopback));

    AlignedSockAddr publicAddr{};
    publicAddr.sa.sa_family = AF_INET;
    ASSERT_EQ(inet_pton(AF_INET, "8.8.8.8", &publicAddr.sin.sin_addr), 1);
    EXPECT_FALSE(DnsProxyListen::IsLoopbackClient(publicAddr));
}

/**
 * @tc.name  : IsLoopbackClientClassifiesIpv6LoopbackAndNonLoopback
 * @tc.number: DnsProxyListenTest_PrivateDns_002
 * @tc.desc  : ::1 is a local private DNS client while :: is not.
 */
HWTEST_F(DnsProxyListenTest, IsLoopbackClientClassifiesIpv6LoopbackAndNonLoopback, TestSize.Level1)
{
    AlignedSockAddr loopback{};
    loopback.sa.sa_family = AF_INET6;
    loopback.sin6.sin6_addr = in6addr_loopback;
    EXPECT_TRUE(DnsProxyListen::IsLoopbackClient(loopback));

    AlignedSockAddr anyAddr{};
    anyAddr.sa.sa_family = AF_INET6;
    anyAddr.sin6.sin6_addr = in6addr_any;
    EXPECT_FALSE(DnsProxyListen::IsLoopbackClient(anyAddr));
}

/**
 * @tc.name  : IsLoopbackClientReturnsFalseForUnsupportedFamily
 * @tc.number: DnsProxyListenTest_PrivateDns_003
 * @tc.desc  : A client address with an unknown family is never treated as loopback.
 */
HWTEST_F(DnsProxyListenTest, IsLoopbackClientReturnsFalseForUnsupportedFamily, TestSize.Level1)
{
    AlignedSockAddr addr{};
    addr.sa.sa_family = AF_UNSPEC;
    EXPECT_FALSE(DnsProxyListen::IsLoopbackClient(addr));
}

/**
 * @tc.name  : SetBindLoopbackOnlyRoundTripsFlag
 * @tc.number: DnsProxyListenTest_PrivateDns_004
 * @tc.desc  : The loopback-only bind flag defaults to false and round-trips through its setter.
 */
HWTEST_F(DnsProxyListenTest, SetBindLoopbackOnlyRoundTripsFlag, TestSize.Level1)
{
    DnsProxyListen listener;
    EXPECT_FALSE(listener.IsBindLoopbackOnly());
    listener.SetBindLoopbackOnly(true);
    EXPECT_TRUE(listener.IsBindLoopbackOnly());
    listener.SetBindLoopbackOnly(false);
    EXPECT_FALSE(listener.IsBindLoopbackOnly());
}

/**
 * @tc.name  : GetServerAddrFamilyDistinguishesIpv4Ipv6AndUnknown
 * @tc.number: DnsProxyListenTest_PrivateDns_005
 * @tc.desc  : Address family is derived from the literal shape: ':' means IPv6, '.' means IPv4,
 *             anything else is unknown.
 */
HWTEST_F(DnsProxyListenTest, GetServerAddrFamilyDistinguishesIpv4Ipv6AndUnknown, TestSize.Level1)
{
    EXPECT_EQ(DnsProxyListen::GetServerAddrFamily("8.8.8.8"), AF_INET);
    EXPECT_EQ(DnsProxyListen::GetServerAddrFamily("2400:c600:152a::1"), AF_INET6);
    EXPECT_EQ(DnsProxyListen::GetServerAddrFamily("dot.pub"), AF_UNSPEC);
}

/**
 * @tc.name  : KeepServersOfFamilyFiltersMismatchedFamily
 * @tc.number: DnsProxyListenTest_PrivateDns_006
 * @tc.desc  : KeepServersOfFamily drops servers of the other family and is a no-op for an unknown
 *             family.
 */
HWTEST_F(DnsProxyListenTest, KeepServersOfFamilyFiltersMismatchedFamily, TestSize.Level1)
{
    std::vector<std::string> servers = {"8.8.8.8", "2400:c600:152a::1", "dot.pub"};
    DnsProxyListen::KeepServersOfFamily(servers, AF_INET);
    ASSERT_EQ(servers.size(), 1u);
    EXPECT_EQ(servers[0], "8.8.8.8");

    servers = {"8.8.8.8", "2400:c600:152a::1", "dot.pub"};
    DnsProxyListen::KeepServersOfFamily(servers, AF_INET6);
    ASSERT_EQ(servers.size(), 1u);
    EXPECT_EQ(servers[0], "2400:c600:152a::1");

    servers = {"8.8.8.8"};
    DnsProxyListen::KeepServersOfFamily(servers, AF_UNSPEC);
    ASSERT_EQ(servers.size(), 1u);
    EXPECT_EQ(servers[0], "8.8.8.8");
}

/**
 * @tc.name  : GetUpstreamFamilyPrefersClientFamilyThenFallsBack
 * @tc.number: DnsProxyListenTest_PrivateDns_007
 * @tc.desc  : The outbound family matches the client family when possible, otherwise falls back to
 *             the family the configured servers carry, and to the client family for an empty list.
 */
HWTEST_F(DnsProxyListenTest, GetUpstreamFamilyPrefersClientFamilyThenFallsBack, TestSize.Level1)
{
    EXPECT_EQ(DnsProxyListen::GetUpstreamFamily({"8.8.8.8"}, AF_INET), AF_INET);
    EXPECT_EQ(DnsProxyListen::GetUpstreamFamily({"2400:c600:152a::1"}, AF_INET), AF_INET6);
    EXPECT_EQ(DnsProxyListen::GetUpstreamFamily({}, AF_INET6), AF_INET6);
    EXPECT_EQ(DnsProxyListen::GetUpstreamFamily({"2400:c600:152a::1"}, AF_INET6), AF_INET6);
    EXPECT_EQ(DnsProxyListen::GetUpstreamFamily({"dot.pub"}, AF_INET), AF_INET);
}

/**
 * @tc.name  : CheckDnsQuestionAndResponseClassifyFlags
 * @tc.number: DnsProxyListenTest_PrivateDns_008
 * @tc.desc  : The QR flag bit distinguishes a client question from a server answer.
 */
HWTEST_F(DnsProxyListenTest, CheckDnsQuestionAndResponseClassifyFlags, TestSize.Level1)
{
    char question[DNS_HEAD_LEN] = {0};
    EXPECT_TRUE(DnsProxyListen::CheckDnsQuestion(question, sizeof(question)));
    EXPECT_FALSE(DnsProxyListen::CheckDnsResponse(question, sizeof(question)));

    char answer[DNS_HEAD_LEN] = {0};
    answer[2] = static_cast<char>(RESPONSE_FLAG);
    EXPECT_FALSE(DnsProxyListen::CheckDnsQuestion(answer, sizeof(answer)));
    EXPECT_TRUE(DnsProxyListen::CheckDnsResponse(answer, sizeof(answer)));
}

/**
 * @tc.name  : MakeAddrInfoRejectsMalformedAddresses
 * @tc.number: DnsProxyListenTest_PrivateDns_009
 * @tc.desc  : A literal that looks like an address but does not parse must be rejected instead of
 *             producing a bogus sockaddr.
 */
HWTEST_F(DnsProxyListenTest, MakeAddrInfoRejectsMalformedAddresses, TestSize.Level1)
{
    AlignedSockAddr addrParse{};
    EXPECT_FALSE(DnsProxyListen::MakeAddrInfo("2400:zz::1", addrParse));
    EXPECT_FALSE(DnsProxyListen::MakeAddrInfo("999.999.999.999", addrParse));
    EXPECT_FALSE(DnsProxyListen::MakeAddrInfo("localhost", addrParse));
}

/**
 * @tc.name  : GetDnsProxyServersFiltersByFamilyFromCache
 * @tc.number: DnsProxyListenTest_PrivateDns_010
 * @tc.desc  : With only an IPv4 server configured, an IPv6-family lookup finds no server while the
 *             IPv4 lookup returns the configured server.
 */
HWTEST_F(DnsProxyListenTest, GetDnsProxyServersFiltersByFamilyFromCache, TestSize.Level1)
{
    constexpr uint16_t testNetId = 60310;
    auto &cache = DnsParamCache::GetInstance();
    DnsProxyListen listener;
    int32_t createRet = cache.CreateCacheForNet(testNetId);
    ASSERT_TRUE((createRet == 0) || (createRet == -EEXIST));
    ASSERT_EQ(cache.SetResolverConfig(testNetId, 1000, 3, {"8.8.8.8"}, {}), 0);
    listener.SetParseNetId(testNetId);

    std::vector<std::string> servers;
    EXPECT_FALSE(DnsProxyListen::GetDnsProxyServers(servers, 0, AF_INET6));
    servers.clear();
    EXPECT_TRUE(DnsProxyListen::GetDnsProxyServers(servers, 0, AF_INET));
    ASSERT_EQ(servers.size(), 1u);
    EXPECT_EQ(servers[0], "8.8.8.8");

    listener.SetParseNetId(0);
    (void)cache.DestroyNetworkCache(testNetId);
}

/**
 * @tc.name  : WaitListenStoppedNegativeTimeoutClampsToZero
 * @tc.number: DnsProxyListenTest_PrivateDns_011
 * @tc.desc  : A negative timeout is clamped to zero and returns immediately when no listen thread is
 *             running.
 */
HWTEST_F(DnsProxyListenTest, WaitListenStoppedNegativeTimeoutClampsToZero, TestSize.Level1)
{
    DnsProxyListen listener;
    EXPECT_TRUE(listener.WaitListenStopped(-1));
}
} // namespace NetsysNative
} // namespace OHOS

namespace OHOS {
namespace NetsysNative {
using namespace testing::ext;
using namespace OHOS::nmd;
#ifdef FEATURE_PRIVATE_DNS_ENABLE
namespace {
void AddPrivateDnsClientEntry(DnsProxyListen &listener, int32_t socketFd, int32_t clientFamily, bool loopback,
                              int32_t questionLen)
{
    auto clientSock = std::make_unique<AlignedSockAddr>();
    clientSock->sa.sa_family = clientFamily;
    if (clientFamily == AF_INET6) {
        clientSock->sin6.sin6_addr = loopback ? in6addr_loopback : in6addr_any;
    } else {
        clientSock->sin.sin_addr.s_addr = loopback ? htonl(INADDR_LOOPBACK) : htonl(INADDR_ANY);
    }
    auto recvBuff = std::make_unique<RecvBuff>();
    recvBuff->questionLen = questionLen;
    int32_t upstreamFamily = AF_INET;
    // Build the entry through the std::map base (its emplace is header-defined) and wire the LRU
    // iterator manually so the internal DnsSocketHolder::erase stays consistent.
    auto &holderBase = static_cast<DnsProxyListen::DnsSocketHolderBase &>(listener.serverIdxOfSocket);
    auto ret = holderBase.emplace(std::piecewise_construct, std::forward_as_tuple(socketFd),
                                  std::forward_as_tuple(socketFd, std::move(clientSock),
                                                        std::move(recvBuff), upstreamFamily));
    auto &lru = listener.serverIdxOfSocket.lruCache;
    lru.push_back(ret.first);
    auto lruIt = lru.end();
    --lruIt;
    ret.first->second.SetLruIterator(lruIt);
}

void ResetPrivateDnsConfig()
{
    (void)DnsParamCache::GetInstance().SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
}
} // namespace

/**
 * @tc.name  : SendRequest2ServerDispatchesLoopbackPrivateDnsOnEmptyQuestion
 * @tc.number: DnsProxyListenTest_PrivateDns_012
 * @tc.desc  : A loopback client with private DNS enabled is routed to SendRequest2PrivateDnsServer; an
 *             empty question is dropped and the request entry is erased.
 */
HWTEST_F(DnsProxyListenTest, SendRequest2ServerDispatchesLoopbackPrivateDnsOnEmptyQuestion, TestSize.Level1)
{
    DnsProxyListen listener;
    uint16_t oldNetId = DnsProxyListen::netId_;
    listener.SetParseNetId(0);
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, ""), 0);

    int32_t socketFd = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(socketFd, 0);
    AddPrivateDnsClientEntry(listener, socketFd, AF_INET, true, 0);
    ASSERT_EQ(listener.serverIdxOfSocket.size(), 1u);

    listener.SendRequest2Server(socketFd);

    EXPECT_TRUE(listener.serverIdxOfSocket.empty());
    ResetPrivateDnsConfig();
    listener.SetParseNetId(oldNetId);
}

/**
 * @tc.name  : SendRequest2PrivateDnsClampsOversizedQuestionAndFailsDup
 * @tc.number: DnsProxyListenTest_PrivateDns_013
 * @tc.desc  : An oversized questionLen is clamped to the receive buffer size, an invalid epoll fd hits
 *             the epoll_ctl error log branch, and an invalid proxy fd makes dup fail so the async task
 *             is never submitted.
 */
HWTEST_F(DnsProxyListenTest, SendRequest2PrivateDnsClampsOversizedQuestionAndFailsDup, TestSize.Level1)
{
    DnsProxyListen listener;
    listener.epollFd_ = -1;
    listener.proxySockFd_ = -1;
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, ""), 0);

    int32_t socketFd = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(socketFd, 0);
    int32_t oversizedLen = static_cast<int32_t>(sizeof(RecvBuff::questionsBuff)) + 1000;
    AddPrivateDnsClientEntry(listener, socketFd, AF_INET, true, oversizedLen);
    ASSERT_EQ(listener.serverIdxOfSocket.size(), 1u);

    listener.SendRequest2Server(socketFd);

    EXPECT_TRUE(listener.serverIdxOfSocket.empty());
    ResetPrivateDnsConfig();
}

/**
 * @tc.name  : SendRequest2PrivateDnsIpv6ClientSelectsIpv6FdAndFailsDup
 * @tc.number: DnsProxyListenTest_PrivateDns_014
 * @tc.desc  : An IPv6 loopback client selects proxySockFd6_ (the false branch of the AF_INET ternary);
 *             a valid epoll fd makes the delete return ENOENT so the error path is skipped, and dup
 *             on the invalid IPv6 fd fails before the async task is submitted.
 */
HWTEST_F(DnsProxyListenTest, SendRequest2PrivateDnsIpv6ClientSelectsIpv6FdAndFailsDup, TestSize.Level1)
{
    DnsProxyListen listener;
    listener.epollFd_ = epoll_create1(0);
    ASSERT_GE(listener.epollFd_, 0);
    listener.proxySockFd6_ = -1;
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, ""), 0);

    int32_t socketFd = socket(AF_INET6, SOCK_DGRAM, 0);
    ASSERT_GE(socketFd, 0);
    AddPrivateDnsClientEntry(listener, socketFd, AF_INET6, true, 64);
    ASSERT_EQ(listener.serverIdxOfSocket.size(), 1u);

    listener.SendRequest2Server(socketFd);

    EXPECT_TRUE(listener.serverIdxOfSocket.empty());
    ResetPrivateDnsConfig();
}

/**
 * @tc.name  : SendRequest2ServerNonLoopbackClientKeepsPlainForwarding
 * @tc.number: DnsProxyListenTest_PrivateDns_015
 * @tc.desc  : With private DNS enabled, a non-loopback (network share) client must not enter the
 *             private DNS path; without a resolvable upstream the entry is erased in the plain path.
 */
HWTEST_F(DnsProxyListenTest, SendRequest2ServerNonLoopbackClientKeepsPlainForwarding, TestSize.Level1)
{
    constexpr uint16_t noConfigNetId = 63999;
    DnsProxyListen listener;
    uint16_t oldNetId = DnsProxyListen::netId_;
    listener.SetParseNetId(noConfigNetId);
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, ""), 0);

    int32_t socketFd = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(socketFd, 0);
    AddPrivateDnsClientEntry(listener, socketFd, AF_INET, false, 64);
    ASSERT_EQ(listener.serverIdxOfSocket.size(), 1u);

    listener.SendRequest2Server(socketFd);

    EXPECT_TRUE(listener.serverIdxOfSocket.empty());
    ResetPrivateDnsConfig();
    listener.SetParseNetId(oldNetId);
}

/**
 * @tc.name  : SendRequest2ServerPrivateDnsOffKeepsPlainForwarding
 * @tc.number: DnsProxyListenTest_PrivateDns_017
 * @tc.desc  : When private DNS is OFF the first operand of the dispatch condition is false, so even a
 *             loopback client stays on the plain forwarding path; without an upstream the entry is
 *             erased.
 */
HWTEST_F(DnsProxyListenTest, SendRequest2ServerPrivateDnsOffKeepsPlainForwarding, TestSize.Level1)
{
    constexpr uint16_t offNetId = 63998;
    DnsProxyListen listener;
    uint16_t oldNetId = DnsProxyListen::netId_;
    listener.SetParseNetId(offNetId);
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, ""), 0);

    int32_t socketFd = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(socketFd, 0);
    AddPrivateDnsClientEntry(listener, socketFd, AF_INET, true, 64);
    ASSERT_EQ(listener.serverIdxOfSocket.size(), 1u);

    listener.SendRequest2Server(socketFd);

    EXPECT_TRUE(listener.serverIdxOfSocket.empty());
    ResetPrivateDnsConfig();
    listener.SetParseNetId(oldNetId);
}
#endif // FEATURE_PRIVATE_DNS_ENABLE

/**
 * @tc.name  : StartListenInitFailureMarksThreadStopped
 * @tc.number: DnsProxyListenTest_PrivateDns_016
 * @tc.desc  : When initialization fails (listen fds are not sockets), the result callback reports
 *             false and the listen thread is marked stopped so WaitListenStopped(0) returns at once.
 */
HWTEST_F(DnsProxyListenTest, StartListenInitFailureMarksThreadStopped, TestSize.Level1)
{
    DnsProxyListen listener;
    int32_t fd4 = open("/dev/null", O_RDONLY);
    int32_t fd6 = open("/dev/null", O_RDONLY);
    ASSERT_GE(fd4, 0);
    ASSERT_GE(fd6, 0);
    listener.proxySockFd_ = fd4;
    listener.proxySockFd6_ = fd6;

    bool callbackCalled = false;
    bool initResult = true;
    listener.StartListen([&callbackCalled, &initResult](bool result) {
        callbackCalled = true;
        initResult = result;
    });

    EXPECT_TRUE(callbackCalled);
    EXPECT_FALSE(initResult);
    EXPECT_FALSE(listener.listenThreadRunning_.load());
    EXPECT_TRUE(listener.WaitListenStopped(0));
}

} // namespace NetsysNative
} // namespace OHOS
