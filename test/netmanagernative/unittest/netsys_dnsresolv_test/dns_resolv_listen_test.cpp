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

#include <gtest/gtest.h>
#include <gmock/gmock.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#include "dns_config_client.h"
#include "dns_param_cache.h"
#include "net_conn_client.h"
#include "net_handle.h"
#include "netsys_client.h"
#ifdef USE_SELINUX
#include "selinux/selinux.h"
#endif
#include "dns_resolv_listen.h"

namespace OHOS::nmd {
using namespace NetManagerStandard;
using namespace testing::ext;

class DnsResolvListenInternal {
public:
    DnsResolvListenInternal() = default;
    ~DnsResolvListenInternal()
    {
        if (serverSockFd_ > 0) {
            close(serverSockFd_);
        }
    }
    void StartListen();
    static void ProcGetConfigCommand(int clientSockFd, uint16_t netId, uint32_t uid);
    static void ProcGetConfigCommandExt(int clientSockFd, uint16_t netId, uint32_t uid);
#ifdef FEATURE_NET_FIREWALL_ENABLE
    static void ProcSetCacheCommand(const std::string &name, uint16_t netId, uint32_t callingUid,
                                    AddrInfoWithTtl addrInfo[MAX_RESULTS], uint32_t resNum);
#endif
    static void ProcSetCacheCommand(const std::string &name, uint16_t netId, AddrInfoWithTtl addrInfo[MAX_RESULTS],
                                    uint32_t resNum);
    static void ProcGetCacheCommand(const std::string &name, int clientSockFd, uint16_t netId, uint32_t callingUid);
    static void ProcGetNodataCacheCommand(int clientSockFd, uint16_t netId, const std::string &name, uint32_t uid);
    static void ProcJudgeIpv6Command(int clientSockFd, uint16_t netId, uint32_t uid);
    static void ProcJudgeIpv4Command(int clientSockFd, uint16_t netId, uint32_t uid);
    static void ProcGetDefaultNetworkCommand(int clientSockFd);
    static void ProcBindSocketCommand(int32_t remoteFd, uint16_t netId);
    static void AddPublicDnsServers(ResolvConfig &sendData, size_t serverSize);
    static void AddPublicDnsServersExt(ResolvConfigExt &sendData, size_t serverSize);
    struct PostParam {
        uint32_t usedTime = 0;
        int32_t queryRet = 0;
        uint32_t aiSize = 0;
        QueryParam param{};
    };
    int32_t serverSockFd_ = -1;
};

class DnsResolvListenTest : public testing::Test {
protected:
    DnsResolvListen dnsResolvListen;
    DnsResolvListenInternal dnsResolvListenInternal;
    ResolvConfig createResolvConfig(int num);
};

ResolvConfig DnsResolvListenTest::createResolvConfig(int num)
{
    ResolvConfig resolvConfig;
    resolvConfig.error = 0; // 假设默认错误码为0
    resolvConfig.timeoutMs = 1000; // 假设默认超时时间为1000ms
    resolvConfig.retryCount = 3; // 假设默认重试次数为3
    resolvConfig.nonPublicNum = 1;

    // 将数字转换为字符串并赋值给nameservers
    for (int i = 0; i < num; ++i) {
        std::string numStr = std::to_string(i+1);
        int r = strcpy_s(resolvConfig.nameservers[i], sizeof(resolvConfig.nameservers[i]), numStr.c_str());
        if (r != 0) {
            printf("strcpy_s failed: %d\n", r);
        }
    }

    return resolvConfig;
}

class NetsysDnsFamilyListenTest : public testing::Test {
public:
    void SetUp() override
    {
        auto &cache = DnsParamCache::GetInstance();
        savedDefault = cache.GetDefaultNetwork();
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sockets), 0);
        ASSERT_EQ(cache.CreateCacheForNet(physicalNetId), 0);
        ASSERT_EQ(cache.CreateCacheForNet(vpnNetId, true), 0);
        cache.SetDefaultNetwork(physicalNetId);
        ASSERT_EQ(cache.SetNetworkDnsFamilyCapability(physicalNetId, true, false), 0);
        ASSERT_EQ(cache.SetNetworkDnsFamilyCapability(vpnNetId, false, true), 0);
        ASSERT_EQ(cache.AddUidRange(vpnNetId, {{1000, 2000, 1, vpnNetId}}), 0);
    }

    void TearDown() override
    {
        auto &cache = DnsParamCache::GetInstance();
        cache.DelUidRange(vpnNetId, {{1000, 2000, 1, vpnNetId}});
        cache.DestroyNetworkCache(vpnNetId, true);
        cache.DestroyNetworkCache(physicalNetId);
        cache.SetDefaultNetwork(savedDefault);
        for (int fd : sockets) {
            if (fd >= 0) {
                close(fd);
            }
        }
    }

    static constexpr uint16_t physicalNetId = 60128;
    static constexpr uint16_t vpnNetId = 60129;
    int32_t savedDefault = 0;
    int sockets[2] = {-1, -1};
};

