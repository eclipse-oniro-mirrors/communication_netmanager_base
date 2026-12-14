/*
 * Copyright (c) 2022 Huawei Device Co., Ltd.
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

#include <chrono>
#include <gtest/gtest.h>
#include <thread>

#ifdef GTEST_API_
#define private public
#define protected public
#endif

#include "dns_manager.h"
#include "dns_config_client.h"

namespace OHOS {
namespace nmd {
namespace {
using namespace testing::ext;
std::string INTERFACE_NAME = "interface_name";
std::string INFO = "info";
const uint16_t NET_ID = 2;
uint16_t BASE_TIMEOUT_MILLIS = 2000;
uint8_t RETRY_COUNT = 3;
} // namespace

class DnsManagerTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
};

void DnsManagerTest::SetUpTestCase() {}

void DnsManagerTest::TearDownTestCase() {}

void DnsManagerTest::SetUp() {}

void DnsManagerTest::TearDown() {}

HWTEST_F(DnsManagerTest, InterfaceTest001, TestSize.Level1)
{
    DnsManager dnsManager;
    std::vector<std::string> servers;
    std::vector<std::string> domains;
    int32_t ret = dnsManager.SetResolverConfig(NET_ID, BASE_TIMEOUT_MILLIS, RETRY_COUNT, servers, domains);
    EXPECT_NE(ret, 0);

    ret = dnsManager.GetResolverConfig(NET_ID, servers, domains, BASE_TIMEOUT_MILLIS, RETRY_COUNT);
    EXPECT_NE(ret, 0);

    ret = dnsManager.CreateNetworkCache(NET_ID);
    EXPECT_EQ(ret, 0);

    dnsManager.SetDefaultNetwork(NET_ID);

    dnsManager.ShareDnsSet(NET_ID);

    dnsManager.StartDnsProxyListen();

    dnsManager.StartDnsProxyListen();

    dnsManager.StopDnsProxyListen();

    dnsManager.GetDumpInfo(INFO);

    ret = dnsManager.DestroyNetworkCache(NET_ID);
    EXPECT_EQ(ret, 0);

    std::string hostName = "www.baidu.com";
    std::string serverName;
    AddrInfo hints;
    std::vector<AddrInfo> res;
    dnsManager.GetAddrInfo(hostName, serverName, hints, NET_ID, res);
}

HWTEST_F(DnsManagerTest, EnableIpv6Test001, TestSize.Level1)
{
    DnsManager dnsManager;
    uint16_t netId = 123;
    std::string destination = "123";
    std::string nextHop = "";
    dnsManager.EnableIpv6(netId, destination, nextHop);
    EXPECT_EQ(destination, "123");
    destination = "2001:db8:85a3::8a2e:370:7334";
    dnsManager.EnableIpv6(netId, destination, nextHop);
    nextHop = "2001:db8:85a3::8a2e:370:7335";
    dnsManager.EnableIpv6(netId, destination, nextHop);
    destination = "123";
    dnsManager.EnableIpv6(netId, destination, nextHop);
    destination = "2001:db8:85a3::8a2e:370:7334/64";
    dnsManager.EnableIpv6(netId, destination, nextHop);
    destination = "::/0";
    dnsManager.EnableIpv6(netId, destination, nextHop);
    EXPECT_FALSE(DnsParamCache::GetInstance().IsIpv6Enable(netId));
}

HWTEST_F(DnsManagerTest, EnableIpv6Test002, TestSize.Level1)
{
    DnsManager dnsManager;
    uint16_t netId = 124;
    std::string destination = "::/0";
    std::string nextHop = "fe80::1";

    dnsManager.CreateNetworkCache(netId);
    dnsManager.EnableIpv6(netId, destination, nextHop, true);
    EXPECT_TRUE(DnsParamCache::GetInstance().IsIpv6Enable(netId));

    dnsManager.EnableIpv6(netId, destination, nextHop, false);
    EXPECT_FALSE(DnsParamCache::GetInstance().IsIpv6Enable(netId));

    dnsManager.DestroyNetworkCache(netId);
}

HWTEST_F(DnsManagerTest, EnableIpv6Test003, TestSize.Level1)
{
    DnsManager dnsManager;
    uint16_t netId = 125;
    std::string destination = "";
    std::string nextHop = "";

    dnsManager.CreateNetworkCache(netId);
    dnsManager.EnableIpv6(netId, destination, nextHop, false);
    EXPECT_FALSE(DnsParamCache::GetInstance().IsIpv6Enable(netId));

    dnsManager.DestroyNetworkCache(netId);
}

HWTEST_F(DnsManagerTest, EnableIpv4Test001, TestSize.Level1)
{
    DnsManager dnsManager;
    uint16_t netId = 123;
    std::string destination = "123";
    std::string nextHop = "";
    dnsManager.CreateNetworkCache(netId);
    dnsManager.EnableIpv4(netId, destination, nextHop);
    EXPECT_EQ(destination, "123");
    destination = "192.100.100.1/ab";
    dnsManager.EnableIpv4(netId, destination, nextHop);
    nextHop = "192.100.100.1/0";
    dnsManager.EnableIpv4(netId, destination, nextHop);
    destination = "192.100.100.1";
    dnsManager.EnableIpv4(netId, destination, nextHop);
    destination = "0.0.0.0";
    dnsManager.EnableIpv4(netId, destination, nextHop);
    EXPECT_TRUE(DnsParamCache::GetInstance().IsIpv4Enable(netId));
    dnsManager.SetClatDnsEnableIpv4(netId, true);
    dnsManager.DestroyNetworkCache(netId);
}

HWTEST_F(DnsManagerTest, GetAddrInfoTest001, TestSize.Level1)
{
    DnsManager dnsManager;
    std::string hostName;
    std::string serverName = "www.baidu.com";
    AddrInfo hints;
    std::vector<AddrInfo> res;
    auto result = dnsManager.GetAddrInfo(hostName, serverName, hints, NET_ID, res);
    EXPECT_NE(result, -1);
}

HWTEST_F(DnsManagerTest, FillAddrInfoTest001, TestSize.Level1)
{
    DnsManager dnsManager;
    std::vector<AddrInfo> addrInfo;
    addrinfo *res = nullptr;
    auto result = dnsManager.FillAddrInfo(addrInfo, res);
    EXPECT_EQ(result, 0);
}

HWTEST_F(DnsManagerTest, SetIpv6UidBlackList001, TestSize.Level1)
{
    DnsManager dnsManager;
    std::vector<int32_t> netIds;
    int32_t uid = -1;
    auto result = dnsManager.SetIpv6UidBlackList(netIds, uid);
    EXPECT_EQ(result, 401);
}

HWTEST_F(DnsManagerTest, SetPresetDomains001, TestSize.Level1)
{
    DnsManager dnsManager;
    std::map<uint32_t, std::vector<std::string>> presetDomains;
    presetDomains[20000001] = {"example.com", "test.com"};
    auto result = dnsManager.SetPresetDomains(presetDomains);
    EXPECT_EQ(result, 0);
}

#ifdef FEATURE_NET_FIREWALL_ENABLE
HWTEST_F(DnsManagerTest, SetFirewallRules001, TestSize.Level1)
{
    DnsManager dnsManager;
    std::vector<sptr<NetFirewallBaseRule>> ruleList;
    int32_t ret = dnsManager.SetFirewallRules(NetFirewallRuleType::RULE_IP, ruleList, false);
    EXPECT_EQ(ret, -1);
    ruleList.emplace_back(nullptr);
    ret = dnsManager.SetFirewallRules(NetFirewallRuleType::RULE_IP, ruleList, false);
    EXPECT_EQ(ret, 0);
    EXPECT_TRUE(dnsManager.firewallDomainRules_.empty());
}

HWTEST_F(DnsManagerTest, SetFirewallRules002, TestSize.Level1)
{
    /* Ownership contract: the RULE_DOMAIN path calls shared_from_this()
     * (pre-warm queue submit) — a stack-constructed DnsManager makes that
     * throw bad_weak_ptr and abort the whole test binary (device run
     * blocker). Own it by shared_ptr like every production holder. */
    auto dnsManager = std::make_shared<DnsManager>();
    std::vector<sptr<NetFirewallBaseRule>> ruleList;
    ruleList.emplace_back(nullptr);
    auto domainRule = sptr<NetFirewallDomainRule>::MakeSptr();
    domainRule->ruleAction = FirewallRuleAction::RULE_DENY;
    ruleList.emplace_back(domainRule);
    int32_t ret = dnsManager->SetFirewallRules(NetFirewallRuleType::RULE_DOMAIN, ruleList, false);
    EXPECT_EQ(ret, 0);
    EXPECT_TRUE(dnsManager->firewallDomainRules_.empty());
    ret = dnsManager->SetFirewallRules(NetFirewallRuleType::RULE_DOMAIN, ruleList, true);
    EXPECT_EQ(ret, 0);
    EXPECT_TRUE(dnsManager->firewallDomainRules_.empty());
}

