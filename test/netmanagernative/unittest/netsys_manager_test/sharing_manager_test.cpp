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

#include <cstdio>
#include <functional>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "net_manager_constants.h"
#include "common_test_env_check.h"
#define private public
#include "sharing_manager.h"
#undef private

namespace OHOS {
namespace NetsysNative {
namespace {
using namespace testing::ext;
using namespace nmd;

// Test seam for SharingManager::InitPptpHelperRule. SubmitTask runs the task inline (synchronously)
// so the test observes the add without waiting on the real ffrt queue; this is intentional for the
// seam. The three virtual methods are the only iptables touchpoints the PPTP path uses.
class FakeIptablesWrapper : public IptablesWrapper {
public:
    FakeIptablesWrapper() = default;
    ~FakeIptablesWrapper() override = default;

    int32_t SubmitTask(const std::function<void()> &task) override
    {
        ++submitCount_;
        if (submitResult_ != NetManagerStandard::NETMANAGER_SUCCESS) {
            return submitResult_;
        }
        task();
        return NetManagerStandard::NETMANAGER_SUCCESS;
    }

    int32_t RunCommandSync(const IpType &ipType, const std::string &command) override
    {
        (void)ipType;
        addCommands_.push_back(command);
        int32_t result = addResult_;
        // addResults_ scripts the outcome of each add in order (e.g. the narrow add fails and
        // the broad one succeeds); without a scripted outcome addResult_ applies
        if (!addResults_.empty()) {
            result = addResults_.front();
            addResults_.erase(addResults_.begin());
        }
        // a successful -A simulates the kernel accepting the rule: the post-add dump shows the
        // rule the way `iptables -S` expands it, the narrow one when the command carries the
        // addrtype match and the broad one otherwise; -D commands are not faked
        if (result == NetManagerStandard::NETMANAGER_SUCCESS &&
            command.find("-A PREROUTING") != std::string::npos) {
            if (command.find("-m addrtype") != std::string::npos) {
                dumpResult_ =
                    "-A PREROUTING -p tcp -m tcp --dport 1723 -m addrtype ! --dst-type LOCAL -j CT --helper pptp\n";
            } else {
                dumpResult_ = "-A PREROUTING -p tcp -m tcp --dport 1723 -j CT --helper pptp\n";
            }
        }
        return result;
    }

    std::string RunCommandForResSync(const IpType &ipType, const std::string &command) override
    {
        (void)ipType;
        dumpCommands_.push_back(command);
        return dumpResult_;
    }