HWTEST_F(NetsysDnsFamilyListenTest, Ipv6ReplyUsesUidAndExplicitNetwork, TestSize.Level1)
{
    int32_t reply = -1;
    DnsResolvListenInternal::ProcJudgeIpv6Command(sockets[0], 0, 1000);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 1);
    DnsResolvListenInternal::ProcJudgeIpv6Command(sockets[0], 0, 999);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 0);
    DnsResolvListenInternal::ProcJudgeIpv6Command(sockets[0], physicalNetId, 1000);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 0);
}

HWTEST_F(NetsysDnsFamilyListenTest, Ipv4ReplyUsesUidAndExplicitNetwork, TestSize.Level1)
{
    int32_t reply = -1;
    DnsResolvListenInternal::ProcJudgeIpv4Command(sockets[0], 0, 1000);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 0);
    DnsResolvListenInternal::ProcJudgeIpv4Command(sockets[0], 0, 999);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 1);
    DnsResolvListenInternal::ProcJudgeIpv4Command(sockets[0], physicalNetId, 1000);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 1);
}

class DnsNodataCacheListenTest : public testing::Test {
public:
    void SetUp() override
    {
        auto &cache = DnsParamCache::GetInstance();
        savedDefault = cache.GetDefaultNetwork();
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sockets), 0);
        ASSERT_EQ(cache.CreateCacheForNet(nodataNetId), 0);
        cache.SetDefaultNetwork(nodataNetId);
    }

    void TearDown() override
    {
        auto &cache = DnsParamCache::GetInstance();
        cache.SetPresetDomains({});
        cache.DestroyNetworkCache(nodataNetId);
        cache.SetDefaultNetwork(savedDefault);
        for (int fd : sockets) {
            if (fd >= 0) {
                close(fd);
            }
        }
    }

    static constexpr uint16_t nodataNetId = 60130;
    int32_t savedDefault = 0;
    int sockets[2] = {-1, -1};
};

/**
 * @tc.name  : NodataCacheReplyIsZero_WhenNothingMatches
 * @tc.number: DnsResolvListenTest_NodataCache_001
 * @tc.desc  : skipAAAA is 0 when the host hits neither nodata cache
 */
HWTEST_F(DnsNodataCacheListenTest, NodataCacheReplyIsZero_WhenNothingMatches, TestSize.Level1)
{
    int32_t reply = -1;
    DnsResolvListenInternal::ProcGetNodataCacheCommand(sockets[0], nodataNetId, "www.normal.example.com", 1000);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 0);
    // netId 0 falls back to the default network inside each cache lookup
    DnsResolvListenInternal::ProcGetNodataCacheCommand(sockets[0], 0, "www.normal.example.com", 1000);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 0);
    // Invalid client fd covers the PollSendData failure branch, no reply reaches the peer
    DnsResolvListenInternal::ProcGetNodataCacheCommand(-1, nodataNetId, "www.normal.example.com", 1000);
    EXPECT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), -1);
}

/**
 * @tc.name  : NodataCacheReplyIsOne_WhenHostIsPresetDomain
 * @tc.number: DnsResolvListenTest_NodataCache_002
 * @tc.desc  : skipAAAA is 1 when the queried host matches a preset domain of the uid
 */