HWTEST_F(DnsManagerTest, SetFirewallRules003, TestSize.Level1)
{
    /* Same ownership contract as SetFirewallRules002 — shared_ptr owned.
     * The pre-warm submit is async on the ffrt queue: give the worker a
     * window before asserting on firewallDomainRules_. */
    auto dnsManager = std::make_shared<DnsManager>();
    std::vector<sptr<NetFirewallBaseRule>> ruleList;
    auto domainRule = sptr<NetFirewallDomainRule>::MakeSptr();
    domainRule->ruleAction = FirewallRuleAction::RULE_ALLOW;
    ruleList.emplace_back(domainRule);
    int32_t ret = dnsManager->SetFirewallRules(NetFirewallRuleType::RULE_DOMAIN, ruleList, false);
    EXPECT_EQ(ret, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(dnsManager->firewallDomainRules_.empty());
    ret = dnsManager->SetFirewallRules(NetFirewallRuleType::RULE_DOMAIN, ruleList, true);
    EXPECT_EQ(ret, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_TRUE(dnsManager->firewallDomainRules_.empty());
    NetFirewallDomainParam domains;
    domainRule->domains.emplace_back(domains);
    ret = dnsManager->SetFirewallRules(NetFirewallRuleType::RULE_DOMAIN, ruleList, true);
    EXPECT_EQ(ret, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_TRUE(dnsManager->firewallDomainRules_.empty());
}

HWTEST_F(DnsManagerTest, EeffectDomainRules001, TestSize.Level1)
{
    /* Same ownership contract as SetFirewallRules002 — shared_ptr owned
     * (stack construction aborts via shared_from_this). Async submit:
     * give the ffrt worker a window before asserting. */
    auto dnsManager = std::make_shared<DnsManager>();
    std::vector<sptr<NetFirewallBaseRule>> ruleList;
    auto domainRule = sptr<NetFirewallDomainRule>::MakeSptr();
    domainRule->ruleAction = FirewallRuleAction::RULE_ALLOW;
    ruleList.emplace_back(domainRule);
    dnsManager->EeffectDomainRules(NetFirewallRuleType::RULE_DOMAIN, ruleList, false);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_FALSE(dnsManager->firewallDomainRules_.empty());
}

#endif

/**
 * @tc.name  : SetPrivateDnsConfigStrictAcquiresPrivateOwner
 * @tc.number: DnsManagerTest_PrivateDns_001
 * @tc.desc  : A non-OFF private DNS config must acquire the proxy for the PRIVATE_DNS owner only,
 *             leaving the network-share owner untouched.
 */
HWTEST_F(DnsManagerTest, SetPrivateDnsConfigStrictAcquiresPrivateOwner, TestSize.Level1)
{
    DnsManager dnsManager;
    int32_t ret = dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub");
    EXPECT_EQ(ret, 0);
    EXPECT_TRUE(dnsManager.IsPrivateDnsProxyHeld());
    EXPECT_FALSE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::SHARE));
    (void)dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
    dnsManager.StopDnsProxyListen();
}

/**
 * @tc.name  : SetPrivateDnsConfigOffReleasesPrivateOwner
 * @tc.number: DnsManagerTest_PrivateDns_002
 * @tc.desc  : Switching back to OFF releases the PRIVATE_DNS owner acquired by an earlier STRICT config.
 */
HWTEST_F(DnsManagerTest, SetPrivateDnsConfigOffReleasesPrivateOwner, TestSize.Level1)
{
    DnsManager dnsManager;
    ASSERT_EQ(dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    ASSERT_TRUE(dnsManager.IsPrivateDnsProxyHeld());
    int32_t ret = dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
    EXPECT_EQ(ret, 0);
    EXPECT_FALSE(dnsManager.IsPrivateDnsProxyHeld());
    dnsManager.StopDnsProxyListen();
}

/**
 * @tc.name  : ShareAndPrivateCoexistKeepsAllInterfaces
 * @tc.number: DnsManagerTest_PrivateDns_003
 * @tc.desc  : When network share already holds the proxy on all interfaces, adding private DNS must
 *             keep both owners and must not rebind the proxy to loopback only.
 */
HWTEST_F(DnsManagerTest, ShareAndPrivateCoexistKeepsAllInterfaces, TestSize.Level1)
{
    DnsManager dnsManager;
    ASSERT_EQ(dnsManager.StartDnsProxyListen(false), 0);
    ASSERT_TRUE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::SHARE));
    ASSERT_EQ(dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    EXPECT_TRUE(dnsManager.shareProxyHeld_);
    EXPECT_TRUE(dnsManager.privateDnsProxyHeld_);
    EXPECT_FALSE(dnsManager.dnsProxyListen_->IsBindLoopbackOnly());
    (void)dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
    dnsManager.StopDnsProxyListen();
}

/**
 * @tc.name  : ReleasePrivateWhileShareHeldKeepsListening
 * @tc.number: DnsManagerTest_PrivateDns_004
 * @tc.desc  : Releasing private DNS while network share still holds the proxy must keep the proxy
 *             listening and leave the SHARE owner in place.
 */
HWTEST_F(DnsManagerTest, ReleasePrivateWhileShareHeldKeepsListening, TestSize.Level1)
{
    DnsManager dnsManager;
    ASSERT_EQ(dnsManager.StartDnsProxyListen(false), 0);
    ASSERT_EQ(dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_STRICT, "dot.pub"), 0);
    ASSERT_TRUE(dnsManager.privateDnsProxyHeld_);
    ASSERT_TRUE(dnsManager.shareProxyHeld_);
    (void)dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
    EXPECT_TRUE(dnsManager.dnsProxyListen_->IsListening());
    EXPECT_TRUE(dnsManager.shareProxyHeld_);
    EXPECT_FALSE(dnsManager.privateDnsProxyHeld_);
    dnsManager.StopDnsProxyListen();
}