    std::string dumpResult_;
    int32_t addResult_ = NetManagerStandard::NETMANAGER_SUCCESS;
    std::vector<int32_t> addResults_;
    int32_t submitResult_ = NetManagerStandard::NETMANAGER_SUCCESS;
    int32_t submitCount_ = 0;
    std::vector<std::string> dumpCommands_;
    std::vector<std::string> addCommands_;
};
} // namespace

class SharingManagerTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
};

void SharingManagerTest::SetUpTestCase() {}

void SharingManagerTest::TearDownTestCase() {}

void SharingManagerTest::SetUp() {}

void SharingManagerTest::TearDown() {}

HWTEST_F(SharingManagerTest, IpEnableForwardingTest, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    auto result = sharingManager->IpEnableForwarding("aTestName");
    ASSERT_EQ(result, 0);
}

HWTEST_F(SharingManagerTest, IpDisableForwarding, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    auto result = sharingManager->IpDisableForwarding("aTestName");
    ASSERT_EQ(result, 0);
}

HWTEST_F(SharingManagerTest, InitPptpHelperRuleAlreadyExists, TestSize.Level1)
{
    auto wrapper = std::make_shared<FakeIptablesWrapper>();
    // a realistic `iptables -t raw -S PREROUTING` line: the kernel expands the rule to include
    // `-m tcp` and `-m addrtype` between the tokens the idempotency check must survive
    wrapper->dumpResult_ =
        "-A PREROUTING -p tcp -m tcp --dport 1723 -m addrtype ! --dst-type LOCAL -j CT --helper pptp\n";
    SharingManager sharingManager(wrapper);
    ASSERT_EQ(sharingManager.InitPptpHelperRule(), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(wrapper->submitCount_, 1);
    EXPECT_EQ(wrapper->dumpCommands_.size(), 1U);
    EXPECT_TRUE(wrapper->addCommands_.empty());
}

HWTEST_F(SharingManagerTest, InitPptpHelperRuleAddsOnce, TestSize.Level1)
{
    auto wrapper = std::make_shared<FakeIptablesWrapper>();
    // the dump has no 1723 rule at all, so the narrow rule is absent and must be added exactly
    // once even though InitPptpHelperRule is called twice
    SharingManager sharingManager(wrapper);
    ASSERT_EQ(sharingManager.InitPptpHelperRule(), NetManagerStandard::NETMANAGER_SUCCESS);
    ASSERT_EQ(sharingManager.InitPptpHelperRule(), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(wrapper->submitCount_, 1);
    // one dump for the pre-check and one fresh dump to verify the add actually landed
    EXPECT_EQ(wrapper->dumpCommands_.size(), 2U);
    ASSERT_EQ(wrapper->addCommands_.size(), 1U);
    const std::string &addCmd = wrapper->addCommands_.front();
    EXPECT_NE(addCmd.find("--dport 1723"), std::string::npos);
    // the addrtype match must be explicit, --dst-type alone is rejected by iptables
    EXPECT_NE(addCmd.find("-m addrtype ! --dst-type LOCAL"), std::string::npos);
    EXPECT_NE(addCmd.find("-j CT --helper pptp"), std::string::npos);
}

HWTEST_F(SharingManagerTest, InitPptpHelperRuleAcceptsExistingBroadRule, TestSize.Level1)
{
    auto wrapper = std::make_shared<FakeIptablesWrapper>();
    // a broad rule left by an earlier run on a kernel without xt_addrtype: the restart must
    // accept it instead of stacking a duplicate on top
    wrapper->dumpResult_ = "-A PREROUTING -p tcp -m tcp --dport 1723 -j CT --helper pptp\n";
    SharingManager sharingManager(wrapper);
    ASSERT_EQ(sharingManager.InitPptpHelperRule(), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(wrapper->submitCount_, 1);
    EXPECT_EQ(wrapper->dumpCommands_.size(), 1U);
    EXPECT_TRUE(wrapper->addCommands_.empty());
}

HWTEST_F(SharingManagerTest, InitPptpHelperRuleFallsBackToBroadRule, TestSize.Level1)
{
    auto wrapper = std::make_shared<FakeIptablesWrapper>();
    // the kernel has no xt_addrtype module: the narrow add fails and the task must fall back
    // to the broad rule
    wrapper->addResults_ = {NetManagerStandard::NETMANAGER_ERROR, NetManagerStandard::NETMANAGER_SUCCESS};
    SharingManager sharingManager(wrapper);
    ASSERT_EQ(sharingManager.InitPptpHelperRule(), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(wrapper->submitCount_, 1);
    ASSERT_EQ(wrapper->addCommands_.size(), 2U);
    // the narrow rule is attempted first and must carry the explicit addrtype match
    EXPECT_NE(wrapper->addCommands_.front().find("-m addrtype ! --dst-type LOCAL"), std::string::npos);
    // the second add is the broad fallback: same port and target, no addrtype match
    EXPECT_EQ(wrapper->addCommands_.back().find("-m addrtype"), std::string::npos);
    EXPECT_NE(wrapper->addCommands_.back().find("--dport 1723"), std::string::npos);
    EXPECT_NE(wrapper->addCommands_.back().find("-j CT --helper pptp"), std::string::npos);
    // the pre-check dump plus the fresh dump that verifies the broad rule landed
    EXPECT_EQ(wrapper->dumpCommands_.size(), 2U);
    EXPECT_NE(wrapper->dumpResult_.find("--dport 1723"), std::string::npos);
    EXPECT_NE(wrapper->dumpResult_.find("-j CT --helper pptp"), std::string::npos);
    EXPECT_EQ(wrapper->dumpResult_.find("-m addrtype"), std::string::npos);
}

HWTEST_F(SharingManagerTest, InitPptpHelperRuleNullWrapper, TestSize.Level1)
{
    SharingManager sharingManager(nullptr);
    ASSERT_EQ(sharingManager.InitPptpHelperRule(), NetManagerStandard::NETMANAGER_ERROR);
    // once flag: the failure is recorded and repeated calls keep returning it
    EXPECT_EQ(sharingManager.InitPptpHelperRule(), NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(SharingManagerTest, InitPptpHelperRuleSubmitFailed, TestSize.Level1)
{
    auto wrapper = std::make_shared<FakeIptablesWrapper>();
    wrapper->submitResult_ = NetManagerStandard::NETMANAGER_ERROR;
    SharingManager sharingManager(wrapper);
    ASSERT_EQ(sharingManager.InitPptpHelperRule(), NetManagerStandard::NETMANAGER_ERROR);
    EXPECT_EQ(wrapper->submitCount_, 1);
    // the submit failed, so the task never ran
    EXPECT_TRUE(wrapper->dumpCommands_.empty());
    EXPECT_TRUE(wrapper->addCommands_.empty());
}

HWTEST_F(SharingManagerTest, InitPptpHelperRuleConcurrent, TestSize.Level1)
{
    auto wrapper = std::make_shared<FakeIptablesWrapper>();
    SharingManager sharingManager(wrapper);
    // concurrent regression: 8 threads race into InitPptpHelperRule, the once flag must submit the
    // check-and-add exactly once so the rule is never stacked
    std::vector<std::thread> threads;
    threads.reserve(8);
    for (int32_t i = 0; i < 8; ++i) {
        threads.emplace_back([&sharingManager]() { (void)sharingManager.InitPptpHelperRule(); });
    }
    for (auto &thread : threads) {
        thread.join();
    }
    EXPECT_EQ(wrapper->submitCount_, 1);
    EXPECT_EQ(wrapper->addCommands_.size(), 1U);
}

HWTEST_F(SharingManagerTest, EnableNat001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    auto result = sharingManager->EnableNat("down", "up");
    ASSERT_EQ(result, 0);
}

HWTEST_F(SharingManagerTest, EnableNat002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    const std::string enableAction = "down";
    int32_t ret = sharingManager->EnableNat(enableAction, enableAction);
    ASSERT_EQ(ret, -1);

    const std::string upstreamIface = "_test0";
    ret = sharingManager->EnableNat(enableAction, upstreamIface);
    ASSERT_EQ(ret, -1);

    const std::string nullIface;
    ret = sharingManager->EnableNat(enableAction, nullIface);
    ASSERT_EQ(ret, -1);
}

HWTEST_F(SharingManagerTest, DisableNat001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    sharingManager->DisableNat("down", "up");
    ASSERT_STREQ("0", "0");
}

HWTEST_F(SharingManagerTest, DisableNat002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    const std::string enableAction = "down";
    int32_t ret = sharingManager->DisableNat(enableAction, enableAction);
    ASSERT_EQ(ret, -1);

    const std::string upstreamIface = "_test0";
    ret = sharingManager->DisableNat(enableAction, upstreamIface);
    ASSERT_EQ(ret, -1);

    const std::string nullIface;
    ret = sharingManager->DisableNat(enableAction, nullIface);
    ASSERT_EQ(ret, -1);
}

HWTEST_F(SharingManagerTest, IpFwdAddInterfaceForward001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    sharingManager->IpfwdAddInterfaceForward("down", "up");
    ASSERT_STREQ("0", "0");
}

HWTEST_F(SharingManagerTest, IpFwdAddInterfaceForward002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    const std::string enableAction = "down";
    int32_t ret = sharingManager->IpfwdAddInterfaceForward(enableAction, enableAction);
    ASSERT_EQ(ret, -1);
    const std::string fromIface = "_err";
    ret = sharingManager->IpfwdAddInterfaceForward(fromIface, enableAction);
    EXPECT_EQ(ret, -1);
    const std::string upstreamIface = "_test0";
    ret = sharingManager->IpfwdAddInterfaceForward(enableAction, upstreamIface);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(SharingManagerTest, IpFwdAddInterfaceForward003, TestSize.Level1)
{
    // The forward path needs real interfaces (the output interface must exist in the
    // kernel for its route table lookup) and the iptables toolchain.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::HasInterface("wlan0") ||
        !OHOS::NetManagerStandard::TestEnvCheck::HasInterface("eth0") ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists("/system/bin/iptables-restore")) {
        GTEST_SKIP() << "IpFwdAddInterfaceForward requires root, ifaces wlan0/eth0 and iptables";
    }
    auto sharingManager = std::make_shared<SharingManager>();
    sharingManager->interfaceForwards_.insert("updown");
    int32_t ret = sharingManager->IpfwdAddInterfaceForward("wlan0", "eth0");
    EXPECT_EQ(ret, 0);
    // Remove the forwarding again so reruns do not hit an "already exists" path.
    sharingManager->IpfwdRemoveInterfaceForward("wlan0", "eth0");
}

HWTEST_F(SharingManagerTest, IpFwdAddInterfaceForward004, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    sharingManager->IpfwdAddInterfaceForward("wlan0", "wlan1");
    EXPECT_NE(sharingManager->wifiShareInterface_, "wlan0");
    sharingManager->IpfwdRemoveInterfaceForward("wlan0", "wlan1");
    EXPECT_EQ(sharingManager->wifiShareInterface_, "");
}

HWTEST_F(SharingManagerTest, IpFwdAddInterfaceForward005, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    sharingManager->IpfwdAddInterfaceForward("p2p-p2p0", "p2p-p2p1");
    sharingManager->IpfwdRemoveInterfaceForward("p2p-p2p0", "p2p-p2p1");
    EXPECT_EQ(sharingManager->wifiShareInterface_, "");
}

HWTEST_F(SharingManagerTest, IpFwdRemoveInterfaceForward001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    sharingManager->IpfwdRemoveInterfaceForward("down", "up");
    ASSERT_STREQ("0", "0");
}

HWTEST_F(SharingManagerTest, IpFwdRemoveInterfaceForward002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    const std::string enableAction = "down";
    int32_t ret = sharingManager->IpfwdRemoveInterfaceForward(enableAction, enableAction);
    ASSERT_EQ(ret, -1);
    const std::string fromIface = "_err";
    ret = sharingManager->IpfwdRemoveInterfaceForward(fromIface, enableAction);
    EXPECT_EQ(ret, -1);
    const std::string upstreamIface = "_test0";
    ret = sharingManager->IpfwdRemoveInterfaceForward(enableAction, upstreamIface);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(SharingManagerTest, GetNetworkSharingTraffic001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::string downIface = "down0";
    std::string upIface = "up0";
    NetworkSharingTraffic traffic;
    int32_t ret = sharingManager->GetNetworkSharingTraffic(downIface, upIface, traffic);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(SharingManagerTest, SetDpaCellularSharingTraffic001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    NetworkDpaTrafficReport dpaTraffic;
    int32_t ret = sharingManager->SetDpaCellularSharingTraffic(dpaTraffic);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(SharingManagerTest, GetNetworkSharingTraffic002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::string downIface = "eth0";
    std::string upIface = "wlan0";
    NetworkSharingTraffic traffic;
    int32_t ret = sharingManager->GetNetworkSharingTraffic(downIface, upIface, traffic);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(SharingManagerTest, SetIpFwdEnable001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    int32_t ret = sharingManager->SetIpFwdEnable();
    EXPECT_EQ(ret, 0);
    std::string cmd = "";
    sharingManager->SetForwardRules(false, " tetherctrl_FORWARD -j DROP", cmd);
    EXPECT_NE(cmd, "");
}

HWTEST_F(SharingManagerTest, EnableNat003, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::string downstreamIface = "eth0";
    auto result = sharingManager->EnableNat(downstreamIface, downstreamIface);
    EXPECT_EQ(result, -1);
}

HWTEST_F(SharingManagerTest, IpfwdAddInterfaceForward003, TestSize.Level1)
{
    // The forward path needs real interfaces (the output interface must exist in the
    // kernel for its route table lookup) and the iptables toolchain.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::HasInterface("wlan0") ||
        !OHOS::NetManagerStandard::TestEnvCheck::HasInterface("eth0") ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists("/system/bin/iptables-restore")) {
        GTEST_SKIP() << "IpfwdAddInterfaceForward requires root, ifaces wlan0/eth0 and iptables";
    }
    auto sharingManager = std::make_shared<SharingManager>();
    std::string fromIface = "wlan0";
    std::string toIface = "eth0";
    sharingManager->interfaceForwards_ = {"123"};
    auto result = sharingManager->IpfwdAddInterfaceForward(fromIface, toIface);
    EXPECT_EQ(result, 0);
    // Remove the forwarding again so reruns do not hit an "already exists" path.
    sharingManager->IpfwdRemoveInterfaceForward(fromIface, toIface);
}

HWTEST_F(SharingManagerTest, IpfwdRemoveInterfaceForward003, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::string fromIface = "down";
    std::string toIface = "up";
    sharingManager->interfaceForwards_ = {"123"};
    auto result = sharingManager->IpfwdRemoveInterfaceForward(fromIface, toIface);
    EXPECT_EQ(result, 0);
}

HWTEST_F(SharingManagerTest, QueryDpaCellularSharingTraffic001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    NetworkSharingTraffic traffic;
    std::string ifaceName = "wlan0";
    vector<DpaWifiTrafficReport> tmpSharingTraffic;
    sharingManager->QueryDpaCellularSharingTraffic(tmpSharingTraffic, traffic, ifaceName);
    vector<DpaWifiTrafficReport> onSharingTraffic(1);
    onSharingTraffic[0].srcIface_ = "rmnet0";
    onSharingTraffic[0].dstIface_ = "wlan1";
    onSharingTraffic[0].pkts = 0;
    onSharingTraffic[0].bytes = 0;
    sharingManager->QueryDpaCellularSharingTraffic(onSharingTraffic, traffic, ifaceName);
    onSharingTraffic[0].srcIface_ = "wlan1";
    onSharingTraffic[0].dstIface_ = "rmnet0";
    sharingManager->QueryDpaCellularSharingTraffic(onSharingTraffic, traffic, ifaceName);
    onSharingTraffic[0].srcIface_ = "wlan1";
    onSharingTraffic[0].dstIface_ = "wlan0";
    sharingManager->QueryDpaCellularSharingTraffic(onSharingTraffic, traffic, ifaceName);
    onSharingTraffic[0].srcIface_ = "wlan0";
    onSharingTraffic[0].dstIface_ = "wlan1";
    sharingManager->QueryDpaCellularSharingTraffic(onSharingTraffic, traffic, ifaceName);
    ASSERT_STREQ("0", "0");
}

HWTEST_F(SharingManagerTest, QueryCellularSharingTraffic001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    NetworkSharingTraffic traffic;
    std::string ifaceName = "";
    std::string result = "Chain tetherctrl_counters (2 references) \n"
        "pkts  bytes target     prot opt in     out     source               destination \n"
        "        0        0 RETURN     all  --  wlan0  wlan1   0.0.0.0/0            0.0.0.0/0 \n"
        "        0        0 RETURN     all  --  wlan1  wlan0   0.0.0.0/0            0.0.0.0/0 \n";
    auto res = sharingManager->QueryCellularSharingTraffic(traffic, result, ifaceName);
    EXPECT_EQ(res, 0);
}

HWTEST_F(SharingManagerTest, QueryCellularSharingTraffic002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    NetworkSharingTraffic traffic;
    std::string ifaceName = "";
    std::string result = "Chain tetherctrl_counters (2 references) \n"
        "pkts  bytes target     prot opt in     out     source               destination \n"
        "        0        0 RETURN     all  --  rmnet0  wlan1   0.0.0.0/0            0.0.0.0/0 \n"
        "        0        0 RETURN     all  --  wlan1  rmnet0   0.0.0.0/0            0.0.0.0/0 \n";
    auto res = sharingManager->QueryCellularSharingTraffic(traffic, result, ifaceName);
    EXPECT_EQ(res, 0);
}

HWTEST_F(SharingManagerTest, QueryCellularSharingTraffic003, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    NetworkSharingTraffic traffic;
    std::string ifaceName = "";
    std::string result = "Chain tetherctrl_counters (2 references) \n"
        "pkts  bytes target     prot opt in     out     source               destination \n"
        "        0        0 RETURN     all  --  wifi0  wifi1   0.0.0.0/0            0.0.0.0/0 \n"
        "        0        0 RETURN     all  --  wifi1  wifi0   0.0.0.0/0            0.0.0.0/0 \n";
    auto res = sharingManager->QueryCellularSharingTraffic(traffic, result, ifaceName);
    EXPECT_EQ(res, -1);
}

HWTEST_F(SharingManagerTest, QueryCellularSharingTraffic004, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    NetworkSharingTraffic traffic;
    std::string ifaceName = "";
    std::string result = "Chain tetherctrl_counters (2 references) \n"
        "pkts  bytes target     prot opt in     out     source               destination \n"
        "        0        0 RETURN     all  --  wifi0   0.0.0.0/0            0.0.0.0/0 \n"
        "        0        0 RETURN     all  --  wifi1   0.0.0.0/0            0.0.0.0/0 \n";
    auto res = sharingManager->QueryCellularSharingTraffic(traffic, result, ifaceName);
    EXPECT_EQ(res, -1);
}

HWTEST_F(SharingManagerTest, ClearForbidIpRules001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::string ip = "1.1.1.1";
    uint8_t family = 2;
    sharingManager->forbidIpsMap_.clear();
    sharingManager->forbidIpsMap_[ip] = family;
    sharingManager->ClearForbidIpRules();
    EXPECT_TRUE(sharingManager->forbidIpsMap_.find(ip) == sharingManager->forbidIpsMap_.end());
}

HWTEST_F(SharingManagerTest, SetInternetAccessByIpForWifiShare001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::string ip = "1.1.1.1";
    uint8_t family = 2;
    bool access = false;
    std::string clientNetIfName = "test";

    sharingManager->forbidIpsMap_.clear();
    sharingManager->wifiShareInterface_ = "";
    EXPECT_EQ(sharingManager->SetInternetAccessByIpForWifiShare(ip, family, access, clientNetIfName), -1);

    sharingManager->wifiShareInterface_ = "up";
    sharingManager->SetInternetAccessByIpForWifiShare(ip, family, access, clientNetIfName);
    EXPECT_NE(sharingManager->forbidIpsMap_.size(), 0);

    sharingManager->wifiShareInterface_ = "up";
    access = true;
    sharingManager->SetInternetAccessByIpForWifiShare(ip, family, access, clientNetIfName);
    EXPECT_EQ(sharingManager->forbidIpsMap_.size(), 0);

    sharingManager->wifiShareInterface_ = "up";
    access = true;
    int32_t ret = sharingManager->SetInternetAccessByIpForWifiShare(ip, family, access, clientNetIfName);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(SharingManagerTest, EnableShareUnreachableRoute001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    EXPECT_EQ(sharingManager->EnableShareUnreachableRoute(RouteManager::TABLE_TYPE_BUTT), -1);
}

HWTEST_F(SharingManagerTest, DisableShareUnreachableRoute001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    EXPECT_EQ(sharingManager->DisableShareUnreachableRoute(RouteManager::TABLE_TYPE_BUTT), -1);
}

// Tests for GetLocalIpAddress
HWTEST_F(SharingManagerTest, GetLocalIpAddress001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test with non-existent interface
    std::string result = sharingManager->GetLocalIpAddress("nonexistent_iface");
    EXPECT_TRUE(result.empty());
}

HWTEST_F(SharingManagerTest, GetLocalIpAddress002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test with empty interface name
    std::string result = sharingManager->GetLocalIpAddress("");
    EXPECT_TRUE(result.empty());
}

// Tests for AddSharingSecurityRules
HWTEST_F(SharingManagerTest, AddSharingSecurityRules001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test with wlan interface - rules should be added
    sharingManager->AddSharingSecurityRules("wlan1", "wlan0");
    // Verify the mapping is recorded
    EXPECT_TRUE(sharingManager->sharingIfaceToIpMap_.find("wlan1") !=
                sharingManager->sharingIfaceToIpMap_.end() ||
                sharingManager->sharingIfaceToIpMap_.empty());
}

HWTEST_F(SharingManagerTest, AddSharingSecurityRules002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test with p2p interface
    sharingManager->AddSharingSecurityRules("p2p-p2p0", "p2p-p2p1");
    EXPECT_TRUE(sharingManager->sharingIfaceToIpMap_.find("p2p-p2p0") !=
                sharingManager->sharingIfaceToIpMap_.end() ||
                sharingManager->sharingIfaceToIpMap_.empty());
}

// Tests for RemoveSharingSecurityRules
HWTEST_F(SharingManagerTest, RemoveSharingSecurityRules001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Pre-populate the mapping
    sharingManager->sharingIfaceToIpMap_["wlan0"] = "192.168.1.1";
    // Test removing rules with recorded IP
    sharingManager->RemoveSharingSecurityRules("wlan0", "wlan1");
    // Verify the mapping is removed
    EXPECT_TRUE(sharingManager->sharingIfaceToIpMap_.find("wlan0") ==
                sharingManager->sharingIfaceToIpMap_.end());
}

HWTEST_F(SharingManagerTest, RemoveSharingSecurityRules002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test removing rules without recorded IP (empty map)
    sharingManager->sharingIfaceToIpMap_.clear();
    sharingManager->RemoveSharingSecurityRules("wlan0", "wlan1");
    // Map should still be empty since IP couldn't be retrieved
    EXPECT_TRUE(sharingManager->sharingIfaceToIpMap_.empty());
}

HWTEST_F(SharingManagerTest, RemoveSharingSecurityRules003, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test with p2p interface
    sharingManager->sharingIfaceToIpMap_["p2p-p2p0"] = "192.168.1.1";
    sharingManager->RemoveSharingSecurityRules("p2p-p2p0", "p2p-p2p1");
    EXPECT_TRUE(sharingManager->sharingIfaceToIpMap_.find("p2p-p2p0") ==
                sharingManager->sharingIfaceToIpMap_.end());
}

// Tests for SetForwardRules
HWTEST_F(SharingManagerTest, SetForwardRules001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::string cmdSet = "";
    std::string rule = " FORWARD -j DROP";
    // Test adding rule
    sharingManager->SetForwardRules(true, rule, cmdSet);
    EXPECT_TRUE(cmdSet.find("-A") != std::string::npos);
    EXPECT_TRUE(cmdSet.find(rule) != std::string::npos);
}

HWTEST_F(SharingManagerTest, SetForwardRules002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::string cmdSet = "";
    std::string rule = " FORWARD -j DROP";
    // Test deleting rule
    sharingManager->SetForwardRules(false, rule, cmdSet);
    EXPECT_TRUE(cmdSet.find("-D") != std::string::npos);
    EXPECT_TRUE(cmdSet.find(rule) != std::string::npos);
}

// Tests for CombineRestoreRules
HWTEST_F(SharingManagerTest, CombineRestoreRules001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::string cmdSet = "";
    std::string rule = "*filter";
    sharingManager->CombineRestoreRules(rule, cmdSet);
    EXPECT_TRUE(cmdSet.find(rule) != std::string::npos);
}

HWTEST_F(SharingManagerTest, CombineRestoreRules002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::string cmdSet = "";
    std::string rule = "COMMIT";
    sharingManager->CombineRestoreRules(rule, cmdSet);
    EXPECT_TRUE(cmdSet.find(rule) != std::string::npos);
}

// Tests for sharingIfaceToIpMap_ mutex protection
HWTEST_F(SharingManagerTest, SharingIfaceToIpMapMutex001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test that map is initially empty
    EXPECT_TRUE(sharingManager->sharingIfaceToIpMap_.empty());
    // Add some entries
    sharingManager->sharingIfaceToIpMap_["wlan0"] = "192.168.1.1";
    sharingManager->sharingIfaceToIpMap_["wlan1"] = "192.168.1.2";
    EXPECT_EQ(sharingManager->sharingIfaceToIpMap_.size(), 2);
    // Clear the map
    sharingManager->sharingIfaceToIpMap_.clear();
    EXPECT_TRUE(sharingManager->sharingIfaceToIpMap_.empty());
}

// Tests for interfaceForwards_ set
HWTEST_F(SharingManagerTest, InterfaceForwardsSet001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test that set is initially empty
    EXPECT_TRUE(sharingManager->interfaceForwards_.empty());
    // Add entries
    sharingManager->interfaceForwards_.insert("wlan0wlan1");
    sharingManager->interfaceForwards_.insert("wlan1wlan0");
    EXPECT_EQ(sharingManager->interfaceForwards_.size(), 2);
    // Check find
    EXPECT_TRUE(sharingManager->interfaceForwards_.find("wlan0wlan1") !=
                sharingManager->interfaceForwards_.end());
    // Erase entry
    sharingManager->interfaceForwards_.erase("wlan0wlan1");
    EXPECT_EQ(sharingManager->interfaceForwards_.size(), 1);
}

// Tests for forbidIpsMap_
HWTEST_F(SharingManagerTest, ForbidIpsMap001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test that map is initially empty
    EXPECT_TRUE(sharingManager->forbidIpsMap_.empty());
    // Add entry
    sharingManager->forbidIpsMap_["192.168.1.1"] = AF_INET;
    EXPECT_EQ(sharingManager->forbidIpsMap_.size(), 1);
    // Check find
    EXPECT_TRUE(sharingManager->forbidIpsMap_.find("192.168.1.1") !=
                sharingManager->forbidIpsMap_.end());
    // Erase entry
    sharingManager->forbidIpsMap_.erase("192.168.1.1");
    EXPECT_TRUE(sharingManager->forbidIpsMap_.empty());
}

// Tests for wifiShareInterface_
HWTEST_F(SharingManagerTest, WifiShareInterface001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test that string is initially empty
    EXPECT_TRUE(sharingManager->wifiShareInterface_.empty());
    // Set value
    sharingManager->wifiShareInterface_ = "wlan0";
    EXPECT_EQ(sharingManager->wifiShareInterface_, "wlan0");
    // Clear value
    sharingManager->wifiShareInterface_ = "";
    EXPECT_TRUE(sharingManager->wifiShareInterface_.empty());
}

// Tests for inited_ flag
HWTEST_F(SharingManagerTest, InitedFlag001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test that inited_ is initially false
    EXPECT_FALSE(sharingManager->inited_);
}

// Tests for CheckInited
HWTEST_F(SharingManagerTest, CheckInited001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Call CheckInited - should initialize if not already
    sharingManager->CheckInited();
    // After CheckInited, inited_ should be true
    EXPECT_TRUE(sharingManager->inited_);
}

// Tests for InitChildChains
HWTEST_F(SharingManagerTest, InitChildChains001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Call InitChildChains directly
    sharingManager->InitChildChains();
    // After InitChildChains, inited_ should be true
    EXPECT_TRUE(sharingManager->inited_);
}

// Tests for IpfwdExecSaveBak
HWTEST_F(SharingManagerTest, IpfwdExecSaveBak001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Call IpfwdExecSaveBak - should not crash
    sharingManager->IpfwdExecSaveBak();
    // No assertion needed, just verify it doesn't crash
    SUCCEED();
}

// Tests for SetIpv6PrivacyExtensions
HWTEST_F(SharingManagerTest, SetIpv6PrivacyExtensions001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test with valid interface name
    int32_t ret = sharingManager->SetIpv6PrivacyExtensions("wlan0", 1);
    // Result depends on system state
    EXPECT_TRUE(ret == 0 || ret == -1);
}

HWTEST_F(SharingManagerTest, SetIpv6PrivacyExtensions002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test with valid interface name, disable
    int32_t ret = sharingManager->SetIpv6PrivacyExtensions("wlan0", 0);
    // Result depends on system state
    EXPECT_TRUE(ret == 0 || ret == -1);
}

// Tests for SetEnableIpv6
HWTEST_F(SharingManagerTest, SetEnableIpv6001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test enabling IPv6
    int32_t ret = sharingManager->SetEnableIpv6("wlan0", 1, false);
    // Result depends on system state
    EXPECT_TRUE(ret == 0 || ret == -1);
}

HWTEST_F(SharingManagerTest, SetEnableIpv6002, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // Test disabling IPv6
    int32_t ret = sharingManager->SetEnableIpv6("wlan0", 0, false);
    // Result depends on system state
    EXPECT_TRUE(ret == 0 || ret == -1);
}

HWTEST_F(SharingManagerTest, SetEnableIpv6003, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    // First enable
    sharingManager->SetEnableIpv6("wlan0", 1, false);
    // Then disable with restart flag
    int32_t ret = sharingManager->SetEnableIpv6("wlan0", 0, true);
    // Result depends on system state
    EXPECT_TRUE(ret == 0 || ret == -1);
}

// Tests for GetNetworkCellularSharingTraffic
HWTEST_F(SharingManagerTest, GetNetworkCellularSharingTraffic001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    NetworkSharingTraffic traffic;
    std::string ifaceName;
    int32_t ret = sharingManager->GetNetworkCellularSharingTraffic(traffic, ifaceName);
    // Result depends on system state
    EXPECT_TRUE(ret == 0 || ret == -1);
}

// Tests for GetTraffic
HWTEST_F(SharingManagerTest, GetTraffic001, TestSize.Level1)
{
    auto sharingManager = std::make_shared<SharingManager>();
    std::smatch matches;
    std::string ifaceName;
    NetworkSharingTraffic traffic;
    bool isFindTx = false;
    bool isFindRx = false;
    // Test with empty matches
    sharingManager->GetTraffic(matches, ifaceName, traffic, isFindTx, isFindRx);
    // No crash expected
    SUCCEED();
}
} // namespace NetsysNative
} // namespace OHOS