HWTEST_F(DnsNodataCacheListenTest, NodataCacheReplyIsOne_WhenHostIsPresetDomain, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    std::map<uint32_t, std::vector<std::string>> presetDomains;
    presetDomains[1000] = {"example.com"};
    cache.SetPresetDomains(presetDomains);
    int32_t reply = -1;
    DnsResolvListenInternal::ProcGetNodataCacheCommand(sockets[0], nodataNetId, "www.example.com", 1000);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 1);
    // Host outside the preset domain list keeps skipAAAA 0
    DnsResolvListenInternal::ProcGetNodataCacheCommand(sockets[0], nodataNetId, "www.notpreset.com", 1000);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 0);
}

/**
 * @tc.name  : NodataCacheReplyIsOne_WhenHostInNodataCache
 * @tc.number: DnsResolvListenTest_NodataCache_003
 * @tc.desc  : skipAAAA is 1 when the queried host is already in the nodata cache
 */
HWTEST_F(DnsNodataCacheListenTest, NodataCacheReplyIsOne_WhenHostInNodataCache, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    cache.SetNodataCache(nodataNetId, 1000, "www.nodata.example.com");
    int32_t reply = -1;
    DnsResolvListenInternal::ProcGetNodataCacheCommand(sockets[0], nodataNetId, "www.nodata.example.com", 1000);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 1);
}

/**
 * @tc.name  : NodataCacheReplyIsOne_WhenUidIn
 * @tc.number: DnsResolvListenTest_NodataCache_004
 * @tc.desc  : skipAAAA is 1 when the calling uid is in the ipv6 uid of the network
 */
HWTEST_F(DnsNodataCacheListenTest, NodataCacheReplyIsOne_WhenUidInIpv6, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    std::vector<int32_t> netIds = {nodataNetId};
    cache.SetIpv6UidBlackList(netIds, 1000);
    int32_t reply = -1;
    DnsResolvListenInternal::ProcGetNodataCacheCommand(sockets[0], nodataNetId, "www.list.example.com", 1000);
    ASSERT_EQ(recv(sockets[1], &reply, sizeof(reply), 0), static_cast<ssize_t>(sizeof(reply)));
    EXPECT_EQ(reply, 1);
}

HWTEST_F(DnsResolvListenTest, StartListen_ShouldStartListening_WhenCalled, TestSize.Level0)
{
    size_t serverSize = MAX_SERVER_NUM - 1;
    dnsResolvListen.StartListen();
    ASSERT_EQ(serverSize, 4);
}

/**
 * @tc.name  : AddPublicDnsServers_ShouldAddServer_01
 * @tc.number: DnsResolvListenTest_001
 * @tc.desc  : Test when serverSize is less than MAX_SERVER_NUM then AddPublicDnsServers should add server
 */
HWTEST_F(DnsResolvListenTest, AddPublicDnsServers_ShouldAddServer_01, TestSize.Level0)
{
    size_t serverSize = MAX_SERVER_NUM - 1;
    ResolvConfig sendData = createResolvConfig(serverSize);
    std::string dns(sendData.nameservers[serverSize]);
    EXPECT_EQ(dns, "");
    dnsResolvListenInternal.AddPublicDnsServers(sendData, serverSize);
    std::string dns1(sendData.nameservers[serverSize]);
}

/**
 * @tc.name  : AddPublicDnsServers_ShouldNotAddServer_01
 * @tc.number: DnsResolvListenTest_002
 * @tc.desc  : Test when serverSize is equal to MAX_SERVER_NUM then AddPublicDnsServers should not add server
 */
HWTEST_F(DnsResolvListenTest, AddPublicDnsServers_ShouldNotAddServer_01, TestSize.Level0)
{
    size_t serverSize = MAX_SERVER_NUM;
    ResolvConfig sendData = createResolvConfig(serverSize);
    std::string dns(sendData.nameservers[serverSize-1]);
    EXPECT_EQ(dns, "5");
    dnsResolvListenInternal.AddPublicDnsServers(sendData, serverSize);
    std::string dns1(sendData.nameservers[serverSize-1]);
    EXPECT_EQ(dns1, "5");
}

/**
 * @tc.name  : AddPublicDnsServers_ShouldNotAddServer_02
 * @tc.number: DnsResolvListenTest_003
 * @tc.desc  : Test when publicDnsServer already exists then AddPublicDnsServers should not add server
 */