/**
 * @tc.name  : IsDnsProxyHeldByReportsOwnerStateIndependently
 * @tc.number: DnsManagerTest_PrivateDns_005
 * @tc.desc  : The two owners are tracked separately. Releasing the SHARE owner must not drop the
 *             PRIVATE_DNS owner acquired earlier.
 */
HWTEST_F(DnsManagerTest, IsDnsProxyHeldByReportsOwnerStateIndependently, TestSize.Level1)
{
    DnsManager dnsManager;
    EXPECT_FALSE(dnsManager.IsPrivateDnsProxyHeld());
    EXPECT_FALSE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::PRIVATE_DNS));
    EXPECT_FALSE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::SHARE));

    ASSERT_EQ(dnsManager.StartDnsProxyListen(true), 0);
    EXPECT_TRUE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::PRIVATE_DNS));
    EXPECT_FALSE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::SHARE));

    dnsManager.StopDnsProxyListen();
    EXPECT_TRUE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::PRIVATE_DNS));
    (void)dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
    EXPECT_FALSE(dnsManager.IsPrivateDnsProxyHeld());
}

/**
 * @tc.name  : AcquireDnsProxyListenIsIdempotentForSameOwner
 * @tc.number: DnsManagerTest_PrivateDns_006
 * @tc.desc  : Acquiring the proxy twice for PRIVATE_DNS succeeds without a second bind.
 */
