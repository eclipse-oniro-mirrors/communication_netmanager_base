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

#include <thread>

#include <gtest/gtest.h>

#ifdef GTEST_API_
#define private public
#define protected public
#endif

#include "net_policy_firewall.h"
#include "net_policy_rule.h"
#include "net_policy_service.h"
#include "net_policy_traffic.h"
#include "system_ability_definition.h"
#include "netmanager_base_test_security.h"
#include "net_policy_callback_proxy.h"
#include "net_policy_listener.h"
#include "common_event_manager.h"
#include "common_event_support.h"
#include "ipc_skeleton.h"
#include "want.h"

namespace OHOS {
namespace NetManagerStandard {
using namespace testing::ext;
namespace {
constexpr uint32_t TEST_UID = 1;
}

class UtNetPolicyService : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
    static inline std::shared_ptr<NetPolicyService> instance_ = nullptr;
};

void UtNetPolicyService::SetUpTestCase()
{
    instance_ = DelayedSingleton<NetPolicyService>::GetInstance();
    instance_->netPolicyRule_ = std::make_shared<NetPolicyRule>();
    instance_->netPolicyFirewall_ = std::make_shared<NetPolicyFirewall>();
    instance_->netPolicyTraffic_ = std::make_shared<NetPolicyTraffic>();
}

void UtNetPolicyService::TearDownTestCase() {}

void UtNetPolicyService::SetUp() {}

void UtNetPolicyService::TearDown() {}

HWTEST_F(UtNetPolicyService, OnStart001, TestSize.Level1)
{
    instance_->OnStart();
    EXPECT_EQ(instance_->state_, instance_->ServiceRunningState::STATE_STOPPED);
}

HWTEST_F(UtNetPolicyService, FactoryResetPolicies001, TestSize.Level1)
{
    auto ret = instance_->FactoryResetPolicies();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(UtNetPolicyService, RegisterFactoryResetCallback001, TestSize.Level1)
{
    instance_->RegisterFactoryResetCallback();
    instance_->UpdateNetAccessPolicyToMapFromDB();
    EXPECT_NE(instance_->netFactoryResetCallback_, nullptr);
}

HWTEST_F(UtNetPolicyService, NotifyNetAccessPolicyDiag001, TestSize.Level1)
{
    uint32_t uid = 10000;
    auto ret = instance_->NotifyNetAccessPolicyDiag(uid);
    EXPECT_TRUE(ret == NETMANAGER_SUCCESS || ret == NETMANAGER_ERR_IPC_CONNECT_STUB_FAIL);
}

HWTEST_F(UtNetPolicyService, NotifyNetAccessPolicyDiag002, TestSize.Level1)
{
    instance_->netPolicyRule_ = nullptr;
    auto ret = instance_->SetPolicyByUid(0, 0);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    uint32_t policy = 0;
    ret = instance_->GetPolicyByUid(0, policy);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    std::vector<uint32_t> uids;
    ret = instance_->GetUidsByPolicy(0, uids);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(UtNetPolicyService, NotifyNetAccessPolicyDiag003, TestSize.Level1)
{
    instance_->netPolicyRule_ = std::make_shared<NetPolicyRule>();
    std::string ifaceName = "faces";
    bool isAllowed = true;
    std::vector<std::string> newMeteredIfaces;
    newMeteredIfaces.push_back("faces");
    instance_->netPolicyTraffic_->UpdateMeteredIfaces(newMeteredIfaces);
    auto ret = instance_->IsUidNetAllowed(0, ifaceName, isAllowed);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(UtNetPolicyService, NotifyNetAccessPolicyDiag004, TestSize.Level1)
{
    auto ret = instance_->RegisterNetPolicyCallback(NULL);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    sptr<IRemoteObject> impl = new (std::nothrow) IPCObjectStub();
    sptr<NetPolicyCallbackProxy> callback = new (std::nothrow) NetPolicyCallbackProxy(impl);
    ret = instance_->RegisterNetPolicyCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    instance_->netPolicyCallback_ = std::make_shared<NetPolicyCallback>();
    ret = instance_->RegisterNetPolicyCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(UtNetPolicyService, NotifyNetAccessPolicyDiag005, TestSize.Level1)
{
    sptr<IRemoteObject> impl = new (std::nothrow) IPCObjectStub();
    sptr<NetPolicyCallbackProxy> callback = new (std::nothrow) NetPolicyCallbackProxy(impl);
    auto ret = instance_->UnregisterNetPolicyCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    instance_->netPolicyCallback_ = nullptr;
    ret = instance_->UnregisterNetPolicyCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    instance_->netPolicyCallback_ = std::make_shared<NetPolicyCallback>();
    ret = instance_->UnregisterNetPolicyCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(UtNetPolicyService, NotifyNetAccessPolicyDiag006, TestSize.Level1)
{
    instance_->netPolicyTraffic_ = nullptr;
    std::vector<NetQuotaPolicy> quotaPolicies;
    auto ret = instance_->SetNetQuotaPolicies(quotaPolicies);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    ret = instance_->GetNetQuotaPolicies(quotaPolicies);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
    instance_->netPolicyFirewall_ = nullptr;
    std::string simId;
    ret = instance_->ResetPolicies(simId);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(UtNetPolicyService, NotifyNetAccessPolicyDiag007, TestSize.Level1)
{
    instance_->netPolicyRule_ = nullptr;
    auto ret = instance_->SetBackgroundPolicy(true);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
    bool backgroundPolicy = true;
    ret = instance_->GetBackgroundPolicy(backgroundPolicy);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
    uint32_t backgroundPolicyOfUid = 0;
    ret = instance_->GetBackgroundPolicyByUid(0, backgroundPolicyOfUid);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
    std::vector<uint32_t> uids;
    instance_->netPolicyFirewall_ = nullptr;
    ret = instance_->SetDeviceIdleTrustlist(uids, true);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
    instance_->netPolicyFirewall_ = std::make_shared<NetPolicyFirewall>();
    instance_->netPolicyFirewall_->Init();
    // SetDeviceIdleTrustlist checks the device idle allowed list, so the oversize
    // precondition must be built on deviceIdleAllowedList_ (not powerSaveAllowedList_).
    for (int i = 0; i <= 1001; i++) {
        instance_->netPolicyFirewall_->deviceIdleAllowedList_.insert(i);
    }
    
    ret = instance_->SetDeviceIdleTrustlist(uids, true);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
    instance_->netPolicyTraffic_ = nullptr;
    std::string message;
    ret = instance_->GetDumpMessage(message);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(UtNetPolicyService, NotifyNetAccessPolicyDiag008, TestSize.Level1)
{
    instance_->netPolicyRule_ = nullptr;
    instance_->netPolicyFirewall_ = nullptr;
    instance_->netPolicyTraffic_ = nullptr;
    auto ret = instance_->FactoryResetPolicies();
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    instance_->netPolicyRule_ = nullptr;
    std::vector<std::string> ifaceNames;
    ret = instance_->SetNicTrafficAllowed(ifaceNames, true);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    instance_->netPolicyRule_ = nullptr;
    ret = instance_->DeleteNetworkAccessPolicy(0);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
    instance_->netPolicyRule_ = nullptr;
    NetworkAccessPolicy policy;
    ret = instance_->SetNetworkAccessPolicy(0, policy, true);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(UtNetPolicyService, NotifyNetAccessPolicyDiag009, TestSize.Level1)
{
    std::shared_ptr<NetPolicyService> netPolicy = std::make_shared<NetPolicyService>();
    instance_->netFactoryResetCallback_ = new NetPolicyService::FactoryResetCallBack(netPolicy);
    instance_->RegisterFactoryResetCallback();
    EXPECT_EQ(NetManagerCenter::GetInstance().connService_, nullptr);
    
    instance_->netPolicyRule_ = nullptr;
    AccessPolicyParameter parameter = {true, 0, 0};
    AccessPolicySave policys;
    auto ret = instance_->GetNetworkAccessPolicy(parameter, policys);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(UtNetPolicyService, OnStart002, TestSize.Level1)
{
    instance_->state_ = NetPolicyService::ServiceRunningState::STATE_RUNNING;
    instance_->OnStart();
    EXPECT_NE(instance_->state_, instance_->ServiceRunningState::STATE_STOPPED);
}

HWTEST_F(UtNetPolicyService, OnAddSystemAbility002, TestSize.Level1)
{
    int32_t systemAbilityId = COMM_NET_CONN_MANAGER_SYS_ABILITY_ID;
    std::string deviceId = "";
    instance_->OnAddSystemAbility(systemAbilityId, deviceId);
    EXPECT_EQ(instance_->hasSARemoved_, false);
}

HWTEST_F(UtNetPolicyService, OnNetSysRestart001, TestSize.Level1)
{
    instance_->netPolicyRule_ = std::make_shared<NetPolicyRule>();
    instance_->OnNetSysRestart();
    EXPECT_NE(instance_->netPolicyRule_, nullptr);
}

HWTEST_F(UtNetPolicyService, OverwriteNetAccessPolicyToDBFromConfig001, TestSize.Level1)
{
    instance_->OverwriteNetAccessPolicyToDBFromConfig();
    EXPECT_EQ(instance_->hasSARemoved_, false);
}

HWTEST_F(UtNetPolicyService, GetActivatedOsAccountId001, TestSize.Level1)
{
    int32_t userId = 0;
    instance_->GetActivatedOsAccountId(userId);
    EXPECT_NE(userId, 0);
}

HWTEST_F(UtNetPolicyService, UpdateNetAccessPolicyToMapFromDB001, TestSize.Level1)
{
    instance_->netPolicyRule_ = nullptr;
    instance_->UpdateNetAccessPolicyToMapFromDB();
    EXPECT_EQ(instance_->netPolicyRule_, nullptr);
}

HWTEST_F(UtNetPolicyService, ResetNetAccessPolicy001, TestSize.Level1)
{
    instance_->ResetNetAccessPolicy();
    EXPECT_EQ(instance_->netPolicyRule_, nullptr);
}

HWTEST_F(UtNetPolicyService, SetBrokerUidAccessPolicyMap001, TestSize.Level1)
{
    std::optional<uint32_t> uid = 123;
    instance_->SetBrokerUidAccessPolicyMap(uid);
    EXPECT_EQ(instance_->hasSARemoved_, false);
}

HWTEST_F(UtNetPolicyService, DelBrokerUidAccessPolicyMap001, TestSize.Level1)
{
    uint32_t uid = 123;
    instance_->DelBrokerUidAccessPolicyMap(uid);
    EXPECT_EQ(instance_->hasSARemoved_, false);
}

HWTEST_F(UtNetPolicyService, GetSampleBundleInfosForActiveUser001, TestSize.Level1)
{
    instance_->GetSampleBundleInfosForActiveUser();
    EXPECT_EQ(instance_->hasSARemoved_, false);
}

HWTEST_F(UtNetPolicyService, IsUidNetAllowed001, TestSize.Level1)
{
    instance_->netPolicyTraffic_ = nullptr;
    std::string ifaceName = "faces";
    bool isAllowed = true;
    auto ret = instance_->IsUidNetAllowed(0, ifaceName, isAllowed);
    EXPECT_EQ(ret, 0);
}

HWTEST_F(UtNetPolicyService, OnAddSystemAbility003, TestSize.Level1)
{
    int32_t systemAbilityId = BUNDLE_MGR_SERVICE_SYS_ABILITY_ID;
    std::string deviceId = "";
    instance_->OnAddSystemAbility(systemAbilityId, deviceId);
    EXPECT_EQ(instance_->hasSARemoved_, false);
}

HWTEST_F(UtNetPolicyService, OnAddSystemAbility004, TestSize.Level1)
{
    int32_t systemAbilityId = COMMON_EVENT_SERVICE_ID;
    std::string deviceId = "";
    instance_->OnAddSystemAbility(systemAbilityId, deviceId);
    EXPECT_EQ(instance_->hasSARemoved_, false);
}

HWTEST_F(UtNetPolicyService, OnNetSysRestart002, TestSize.Level1)
{
    instance_->netPolicyRule_ = nullptr;
    instance_->OnNetSysRestart();
    EXPECT_EQ(instance_->netPolicyRule_, nullptr);
}

HWTEST_F(UtNetPolicyService, OnReceiveEvent001, TestSize.Level1)
{
    std::shared_ptr<NetPolicyService> policyPtr = std::make_shared<NetPolicyService>();
    EventFwk::MatchingSkills matchingSkills;
    matchingSkills.AddEvent(EventFwk::CommonEventSupport::COMMON_EVENT_PACKAGE_REMOVED);
    matchingSkills.AddEvent(EventFwk::CommonEventSupport::COMMON_EVENT_PACKAGE_ADDED);
    matchingSkills.AddEvent(COMMON_EVENT_STATUS_CHANGED);
    EventFwk::CommonEventSubscribeInfo subscribeInfo(matchingSkills);
    subscribeInfo.SetPriority(1);
    std::shared_ptr<NetPolicyListener> subscriber = std::make_shared<NetPolicyListener>(
        subscribeInfo, std::static_pointer_cast<NetPolicyService>(policyPtr));
    EventFwk::CommonEventManager::SubscribeCommonEvent(subscriber);
 
    EventFwk::Want want;
    want.SetAction(EventFwk::CommonEventSupport::COMMON_EVENT_PACKAGE_REMOVED);
    EventFwk::CommonEventData data;
    data.SetWant(want);
    subscriber->OnReceiveEvent(data);
 
    EventFwk::Want want2;
    want.SetAction(EventFwk::CommonEventSupport::COMMON_EVENT_PACKAGE_ADDED);
    EventFwk::CommonEventData data2;
    data2.SetWant(want2);
    subscriber->OnReceiveEvent(data2);
 
    EventFwk::Want want3;
    want.SetAction(COMMON_EVENT_STATUS_CHANGED);
    EventFwk::CommonEventData data3;
    data3.SetWant(want3);
    subscriber->OnReceiveEvent(data3);
 
    EXPECT_NE(subscriber, nullptr);
}

HWTEST_F(UtNetPolicyService, OnReceiveEvent002, TestSize.Level1)
{
    std::shared_ptr<NetPolicyService> policyPtr = std::make_shared<NetPolicyService>();
    EventFwk::MatchingSkills matchingSkills;
    EventFwk::CommonEventSubscribeInfo subscribeInfo(matchingSkills);
    subscribeInfo.SetPriority(1);
    std::shared_ptr<NetPolicyListener> subscriber = std::make_shared<NetPolicyListener>(
        subscribeInfo, std::static_pointer_cast<NetPolicyService>(policyPtr));
    EventFwk::CommonEventManager::SubscribeCommonEvent(subscriber);
    EventFwk::Want want;
    want.SetAction(EventFwk::CommonEventSupport::COMMON_EVENT_RESTORE_START);
    std::string bundleName = "test";
    want.SetBundle(bundleName);
    want.SetParam("bundleName", bundleName);
    EventFwk::CommonEventData data;
    data.SetWant(want);
    subscriber->OnReceiveEvent(data);
    EXPECT_NE(subscriber, nullptr);
}

HWTEST_F(UtNetPolicyService, GetSelfNetworkAccessPolicy001, TestSize.Level1)
{
    NetAccessPolicy policy;
    auto ret = instance_->GetSelfNetworkAccessPolicy(policy);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(policy.allowWiFi);
    EXPECT_TRUE(policy.allowCellular);
}

HWTEST_F(UtNetPolicyService, GetSelfNetworkAccessPolicy002, TestSize.Level1)
{
    instance_->netPolicyRule_ = nullptr;
    NetAccessPolicy policy;
    auto ret = instance_->GetSelfNetworkAccessPolicy(policy);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    instance_->netPolicyRule_ = std::make_shared<NetPolicyRule>();
}

HWTEST_F(UtNetPolicyService, GetSelfNetworkAccessPolicy003, TestSize.Level1)
{
    NetAccessPolicy policy;
    policy.allowWiFi = false;
    policy.allowCellular = false;
    auto ret = instance_->GetSelfNetworkAccessPolicy(policy);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(UtNetPolicyService, ReportFirewallPolicyChange001, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = std::make_shared<NetPolicyRule>();
    policyService.netPolicyFirewall_ = std::make_shared<NetPolicyFirewall>();
    policyService.netPolicyTraffic_ = std::make_shared<NetPolicyTraffic>();
    std::string testFnc = "testFnc";
    std::shared_ptr<FirewallRule> testFireWall;
    policyService.netPolicyFirewall_->ReportFirewallPolicyChange(testFnc, 2, true, testFireWall);
    NetAccessPolicy policy;
    policy.allowWiFi = false;
    policy.allowCellular = false;
    auto ret = policyService.GetSelfNetworkAccessPolicy(policy);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}
namespace {
constexpr uint32_t APP_POLICY_UID_NO_RECORD = 2140000001;
constexpr uint32_t APP_POLICY_UID_MERGE = 2140000002;
constexpr uint32_t APP_POLICY_UID_SET_MERGE = 2140000003;
constexpr uint32_t APP_POLICY_UID_CONCURRENT = 2140000004;
constexpr int32_t APP_POLICY_FAKE_PID_FIRST = 81001;
constexpr int32_t APP_POLICY_FAKE_PID_SECOND = 81002;

void SeedAppPolicy(NetPolicyService &service, uint32_t uid, bool allowWifi, bool allowCellular)
{
    NetPolicyService::AppPolicyEntry entry;
    entry.policy.allowWiFi = allowWifi;
    entry.policy.allowCellular = allowCellular;
    service.appPolicyMap_[uid] = entry;
}
} // namespace

/**
 * @tc.number: NetPolicyService_SetAppNetAccessPolicy_TokenNull
 * @tc.name: SetAppNetAccessPolicy001
 * @tc.desc: Test SetAppNetAccessPolicy with null token, returns NETMANAGER_ERR_LOCAL_PTR_NULL.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_SetAppNetAccessPolicy_TokenNull, TestSize.Level1)
{
    auto instance = DelayedSingleton<NetPolicyService>::GetInstance();
    NetAccessPolicy policy;
    EXPECT_EQ(instance->SetAppNetAccessPolicy(policy, nullptr), NETMANAGER_ERR_LOCAL_PTR_NULL);
}

/**
 * @tc.number: NetPolicyService_SetAppNetAccessPolicy_CreateRecipient
 * @tc.name: SetAppNetAccessPolicy002
 * @tc.desc: Test SetAppNetAccessPolicy creates death recipient, stores policy and registers token.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_SetAppNetAccessPolicy_CreateRecipient, TestSize.Level1)
{
    auto instance = DelayedSingleton<NetPolicyService>::GetInstance();
    ASSERT_NE(instance->netPolicyRule_, nullptr);
    instance->appPolicyMap_.clear();
    instance->appDeathRecipient_ = nullptr;

    uint32_t callingUid = static_cast<uint32_t>(IPCSkeleton::GetCallingUid());
    int32_t callingPid = IPCSkeleton::GetCallingPid();
    NetAccessPolicy policy;
    policy.allowWiFi = false;
    policy.allowCellular = false;
    sptr<IRemoteObject> token = new (std::nothrow) IPCObjectStub();
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(instance->SetAppNetAccessPolicy(policy, token), NETMANAGER_SUCCESS);

    EXPECT_NE(instance->appDeathRecipient_, nullptr);
    EXPECT_TRUE(instance->HasAppPolicy(callingUid));
    ASSERT_EQ(instance->appPolicyMap_.count(callingUid), 1u);
    const auto &entry = instance->appPolicyMap_[callingUid];
    EXPECT_FALSE(entry.policy.allowWiFi);
    EXPECT_FALSE(entry.policy.allowCellular);
    ASSERT_EQ(entry.tokens.count(callingPid), 1u);
    EXPECT_EQ(entry.tokens.at(callingPid).GetRefPtr(), token.GetRefPtr());

    instance->appPolicyMap_.clear();
}

/**
 * @tc.number: NetPolicyService_SetAppNetAccessPolicy_ReplaceToken
 * @tc.name: SetAppNetAccessPolicy003
 * @tc.desc: Test SetAppNetAccessPolicy replaces the token when the same pid registers a different token.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_SetAppNetAccessPolicy_ReplaceToken, TestSize.Level1)
{
    auto instance = DelayedSingleton<NetPolicyService>::GetInstance();
    ASSERT_NE(instance->netPolicyRule_, nullptr);
    instance->appPolicyMap_.clear();

    int32_t callingPid = IPCSkeleton::GetCallingPid();
    uint32_t callingUid = static_cast<uint32_t>(IPCSkeleton::GetCallingUid());
    SeedAppPolicy(*instance, callingUid, true, false);
    sptr<IRemoteObject> oldToken = new (std::nothrow) IPCObjectStub();
    ASSERT_NE(oldToken, nullptr);
    instance->appPolicyMap_[callingUid].tokens[callingPid] = oldToken;

    NetAccessPolicy policy;
    sptr<IRemoteObject> newToken = new (std::nothrow) IPCObjectStub();
    ASSERT_NE(newToken, nullptr);
    EXPECT_EQ(instance->SetAppNetAccessPolicy(policy, newToken), NETMANAGER_SUCCESS);
    ASSERT_EQ(instance->appPolicyMap_.count(callingUid), 1u);
    const auto &entry = instance->appPolicyMap_[callingUid];
    ASSERT_EQ(entry.tokens.count(callingPid), 1u);
    EXPECT_EQ(entry.tokens.at(callingPid).GetRefPtr(), newToken.GetRefPtr());

    instance->appPolicyMap_.clear();
}

/**
 * @tc.number: NetPolicyService_SetAppNetAccessPolicy_MergeFail
 * @tc.name: SetAppNetAccessPolicy004
 * @tc.desc: Test SetAppNetAccessPolicy returns error when MergeAndEnforce fails.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_SetAppNetAccessPolicy_MergeFail, TestSize.Level1)
{
    auto instance = DelayedSingleton<NetPolicyService>::GetInstance();
    std::shared_ptr<NetPolicyRule> savedRule = instance->netPolicyRule_;
    instance->appPolicyMap_.clear();
    instance->netPolicyRule_ = nullptr;

    NetAccessPolicy policy;
    sptr<IRemoteObject> token = new (std::nothrow) IPCObjectStub();
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(instance->SetAppNetAccessPolicy(policy, token), NETMANAGER_ERR_LOCAL_PTR_NULL);

    instance->netPolicyRule_ = savedRule;
    instance->appPolicyMap_.clear();
}

/**
 * @tc.number: NetPolicyService_GetAppNetAccessPolicy_AppPolicyMerged
 * @tc.name: GetAppNetAccessPolicy001
 * @tc.desc: Test GetAppNetAccessPolicy merges the in-memory app policy, deny wins after AND.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_GetAppNetAccessPolicy_AppPolicyMerged, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = std::make_shared<NetPolicyRule>();
    policyService.appPolicyMap_.clear();
    uint32_t callingUid = static_cast<uint32_t>(IPCSkeleton::GetCallingUid());
    SeedAppPolicy(policyService, callingUid, false, false);

    NetAccessPolicy policy;
    EXPECT_EQ(policyService.GetAppNetAccessPolicy(policy), NETMANAGER_SUCCESS);
    EXPECT_FALSE(policy.allowWiFi);
    EXPECT_FALSE(policy.allowCellular);
}

/**
 * @tc.number: NetPolicyService_GetAppNetAccessPolicy_UserPolicyFromDb
 * @tc.name: GetAppNetAccessPolicy002
 * @tc.desc: Test GetAppNetAccessPolicy takes effect from the user policy stored in the rdb when no app policy.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_GetAppNetAccessPolicy_UserPolicyFromDb, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = std::make_shared<NetPolicyRule>();
    policyService.appPolicyMap_.clear();
    uint32_t callingUid = static_cast<uint32_t>(IPCSkeleton::GetCallingUid());
    NetAccessPolicyData data = {static_cast<int32_t>(callingUid), 1, 0, 1};
    NetAccessPolicyRDB netAccessPolicyRdb;
    ASSERT_EQ(netAccessPolicyRdb.InsertData(data), NETMANAGER_SUCCESS);

    NetAccessPolicy policy;
    EXPECT_EQ(policyService.GetAppNetAccessPolicy(policy), NETMANAGER_SUCCESS);
    EXPECT_TRUE(policy.allowWiFi);
    EXPECT_FALSE(policy.allowCellular);

    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(callingUid));
}

/**
 * @tc.number: NetPolicyService_OnAppTokenDied_PromoteFail
 * @tc.name: OnAppTokenDied001
 * @tc.desc: Test OnAppTokenDied with null weak ref returns early and keeps the map unchanged.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_OnAppTokenDied_PromoteFail, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = std::make_shared<NetPolicyRule>();
    sptr<IRemoteObject> token = new (std::nothrow) IPCObjectStub();
    ASSERT_NE(token, nullptr);
    SeedAppPolicy(policyService, APP_POLICY_UID_MERGE, false, false);
    policyService.appPolicyMap_[APP_POLICY_UID_MERGE].tokens[APP_POLICY_FAKE_PID_FIRST] = token;

    wptr<IRemoteObject> died;
    policyService.OnAppTokenDied(died);
    EXPECT_EQ(policyService.appPolicyMap_.count(APP_POLICY_UID_MERGE), 1u);
}

/**
 * @tc.number: NetPolicyService_OnAppTokenDied_LastTokenRemoved
 * @tc.name: OnAppTokenDied002
 * @tc.desc: Test OnAppTokenDied removes the app policy entry when the last token dies.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_OnAppTokenDied_LastTokenRemoved, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = std::make_shared<NetPolicyRule>();
    sptr<IRemoteObject> token = new (std::nothrow) IPCObjectStub();
    ASSERT_NE(token, nullptr);
    NetAccessPolicyRDB netAccessPolicyRdb;
    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(APP_POLICY_UID_MERGE));
    SeedAppPolicy(policyService, APP_POLICY_UID_MERGE, false, false);
    policyService.appPolicyMap_[APP_POLICY_UID_MERGE].tokens[APP_POLICY_FAKE_PID_FIRST] = token;

    wptr<IRemoteObject> died(token);
    policyService.OnAppTokenDied(died);
    EXPECT_EQ(policyService.appPolicyMap_.count(APP_POLICY_UID_MERGE), 0u);
}

/**
 * @tc.number: NetPolicyService_OnAppTokenDied_RemainingTokenKept
 * @tc.name: OnAppTokenDied003
 * @tc.desc: Test OnAppTokenDied keeps the app policy entry while other tokens of the uid are alive.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_OnAppTokenDied_RemainingTokenKept, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = std::make_shared<NetPolicyRule>();
    sptr<IRemoteObject> firstToken = new (std::nothrow) IPCObjectStub();
    sptr<IRemoteObject> secondToken = new (std::nothrow) IPCObjectStub();
    ASSERT_NE(firstToken, nullptr);
    ASSERT_NE(secondToken, nullptr);
    NetAccessPolicyRDB netAccessPolicyRdb;
    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(APP_POLICY_UID_MERGE));
    SeedAppPolicy(policyService, APP_POLICY_UID_MERGE, false, false);
    policyService.appPolicyMap_[APP_POLICY_UID_MERGE].tokens[APP_POLICY_FAKE_PID_FIRST] = firstToken;
    policyService.appPolicyMap_[APP_POLICY_UID_MERGE].tokens[APP_POLICY_FAKE_PID_SECOND] = secondToken;

    wptr<IRemoteObject> died(secondToken);
    policyService.OnAppTokenDied(died);
    ASSERT_EQ(policyService.appPolicyMap_.count(APP_POLICY_UID_MERGE), 1u);
    const auto &entry = policyService.appPolicyMap_[APP_POLICY_UID_MERGE];
    EXPECT_EQ(entry.tokens.count(APP_POLICY_FAKE_PID_SECOND), 0u);
    EXPECT_EQ(entry.tokens.count(APP_POLICY_FAKE_PID_FIRST), 1u);
}

/**
 * @tc.number: NetPolicyService_OnAppTokenDied_NotFound
 * @tc.name: OnAppTokenDied004
 * @tc.desc: Test OnAppTokenDied keeps everything unchanged when the died object is not registered.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_OnAppTokenDied_NotFound, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = std::make_shared<NetPolicyRule>();
    sptr<IRemoteObject> registeredToken = new (std::nothrow) IPCObjectStub();
    sptr<IRemoteObject> unknownToken = new (std::nothrow) IPCObjectStub();
    ASSERT_NE(registeredToken, nullptr);
    ASSERT_NE(unknownToken, nullptr);
    SeedAppPolicy(policyService, APP_POLICY_UID_MERGE, false, false);
    policyService.appPolicyMap_[APP_POLICY_UID_MERGE].tokens[APP_POLICY_FAKE_PID_FIRST] = registeredToken;

    wptr<IRemoteObject> died(unknownToken);
    policyService.OnAppTokenDied(died);
    ASSERT_EQ(policyService.appPolicyMap_.count(APP_POLICY_UID_MERGE), 1u);
    EXPECT_EQ(policyService.appPolicyMap_[APP_POLICY_UID_MERGE].tokens.count(APP_POLICY_FAKE_PID_FIRST), 1u);
}

/**
 * @tc.number: NetPolicyService_MergeAndEnforce_RuleNull
 * @tc.name: MergeAndEnforce001
 * @tc.desc: Test MergeAndEnforce returns NETMANAGER_ERR_LOCAL_PTR_NULL when the rule is null.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_MergeAndEnforce_RuleNull, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = nullptr;
    EXPECT_EQ(policyService.MergeAndEnforce(APP_POLICY_UID_NO_RECORD), NETMANAGER_ERR_LOCAL_PTR_NULL);
}

/**
 * @tc.number: NetPolicyService_MergeAndEnforce_DeleteBranch
 * @tc.name: MergeAndEnforce002
 * @tc.desc: Test MergeAndEnforce deletes the netsys entry when neither app policy nor user record exists.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_MergeAndEnforce_DeleteBranch, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = std::make_shared<NetPolicyRule>();
    NetAccessPolicyRDB netAccessPolicyRdb;
    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(APP_POLICY_UID_NO_RECORD));
    EXPECT_EQ(policyService.MergeAndEnforce(APP_POLICY_UID_NO_RECORD), NETMANAGER_SUCCESS);
}

/**
 * @tc.number: NetPolicyService_MergeAndEnforce_AppPolicyOnly
 * @tc.name: MergeAndEnforce003
 * @tc.desc: Test MergeAndEnforce enforces the app policy with default user policy when only app policy exists.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_MergeAndEnforce_AppPolicyOnly, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = std::make_shared<NetPolicyRule>();
    NetAccessPolicyRDB netAccessPolicyRdb;
    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(APP_POLICY_UID_MERGE));
    SeedAppPolicy(policyService, APP_POLICY_UID_MERGE, false, false);
    EXPECT_EQ(policyService.MergeAndEnforce(APP_POLICY_UID_MERGE), NETMANAGER_SUCCESS);
    EXPECT_EQ(policyService.appPolicyMap_.count(APP_POLICY_UID_MERGE), 1u);
}

/**
 * @tc.number: NetPolicyService_MergeAndEnforce_BothRecords
 * @tc.name: MergeAndEnforce004
 * @tc.desc: Test MergeAndEnforce merges both the app policy and the user record from the rdb.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_MergeAndEnforce_BothRecords, TestSize.Level1)
{
    NetPolicyService policyService;
    policyService.netPolicyRule_ = std::make_shared<NetPolicyRule>();
    NetAccessPolicyRDB netAccessPolicyRdb;
    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(APP_POLICY_UID_MERGE));
    NetAccessPolicyData data = {static_cast<int32_t>(APP_POLICY_UID_MERGE), 1, 0, 1};
    ASSERT_EQ(netAccessPolicyRdb.InsertData(data), NETMANAGER_SUCCESS);
    SeedAppPolicy(policyService, APP_POLICY_UID_MERGE, false, true);

    EXPECT_EQ(policyService.MergeAndEnforce(APP_POLICY_UID_MERGE), NETMANAGER_SUCCESS);
    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(APP_POLICY_UID_MERGE));
}

/**
 * @tc.number: NetPolicyService_HasAppPolicy
 * @tc.name: HasAppPolicy001
 * @tc.desc: Test HasAppPolicy returns true for the seeded uid and false for the others.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_HasAppPolicy, TestSize.Level1)
{
    NetPolicyService policyService;
    SeedAppPolicy(policyService, APP_POLICY_UID_MERGE, true, false);
    EXPECT_TRUE(policyService.HasAppPolicy(APP_POLICY_UID_MERGE));
    EXPECT_FALSE(policyService.HasAppPolicy(APP_POLICY_UID_NO_RECORD));
}

/**
 * @tc.number: NetPolicyService_SetNetworkAccessPolicy_AppPolicyBranches
 * @tc.name: SetNetworkAccessPolicy001
 * @tc.desc: Test SetNetworkAccessPolicy goes through MergeAndEnforce when the app policy exists,
 *           and through the rule directly when it does not.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_SetNetworkAccessPolicy_AppPolicyBranches, TestSize.Level1)
{
    auto instance = DelayedSingleton<NetPolicyService>::GetInstance();
    ASSERT_NE(instance->netPolicyRule_, nullptr);
    instance->appPolicyMap_.erase(APP_POLICY_UID_SET_MERGE);
    NetAccessPolicyRDB netAccessPolicyRdb;
    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(APP_POLICY_UID_SET_MERGE));

    NetworkAccessPolicy policy;
    policy.wifiAllow = true;
    policy.cellularAllow = true;
    EXPECT_EQ(instance->SetNetworkAccessPolicy(APP_POLICY_UID_SET_MERGE, policy, false), NETMANAGER_SUCCESS);
    EXPECT_FALSE(instance->HasAppPolicy(APP_POLICY_UID_SET_MERGE));

    SeedAppPolicy(*instance, APP_POLICY_UID_SET_MERGE, false, true);
    EXPECT_EQ(instance->SetNetworkAccessPolicy(APP_POLICY_UID_SET_MERGE, policy, true), NETMANAGER_SUCCESS);

    instance->appPolicyMap_.erase(APP_POLICY_UID_SET_MERGE);
    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(APP_POLICY_UID_SET_MERGE));
}

/**
 * @tc.number: NetPolicyService_SerializeEnforcePolicy_ConcurrentMutations
 * @tc.name: SerializeEnforcePolicy001
 * @tc.desc: Test concurrent user policy writes and serialized enforcements converge without blocking.
 * @tc.type: FUNC
 */
HWTEST_F(UtNetPolicyService, NetPolicyService_SerializeEnforcePolicy_ConcurrentMutations, TestSize.Level1)
{
    auto instance = DelayedSingleton<NetPolicyService>::GetInstance();
    ASSERT_NE(instance->netPolicyRule_, nullptr);
    NetAccessPolicyRDB netAccessPolicyRdb;
    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(APP_POLICY_UID_CONCURRENT));
    // Seed a self-set app policy so the concurrent user writes take the merge branch.
    SeedAppPolicy(*instance, APP_POLICY_UID_CONCURRENT, true, false);

    NetworkAccessPolicy policy;
    policy.wifiAllow = true;
    policy.cellularAllow = true;
    int32_t loopTimes = 50;
    std::thread userSetThread([&instance, &policy, loopTimes]() {
        for (int32_t i = 0; i < loopTimes; ++i) {
            (void)instance->SetNetworkAccessPolicy(APP_POLICY_UID_CONCURRENT, policy, false);
        }
    });
    std::thread enforceThread([&instance, loopTimes]() {
        for (int32_t i = 0; i < loopTimes; ++i) {
            (void)instance->SerializeEnforcePolicy(APP_POLICY_UID_CONCURRENT);
        }
    });
    userSetThread.join();
    enforceThread.join();

    EXPECT_EQ(instance->SerializeEnforcePolicy(APP_POLICY_UID_CONCURRENT), NETMANAGER_SUCCESS);
    instance->appPolicyMap_.erase(APP_POLICY_UID_CONCURRENT);
    netAccessPolicyRdb.DeleteByUid(static_cast<int32_t>(APP_POLICY_UID_CONCURRENT));
}

} // namespace NetManagerStandard
} // namespace OHOS