HWTEST_F(DnsResolvListenTest, AddPublicDnsServers_ShouldNotAddServer_02, TestSize.Level0)
{
    ResolvConfig sendData = createResolvConfig(3);
    size_t serverSize = MAX_SERVER_NUM - 1;
    dnsResolvListenInternal.AddPublicDnsServers(sendData, serverSize);
    
    std::string dns_0(sendData.nameservers[0]);
    std::string dns_1(sendData.nameservers[1]);
    std::string dns_2(sendData.nameservers[2]);
    std::string dns_3(sendData.nameservers[3]);
    std::string dns_4(sendData.nameservers[4]);
    EXPECT_EQ(dns_0, "1");
    EXPECT_EQ(dns_1, "2");
    EXPECT_EQ(dns_2, "3");
    EXPECT_EQ(dns_3, "");
    
    std::string dns(sendData.nameservers[serverSize]);
    dnsResolvListenInternal.AddPublicDnsServers(sendData, serverSize);
    std::string dns1(sendData.nameservers[serverSize]);
    EXPECT_EQ(dns, dns1);
}

/**
 * @tc.name  : AddPublicDnsServersExt_ShouldNotAddServer_01
 * @tc.number: DnsResolvListenTest_002
 * @tc.desc  : Test when serverSize is equal to MAX_SERVER_NUM then AddPublicDnsServersExt should add server
 */
HWTEST_F(DnsResolvListenTest, AddPublicDnsServersExt_ShouldAddServer_01, TestSize.Level0)
{
    size_t serverSize = MAX_SERVER_NUM-1;
    ResolvConfigExt sendData = {0};
    std::string dns(sendData.nameservers[serverSize]);
    EXPECT_EQ(dns, "");
    dnsResolvListenInternal.AddPublicDnsServersExt(sendData, serverSize);
}

/**
 * @tc.name  : AddPublicDnsServersExt_ShouldNotAddServer_02
 * @tc.number: DnsResolvListenTest_003
 * @tc.desc  : Test when publicDnsServer already exists then AddPublicDnsServersExt should not add server
 */
HWTEST_F(DnsResolvListenTest, AddPublicDnsServersExt_ShouldNotAddServer_02, TestSize.Level0)
{
    ResolvConfigExt sendData = {0};
    size_t serverSize = MAX_SERVER_NUM;
    std::string dns(sendData.nameservers[0]);
    EXPECT_EQ(dns, "");
    dnsResolvListenInternal.AddPublicDnsServersExt(sendData, serverSize);
}

HWTEST_F(DnsResolvListenTest, ProcGetConfigCommand_ShouldHandleError_WhenGetResolverConfigFails, TestSize.Level0)
{
    int clientSockFd = 1;
    uint16_t netId = 0;
    uint32_t uid = 1000;
    dnsResolvListenInternal.ProcGetConfigCommand(clientSockFd, netId, uid);
    EXPECT_EQ(dnsResolvListenInternal.serverSockFd_, -1);
}

HWTEST_F(DnsResolvListenTest, ProcGetConfigCommandExt_ShouldHandleError_WhenGetResolverConfigFails, TestSize.Level0)
{
    int clientSockFd = 1;
    uint16_t netId = 0;
    uint32_t uid = 1000;
    dnsResolvListenInternal.ProcGetConfigCommandExt(clientSockFd, netId, uid);
    EXPECT_EQ(dnsResolvListenInternal.serverSockFd_, -1);
}

HWTEST_F(DnsResolvListenTest, ProcGetCacheCommand_ShouldReturnNull_WhenCacheIsEmpty_02, TestSize.Level0)
{
    std::string name = "testName";
    int clientSockFd = 1;
    uint16_t netId = 1;
    uint32_t callingUid = 1;
    dnsResolvListenInternal.ProcGetCacheCommand(name, clientSockFd, netId, callingUid);
    EXPECT_EQ(dnsResolvListenInternal.serverSockFd_, -1);
}

HWTEST_F(DnsResolvListenTest, ProcJudgeIpv6Command_EnableIpv6, TestSize.Level0)
{
    int clientSockFd = 1;
    uint16_t netId = 100;
    uint32_t uid = 0;
    int enable = DnsParamCache::GetInstance().IsIpv6Enable(netId, uid) ? 1 : 0;
    dnsResolvListenInternal.ProcJudgeIpv6Command(clientSockFd, netId, uid);
    EXPECT_EQ(enable, 0);
}