HWTEST_F(DnsManagerTest, AcquireDnsProxyListenIsIdempotentForSameOwner, TestSize.Level1)
{
    DnsManager dnsManager;
    ASSERT_EQ(dnsManager.StartDnsProxyListen(true), 0);
    EXPECT_EQ(dnsManager.StartDnsProxyListen(true), 0);
    EXPECT_TRUE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::PRIVATE_DNS));
    (void)dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
}

/**
 * @tc.name  : SetPrivateDnsConfigInvalidHostRollsBackNewlyAcquiredOwner
 * @tc.number: DnsManagerTest_PrivateDns_007
 * @tc.desc  : When the cache rejects the config after the proxy was newly acquired, the owner must
 *             be rolled back so the proxy is not left held without a valid config.
 */
HWTEST_F(DnsManagerTest, SetPrivateDnsConfigInvalidHostRollsBackNewlyAcquiredOwner, TestSize.Level1)
{
    DnsManager dnsManager;
    int32_t ret = dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, "bad host");
    EXPECT_NE(ret, 0);
    EXPECT_FALSE(dnsManager.IsPrivateDnsProxyHeld());
    dnsManager.StopDnsProxyListen();
}

/**
 * @tc.name  : SetPrivateDnsConfigOffWithoutOwnerIsSafe
 * @tc.number: DnsManagerTest_PrivateDns_008
 * @tc.desc  : Switching to OFF with no owner held must succeed without starting or leaving the
 *             proxy listening.
 */