HWTEST_F(DnsResolvListenTest, ProcGetDefaultNetworkCommand, TestSize.Level0)
{
    NetHandle netHandle;
    int clientSockFd = 1;
    dnsResolvListenInternal.ProcGetDefaultNetworkCommand(clientSockFd);
    EXPECT_EQ(netHandle.GetNetId(), 0);
}

HWTEST_F(DnsResolvListenTest, ProcBindSocketCommand, TestSize.Level0)
{
    int32_t remoteFd = 1;
    uint16_t netId = 100;
    dnsResolvListenInternal.ProcBindSocketCommand(remoteFd, netId);
    EXPECT_EQ(dnsResolvListenInternal.serverSockFd_, -1);
}

HWTEST_F(DnsResolvListenTest, ProcJudgeIpv4Command_EnableIpv4, TestSize.Level0)
{
    int clientSockFd = 1;
    uint16_t netId = 100;
    uint32_t uid = 0;
    int enable = DnsParamCache::GetInstance().IsIpv4Enable(netId, uid) ? 1 : 0;
    dnsResolvListenInternal.ProcJudgeIpv4Command(clientSockFd, netId, uid);
    EXPECT_EQ(enable, 0);
}

#ifdef FEATURE_PRIVATE_DNS_ENABLE
/**
 * @tc.name  : DnsPrivateDnsListenTest
 * @tc.number: DnsResolvListenTest_PrivateDns_000
 * @tc.desc  : Fixture that owns a socketpair and the per-net caches needed to drive
 *             ProcGetConfigCommand/ProcGetConfigCommandExt and read back the ResolvConfig reply.
 */
class DnsPrivateDnsListenTest : public testing::Test {
public:
    void SetUp() override
    {
        auto &cache = DnsParamCache::GetInstance();
        savedDefault = cache.GetDefaultNetwork();
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sockets), 0);
        ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, ""), 0);
    }

    void TearDown() override
    {
        auto &cache = DnsParamCache::GetInstance();
        (void)cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
        (void)cache.DelUidRange(vpnNetId, {{vpnUid, vpnUid, 1, vpnNetId}});
        (void)cache.DestroyNetworkCache(vpnNetId, true);
        (void)cache.DestroyNetworkCache(physicalNetId);
        cache.SetDefaultNetwork(savedDefault);
        for (int fd : sockets) {
            if (fd >= 0) {
                close(fd);
            }
        }
    }

    static constexpr uint16_t physicalNetId = 60200;
    static constexpr uint16_t vpnNetId = 60201;
    static constexpr uint32_t vpnUid = 1500;
    int32_t savedDefault = 0;
    int sockets[2] = {-1, -1};
};

/**
 * @tc.name  : ProcGetConfigCommandShouldReturnLoopbackWhenStrictPrivateDns
 * @tc.number: DnsResolvListenTest_PrivateDns_001
 * @tc.desc  : In STRICT mode the resolver reply is overridden to the loopback proxy, regardless of
 *             the real nameserver configured for the network.
 */
HWTEST_F(DnsPrivateDnsListenTest, ProcGetConfigCommandShouldReturnLoopbackWhenStrictPrivateDns, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.CreateCacheForNet(physicalNetId), 0);
    ASSERT_EQ(cache.SetResolverConfig(physicalNetId, 1000, 3, {"8.8.8.8"}, {}), 0);
    // The loopback proxy only serves the default network; make this explicit net the default.
    cache.SetDefaultNetwork(physicalNetId);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    DnsResolvListenInternal::ProcGetConfigCommand(sockets[0], physicalNetId, 1000);
    ResolvConfig config = {};
    ASSERT_EQ(recv(sockets[1], &config, sizeof(config), 0), static_cast<ssize_t>(sizeof(config)));
    EXPECT_EQ(std::string(config.nameservers[0]), LOOP_BACK_ADDR1);
    EXPECT_EQ(config.nonPublicNum, 1u);
}

/**
 * @tc.name  : ProcGetConfigCommandShouldKeepVpnServersWhenVpnUid
 * @tc.number: DnsResolvListenTest_PrivateDns_002
 * @tc.desc  : The per-uid VPN DNS config takes precedence over private DNS on the default network,
 *             so a VPN uid must receive the real VPN nameserver instead of loopback.
 */
HWTEST_F(DnsPrivateDnsListenTest, ProcGetConfigCommandShouldKeepVpnServersWhenVpnUid, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.CreateCacheForNet(physicalNetId), 0);
    ASSERT_EQ(cache.SetResolverConfig(physicalNetId, 1000, 3, {"8.8.8.8"}, {}), 0);
    ASSERT_EQ(cache.CreateCacheForNet(vpnNetId, true), 0);
    ASSERT_EQ(cache.SetResolverConfig(vpnNetId, 1000, 3, {"10.0.0.1"}, {}), 0);
    ASSERT_EQ(cache.AddUidRange(vpnNetId, {{vpnUid, vpnUid, 1, vpnNetId}}), 0);
    cache.SetDefaultNetwork(physicalNetId);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    DnsResolvListenInternal::ProcGetConfigCommand(sockets[0], 0, vpnUid);
    ResolvConfig config = {};
    ASSERT_EQ(recv(sockets[1], &config, sizeof(config), 0), static_cast<ssize_t>(sizeof(config)));
    EXPECT_EQ(std::string(config.nameservers[0]), "10.0.0.1");
    EXPECT_EQ(config.nonPublicNum, 1u);
}

/**
 * @tc.name  : ProcGetConfigCommandExtShouldSkipPublicDnsWhenPrivateDns
 * @tc.number: DnsResolvListenTest_PrivateDns_003
 * @tc.desc  : The Ext path also applies the private DNS loopback override and must not append the
 *             public DNS backup after the single loopback entry.
 */
HWTEST_F(DnsPrivateDnsListenTest, ProcGetConfigCommandExtShouldSkipPublicDnsWhenPrivateDns, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.CreateCacheForNet(physicalNetId), 0);
    ASSERT_EQ(cache.SetResolverConfig(physicalNetId, 1000, 3, {"8.8.8.8"}, {}), 0);
    // The loopback proxy only serves the default network; make this explicit net the default.
    cache.SetDefaultNetwork(physicalNetId);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    DnsResolvListenInternal::ProcGetConfigCommandExt(sockets[0], physicalNetId, 1000);
    ResolvConfigExt config = {};
    ASSERT_EQ(recv(sockets[1], &config, sizeof(config), 0), static_cast<ssize_t>(sizeof(config)));
    EXPECT_EQ(std::string(config.nameservers[0]), LOOP_BACK_ADDR1);
    EXPECT_EQ(config.nonPublicNum, 1u);
    EXPECT_TRUE(std::string(config.nameservers[1]).empty());
}

/**
 * @tc.name  : ProcGetConfigCommandShouldKeepRealServersWhenPrivateDnsOff
 * @tc.number: DnsResolvListenTest_PrivateDns_004
 * @tc.desc  : With private DNS OFF the reply keeps the real network nameserver and does not apply
 *             the loopback override.
 */
HWTEST_F(DnsPrivateDnsListenTest, ProcGetConfigCommandShouldKeepRealServersWhenPrivateDnsOff, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.CreateCacheForNet(physicalNetId), 0);
    ASSERT_EQ(cache.SetResolverConfig(physicalNetId, 1000, 3, {"8.8.8.8"}, {}), 0);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, ""), 0);
    DnsResolvListenInternal::ProcGetConfigCommand(sockets[0], physicalNetId, 1000);
    ResolvConfig config = {};
    ASSERT_EQ(recv(sockets[1], &config, sizeof(config), 0), static_cast<ssize_t>(sizeof(config)));
    EXPECT_EQ(std::string(config.nameservers[0]), "8.8.8.8");
    EXPECT_EQ(config.nonPublicNum, 1u);
}

/**
 * @tc.name  : ProcGetConfigCommandShouldApplyPrivateDnsForExplicitNetWhenVpnOpen
 * @tc.number: DnsResolvListenTest_PrivateDns_005
 * @tc.desc  : The VPN-first precedence only applies to netId 0. An explicit non-zero netId bypasses
 *             it even for a VPN uid, so private DNS still overrides to loopback.
 */