HWTEST_F(DnsManagerTest, SetPrivateDnsConfigOffWithoutOwnerIsSafe, TestSize.Level1)
{
    DnsManager dnsManager;
    EXPECT_EQ(dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, ""), 0);
    EXPECT_FALSE(dnsManager.IsPrivateDnsProxyHeld());
    EXPECT_FALSE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::SHARE));
}

/**
 * @tc.name  : SetPrivateDnsConfigInvalidHostKeepsOwnerWhenAlreadyHeld
 * @tc.number: DnsManagerTest_PrivateDns_009
 * @tc.desc  : When the proxy is already held and the cache rejects the new config, the owner must
 *             not be released because this call did not acquire it.
 */
HWTEST_F(DnsManagerTest, SetPrivateDnsConfigInvalidHostKeepsOwnerWhenAlreadyHeld, TestSize.Level1)
{
    // Branch: AcquireDnsProxyListen returns success with firstAcquire=false (owner already held),
    // then cache SetPrivateDnsConfig fails -> no rollback release.
    DnsManager dnsManager;
    ASSERT_EQ(dnsManager.StartDnsProxyListen(true), 0);
    ASSERT_TRUE(dnsManager.IsPrivateDnsProxyHeld());
    int32_t ret = dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_AUTO, "bad host");
    EXPECT_NE(ret, 0);
    EXPECT_TRUE(dnsManager.IsPrivateDnsProxyHeld());
    (void)dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
}

/**
 * @tc.name  : SetPrivateDnsConfigOffInvalidHostKeepsOwner
 * @tc.number: DnsManagerTest_PrivateDns_010
 * @tc.desc  : In the OFF path a cache rejection returns the error before the release step, so an
 *             owner acquired earlier stays in place.
 */
HWTEST_F(DnsManagerTest, SetPrivateDnsConfigOffInvalidHostKeepsOwner, TestSize.Level1)
{
    // Branch: mode==OFF skips acquire; cache SetPrivateDnsConfig fails -> return before release.
    DnsManager dnsManager;
    ASSERT_EQ(dnsManager.StartDnsProxyListen(true), 0);
    ASSERT_TRUE(dnsManager.IsPrivateDnsProxyHeld());
    int32_t ret = dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "bad host");
    EXPECT_NE(ret, 0);
    EXPECT_TRUE(dnsManager.IsPrivateDnsProxyHeld());
    (void)dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
}

/**
 * @tc.name  : ReleaseShareWhilePrivateHeldRebindsToLoopback
 * @tc.number: DnsManagerTest_PrivateDns_011
 * @tc.desc  : After private DNS acquired the proxy on loopback, adding and then releasing the
 *             network-share owner must rebind the still-held private proxy back to loopback.
 */
HWTEST_F(DnsManagerTest, ReleaseShareWhilePrivateHeldRebindsToLoopback, TestSize.Level1)
{
    // Branch: ReleaseDnsProxyListen rebind path (IsBindLoopbackOnly != loopbackOnly) reached when
    // the share owner is released while the private owner remains.
    DnsManager dnsManager;
    ASSERT_EQ(dnsManager.StartDnsProxyListen(true), 0);
    ASSERT_TRUE(dnsManager.IsPrivateDnsProxyHeld());
    ASSERT_EQ(dnsManager.StartDnsProxyListen(false), 0);
    ASSERT_TRUE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::SHARE));
    EXPECT_FALSE(dnsManager.dnsProxyListen_->IsBindLoopbackOnly());
    dnsManager.StopDnsProxyListen();
    EXPECT_TRUE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::PRIVATE_DNS));
    EXPECT_FALSE(dnsManager.IsDnsProxyHeldBy(DnsManager::DnsProxyOwner::SHARE));
    EXPECT_TRUE(dnsManager.dnsProxyListen_->IsListening());
    EXPECT_TRUE(dnsManager.dnsProxyListen_->IsBindLoopbackOnly());
    (void)dnsManager.SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
}
} // namespace nmd
} // namespace OHOS