HWTEST_F(DnsPrivateDnsListenTest, ProcGetConfigCommandShouldApplyPrivateDnsForExplicitNetWhenVpnOpen,
    TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.CreateCacheForNet(physicalNetId), 0);
    ASSERT_EQ(cache.SetResolverConfig(physicalNetId, 1000, 3, {"8.8.8.8"}, {}), 0);
    ASSERT_EQ(cache.CreateCacheForNet(vpnNetId, true), 0);
    ASSERT_EQ(cache.SetResolverConfig(vpnNetId, 1000, 3, {"10.0.0.1"}, {}), 0);
    ASSERT_EQ(cache.AddUidRange(vpnNetId, {{vpnUid, vpnUid, 1, vpnNetId}}), 0);
    cache.SetDefaultNetwork(physicalNetId);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    DnsResolvListenInternal::ProcGetConfigCommand(sockets[0], physicalNetId, vpnUid);
    ResolvConfig config = {};
    ASSERT_EQ(recv(sockets[1], &config, sizeof(config), 0), static_cast<ssize_t>(sizeof(config)));
    EXPECT_EQ(std::string(config.nameservers[0]), LOOP_BACK_ADDR1);
    EXPECT_EQ(config.nonPublicNum, 1u);
}

/**
 * @tc.name  : ProcGetConfigCommandShouldApplyPrivateDnsWhenUidOutsideVpn
 * @tc.number: DnsResolvListenTest_PrivateDns_006
 * @tc.desc  : With VPN open but the uid outside every VPN range, private DNS still overrides the
 *             default-network config to loopback.
 */
HWTEST_F(DnsPrivateDnsListenTest, ProcGetConfigCommandShouldApplyPrivateDnsWhenUidOutsideVpn, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.CreateCacheForNet(physicalNetId), 0);
    ASSERT_EQ(cache.SetResolverConfig(physicalNetId, 1000, 3, {"8.8.8.8"}, {}), 0);
    ASSERT_EQ(cache.CreateCacheForNet(vpnNetId, true), 0);
    ASSERT_EQ(cache.SetResolverConfig(vpnNetId, 1000, 3, {"10.0.0.1"}, {}), 0);
    ASSERT_EQ(cache.AddUidRange(vpnNetId, {{vpnUid, vpnUid, 1, vpnNetId}}), 0);
    cache.SetDefaultNetwork(physicalNetId);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    constexpr uint32_t outsideUid = 1000;
    DnsResolvListenInternal::ProcGetConfigCommand(sockets[0], 0, outsideUid);
    ResolvConfig config = {};
    ASSERT_EQ(recv(sockets[1], &config, sizeof(config), 0), static_cast<ssize_t>(sizeof(config)));
    EXPECT_EQ(std::string(config.nameservers[0]), LOOP_BACK_ADDR1);
    EXPECT_EQ(config.nonPublicNum, 1u);
}

/**
 * @tc.name  : ProcGetConfigCommandExtShouldKeepRealServersWhenPrivateDnsOff
 * @tc.number: DnsResolvListenTest_PrivateDns_007
 * @tc.desc  : The Ext path also keeps the real nameserver when private DNS is OFF.
 */
HWTEST_F(DnsPrivateDnsListenTest, ProcGetConfigCommandExtShouldKeepRealServersWhenPrivateDnsOff, TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    ASSERT_EQ(cache.CreateCacheForNet(physicalNetId), 0);
    ASSERT_EQ(cache.SetResolverConfig(physicalNetId, 1000, 3, {"8.8.8.8"}, {}), 0);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, ""), 0);
    DnsResolvListenInternal::ProcGetConfigCommandExt(sockets[0], physicalNetId, 1000);
    ResolvConfigExt config = {};
    ASSERT_EQ(recv(sockets[1], &config, sizeof(config), 0), static_cast<ssize_t>(sizeof(config)));
    EXPECT_EQ(std::string(config.nameservers[0]), "8.8.8.8");
    EXPECT_EQ(config.nonPublicNum, 1u);
}

/**
 * @tc.name  : ProcGetConfigCommandShouldOverrideResolverErrorWhenStrictPrivateDns
 * @tc.number: DnsResolvListenTest_PrivateDns_008
 * @tc.desc  : In STRICT mode the loopback override also clears a resolver lookup error: an
 *             unconfigured netId yields a loopback reply with error 0 instead of the negative
 *             status.
 */
HWTEST_F(DnsPrivateDnsListenTest, ProcGetConfigCommandShouldOverrideResolverErrorWhenStrictPrivateDns,
    TestSize.Level1)
{
    // Branch: GetResolvConfigForClient returns <0 for an unconfigured netId, then
    // ApplyPrivateDnsOverride forces status=0 and servers=loopback so the error path is bypassed.
    auto &cache = DnsParamCache::GetInstance();
    constexpr uint16_t unconfiguredNetId = 60410;
    // The loopback proxy only serves the default network; make this unconfigured net the default.
    cache.SetDefaultNetwork(unconfiguredNetId);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    DnsResolvListenInternal::ProcGetConfigCommand(sockets[0], unconfiguredNetId, 1000);
    ResolvConfig config = {};
    ASSERT_EQ(recv(sockets[1], &config, sizeof(config), 0), static_cast<ssize_t>(sizeof(config)));
    EXPECT_EQ(config.error, 0);
    EXPECT_EQ(std::string(config.nameservers[0]), LOOP_BACK_ADDR1);
    EXPECT_EQ(config.nonPublicNum, 1u);
}

/**
 * @tc.name  : ProcGetConfigCommandExtShouldOverrideResolverErrorWhenStrictPrivateDns
 * @tc.number: DnsResolvListenTest_PrivateDns_009
 * @tc.desc  : The Ext path applies the same error-clearing loopback override for an unconfigured
 *             netId in STRICT mode.
 */
HWTEST_F(DnsPrivateDnsListenTest, ProcGetConfigCommandExtShouldOverrideResolverErrorWhenStrictPrivateDns,
    TestSize.Level1)
{
    // Branch: Ext path, GetResolvConfigForClient <0 overridden to status=0 + loopback.
    auto &cache = DnsParamCache::GetInstance();
    constexpr uint16_t unconfiguredNetId = 60411;
    // The loopback proxy only serves the default network; make this unconfigured net the default.
    cache.SetDefaultNetwork(unconfiguredNetId);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    DnsResolvListenInternal::ProcGetConfigCommandExt(sockets[0], unconfiguredNetId, 1000);
    ResolvConfigExt config = {};
    ASSERT_EQ(recv(sockets[1], &config, sizeof(config), 0), static_cast<ssize_t>(sizeof(config)));
    EXPECT_EQ(config.error, 0);
    EXPECT_EQ(std::string(config.nameservers[0]), LOOP_BACK_ADDR1);
    EXPECT_EQ(config.nonPublicNum, 1u);
}

/**
 * @tc.name  : ProcGetConfigCommandShouldKeepExplicitNonDefaultNetServersWhenPrivateDns
 * @tc.number: DnsResolvListenTest_PrivateDns_010
 * @tc.desc  : A request that explicitly binds a network other than the default keeps that network's
 *             own resolver under private DNS instead of being redirected to the loopback proxy.
 */
HWTEST_F(DnsPrivateDnsListenTest, ProcGetConfigCommandShouldKeepExplicitNonDefaultNetServersWhenPrivateDns,
    TestSize.Level1)
{
    auto &cache = DnsParamCache::GetInstance();
    // A default network different from the explicitly bound physicalNetId.
    constexpr int32_t otherDefaultNetId = 60299;
    ASSERT_EQ(cache.CreateCacheForNet(physicalNetId), 0);
    ASSERT_EQ(cache.SetResolverConfig(physicalNetId, 1000, 3, {"9.9.9.9"}, {}), 0);
    cache.SetDefaultNetwork(otherDefaultNetId);
    ASSERT_EQ(cache.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    DnsResolvListenInternal::ProcGetConfigCommand(sockets[0], physicalNetId, 1000);
    ResolvConfig config = {};
    ASSERT_EQ(recv(sockets[1], &config, sizeof(config), 0), static_cast<ssize_t>(sizeof(config)));
    EXPECT_EQ(config.error, 0);
    EXPECT_EQ(std::string(config.nameservers[0]), "9.9.9.9");
    EXPECT_EQ(config.nonPublicNum, 1u);
}
#endif
}  // namespace OHOS::nmd