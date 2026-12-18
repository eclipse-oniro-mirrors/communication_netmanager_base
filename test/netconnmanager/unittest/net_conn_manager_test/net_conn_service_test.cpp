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
#include <cstdio>
#include <fstream>
#include <set>
#include <string>
#include <string_view>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <tuple>
#include <unistd.h>
#include <vector>

#include <gtest/gtest.h>

#ifdef GTEST_API_
#define private public
#define protected public
#endif

#include "common_net_conn_callback_test.h"
#include "http_proxy.h"
#include "net_all_capabilities.h"
#include "net_conn_callback_stub.h"
#include "net_conn_client.h"
#include "net_conn_constants.h"
#include "net_conn_service.h"
#include "refresh_http_proxy_callback_stub.h"
#include "http_proxy_callback_stub.h"
#include "common_event_data.h"
#include "common_event_manager.h"
#include "common_mock_net_remote_object_test.h"
#include "net_conn_types.h"
#include "net_detection_callback_test.h"
#include "net_factoryreset_callback_stub.h"
#include "net_http_proxy_tracker.h"
#include "net_interface_callback_stub.h"
#include "net_manager_center.h"
#include "net_mgr_log_wrapper.h"
#include "net_probe_callback_test.h"
#include "netmanager_base_test_security.h"
#include "common_mock_netsys_service.h"
#include "netsys_controller.h"
#include "netsys_controller_service_impl.h"
#include "os_account_manager.h"
#include "parameters.h"
#include "system_ability_definition.h"
#include "ipc_skeleton.h"
#include "want.h"

constexpr int32_t UID_TRANSFORM_DIVISOR = 200000;
static int32_t g_mockOsAccountUserId = -1;
static bool g_mockOsAccountFail = false;

namespace OHOS {
namespace AccountSA {
ErrCode OsAccountManager::GetOsAccountLocalIdFromUid(const int uid, int &id)
{
    if (g_mockOsAccountFail) {
        return ERR_ACCOUNT_COMMON_NOT_INIT_ERROR;
    }
    if (g_mockOsAccountUserId >= 0) {
        id = g_mockOsAccountUserId;
        return ERR_OK;
    }
    id = uid / UID_TRANSFORM_DIVISOR;
    return ERR_OK;
}
}
}

namespace OHOS {
namespace NetManagerStandard {
namespace {
using namespace testing::ext;
constexpr uint32_t TEST_TIMEOUTMS = 1000;
constexpr int32_t TEST_NETID = 3;
constexpr int32_t TEST_SOCKETFD = 2;
const int32_t NET_ID = 2;
const int32_t SOCKET_FD = 2;
const int32_t ZERO_VALUE = 0;
const int32_t INVALID_VALUE = 10;
constexpr const char *TEST_IDENT = "testIdent";
constexpr const char *TEST_HOST = "testHost";
constexpr const char *TEST_PROXY_HOST = "testHttpProxy";
constexpr const char *TEST_IPV4_ADDR = "127.0.0.1";
constexpr const char *TEST_IPV6_ADDR = "240C:1:1:1::1";
constexpr const char *TEST_DOMAIN1 = ".com";
constexpr const char *TEST_DOMAIN2 = "test.com";
constexpr const char *TEST_DOMAIN3 = "testcom";
constexpr const char *TEST_DOMAIN4 = "com.test";
constexpr const char *TEST_DOMAIN5 = "test.co.uk";
constexpr const char *TEST_DOMAIN6 = "test.com.com";
constexpr const char *TEST_DOMAIN7 = "test1.test2.test3.test4.test5.com";
constexpr const char *TEST_DOMAIN8 = "http://www.example.com";
constexpr const char *TEST_DOMAIN9 = "https://www.example.com";
constexpr const char *TEST_DOMAIN10 = "httpd://www.example.com";
constexpr const char *TEST_LONG_HOST =
    "0123456789qwertyuiopasdfghjklzxcvbnm[]:;<>?!@#$%^&()AEFFEqwdqwrtfasfj4897qwe465791qwr87tq4fq7t8qt4654qwr";
constexpr const char *TEST_LONG_EXCLUSION_LIST =
    "www.test0.com,www.test1.com,www.test2.com,www.test3.com,www.test4.com,www.test5.com,www.test6.com,www.test7.com,"
    "www.test8.com,www.test9.com,www.test10.com,www.test11.com,www.test12.com,www.test12.com,www.test12.com,www.test13."
    "com,www.test14.com,www.test15.com,www.test16.com,www.test17.com,www.test18.com,www.test19.com,www.test20.com";
constexpr const char *NET_CONN_MANAGER_WORK_THREAD = "NET_CONN_MANAGER_WORK_THREAD";
constexpr int64_t TEST_UID = 1010;
constexpr uint32_t TEST_NOTEXISTSUPPLIER = 1000;
constexpr int32_t TEST_NOTEXIST_NETID = MAX_NET_ID;
constexpr int32_t MAIN_USERID = 100;
constexpr int32_t INVALID_USERID = 1;
constexpr long SUCCESS_CODE = 204;
constexpr int32_t RETRY_TIMES = 3;
constexpr const char *PROXY_NAME = "123456789";
constexpr int32_t PROXY_NAME_SIZE = 9;
constexpr const char *TEST_IFNAME_WIFI = "wlan0";
constexpr const char *TEST_IFNAME_ETHERNET = "eth0";
constexpr const char *TEST_IFNAME_UNSUPPORTED = "usb0";
constexpr const char *TEST_IFNAME_ADMIN_DOWN = "test_admin_down_guard";
constexpr const char *TEST_IFNAME_ADMIN_UP = "test_admin_not_down";
constexpr const char *TEST_IFNAME_ADMIN_NULL = "test_admin_null_service";
constexpr const char *TEST_IFACE_FLAG_UP = "up";
constexpr const char *TEST_IFACE_FLAG_BROADCAST = "broadcast";
constexpr size_t TEST_UNSUPPORTED_IFACE_COUNT = 1;

sptr<INetConnCallback> g_callback = new (std::nothrow) NetConnCallbackStubCb();
sptr<INetDetectionCallback> g_detectionCallback = new (std::nothrow) NetDetectionCallbackTest();
uint32_t g_supplierId = 0;
uint32_t g_vpnSupplierId = 0;

class HttpProxyCallbackForTest : public HttpProxyCallbackStub {
public:
    explicit HttpProxyCallbackForTest(const sptr<IRemoteObject> &remote) : remote_(remote) {}
    sptr<IRemoteObject> AsObject() override
    {
        return remote_;
    }

private:
    sptr<IRemoteObject> remote_;
};

class RejectDeathRecipientRemote : public MockNetIRemoteObject {
public:
    bool AddDeathRecipient(const sptr<DeathRecipient> &recipient) override
    {
        return false;
    }
};

void PointRegexPathsToTest(const std::shared_ptr<NetConnService> &service);
} // namespace

class NetConnServiceTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
};

void NetConnServiceTest::SetUpTestCase()
{
    NetConnService::GetInstance()->OnStart();
    if (NetConnService::GetInstance()->state_ != NetConnService::STATE_RUNNING) {
        NetConnService::GetInstance()->netConnEventRunner_ =
            AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
        ASSERT_NE(NetConnService::GetInstance()->netConnEventRunner_, nullptr);
        NetConnService::GetInstance()->netConnEventHandler_ =
            std::make_shared<NetConnEventHandler>(NetConnService::GetInstance()->netConnEventRunner_);
        NetConnService::GetInstance()->serviceIface_ = std::make_unique<NetConnServiceIface>().release();
        NetManagerCenter::GetInstance().RegisterConnService(NetConnService::GetInstance()->serviceIface_);
        NetHttpProxyTracker httpProxyTracker;
        HttpProxy httpProxy;
        httpProxy.SetPort(0);
        httpProxyTracker.ReadFromSettingsData(httpProxy);
        NetConnService::GetInstance()->SendHttpProxyChangeBroadcast(httpProxy);
    }
}

void NetConnServiceTest::TearDownTestCase() {}

void NetConnServiceTest::SetUp() {}

void NetConnServiceTest::TearDown()
{
    // 兜底清理 NetsysController 单例的 adminDownMap_，避免前序用例残留污染后续用例。
    // 不依赖每个用例自觉 ClearAdminDown；若用例中途 ASSERT 退出，guard 析构仍会执行，
    // 而 TearDown 再兜底一层，双重保险。
    auto &ctrl = NetsysController::GetInstance();
    auto *impl = static_cast<NetsysControllerServiceImpl*>(ctrl.netsysService_.GetRefPtr());
    if (impl != nullptr) {
        impl->adminDownMap_.clear();
    }
}

HWTEST_F(NetConnServiceTest, OnRemoveSystemAbility001, TestSize.Level1)
{
    std::string deviceId = "dev1";
    NetConnService::GetInstance()->OnRemoveSystemAbility(COMM_NETSYS_NATIVE_SYS_ABILITY_ID, deviceId);
    EXPECT_TRUE(NetConnService::GetInstance()->hasSARemoved_);
}

HWTEST_F(NetConnServiceTest, OnAddSystemAbility001, TestSize.Level1)
{
    std::string deviceId = "dev1";
    NetConnService::GetInstance()->OnAddSystemAbility(COMM_NETSYS_NATIVE_SYS_ABILITY_ID, deviceId);
    EXPECT_FALSE(NetConnService::GetInstance()->hasSARemoved_);
    NetConnService::GetInstance()->OnAddSystemAbility(COMM_NET_POLICY_MANAGER_SYS_ABILITY_ID, deviceId);
    EXPECT_FALSE(NetConnService::GetInstance()->hasSARemoved_);
    NetConnService::GetInstance()->OnAddSystemAbility(COMMON_EVENT_SERVICE_ID, deviceId);
    EXPECT_FALSE(NetConnService::GetInstance()->hasSARemoved_);
    NetConnService::GetInstance()->OnAddSystemAbility(-1, deviceId);
    EXPECT_FALSE(NetConnService::GetInstance()->hasSARemoved_);
}

HWTEST_F(NetConnServiceTest, IsSupplierMatchRequestAndNetworkTest001, TestSize.Level1)
{
    sptr<NetSupplier> supplier = nullptr;
    bool ret = NetConnService::GetInstance()->IsSupplierMatchRequestAndNetwork(supplier);
    EXPECT_FALSE(ret);

    NetConnService::GetInstance()->CreateDefaultRequest();
    ret = NetConnService::GetInstance()->IsSupplierMatchRequestAndNetwork(supplier);
    EXPECT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, SystemReadyTest001, TestSize.Level1)
{
    if (!NetConnService::GetInstance()->registerToService_) {
        NetConnService::GetInstance()->state_ = NetConnService::STATE_RUNNING;
    }

    NetConnService::GetInstance()->OnStart();
    int32_t ret = NetConnService::GetInstance()->SystemReady();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetInternetPermissionTest001, TestSize.Level1)
{
    uint8_t allow = 1;
    int32_t ret = NetConnService::GetInstance()->SetInternetPermission(TEST_UID, allow);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetDefaultNetTest000, TestSize.Level1)
{
    int32_t netId = 0;
    auto ret = NetConnService::GetInstance()->GetDefaultNet(netId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RegisterNetSupplierTest001, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_MMS);
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_DEFAULT, TEST_IDENT,
        netCaps, g_supplierId);
    EXPECT_EQ(ret, NET_CONN_ERR_NET_TYPE_NOT_FOUND);

    ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_ETHERNET, TEST_IDENT,
        netCaps, g_supplierId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_VPN, TEST_IDENT,
        netCaps, g_vpnSupplierId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RegisterNetSupplierTest002, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNAL_DEFAULT);
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    auto ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_CELLULAR, TEST_IDENT,
        netCaps, g_supplierId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, CmdCloseSocketsUid001, TestSize.Level1)
{
    int32_t netId = 100;
    uint32_t uid = 20020157;
    int32_t ret = NetConnService::GetInstance()->CloseSocketsUid(netId, uid);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RegisterNetSupplierCallbackTest001, TestSize.Level1)
{
    sptr<INetSupplierCallback> callback = new (std::nothrow) NetSupplierCallbackStubTestCb();
    ASSERT_NE(callback, nullptr);
    std::set<NetCap> netCaps;
    auto ret = NetConnService::GetInstance()->RegisterNetSupplierCallback(g_supplierId, callback);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetConnServiceTest, UpdateNetSupplierInfoTest001, TestSize.Level1)
{
    sptr<NetSupplierInfo> netSupplierInfo = nullptr;
    auto ret = NetConnService::GetInstance()->UpdateNetSupplierInfo(g_supplierId, netSupplierInfo);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);

    netSupplierInfo = new (std::nothrow) NetSupplierInfo();
    ASSERT_NE(netSupplierInfo, nullptr);
    ret = NetConnService::GetInstance()->UpdateNetSupplierInfo(TEST_NOTEXISTSUPPLIER, netSupplierInfo);
    EXPECT_EQ(ret, NET_CONN_ERR_NO_SUPPLIER);

    netSupplierInfo->isAvailable_ = true;
    netSupplierInfo->uid_ = TEST_UID;
    netSupplierInfo->ident_ = "0";
    netSupplierInfo->score_ = 90;
    ret = NetConnService::GetInstance()->UpdateNetSupplierInfo(g_vpnSupplierId, netSupplierInfo);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_EQ(NetConnService::GetInstance()->FindNetSupplier(g_vpnSupplierId)->GetNetScore(), 90);

    netSupplierInfo->isAvailable_ = false;
    netSupplierInfo->ident_ = "";
    netSupplierInfo->score_ = 0;
    ret = NetConnService::GetInstance()->UpdateNetSupplierInfo(g_vpnSupplierId, netSupplierInfo);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
    EXPECT_EQ(NetConnService::GetInstance()->FindNetSupplier(g_vpnSupplierId)->GetNetScore(), 90);
}

HWTEST_F(NetConnServiceTest, UpdateNetLinkInfoTest001, TestSize.Level1)
{
    sptr<NetLinkInfo> netLinkInfo = nullptr;
    auto ret = NetConnService::GetInstance()->UpdateNetLinkInfo(g_supplierId, netLinkInfo);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);

    netLinkInfo = new (std::nothrow) NetLinkInfo();
    ret = NetConnService::GetInstance()->UpdateNetLinkInfo(TEST_NOTEXISTSUPPLIER, netLinkInfo);
    EXPECT_EQ(ret, NET_CONN_ERR_NO_SUPPLIER);

    ASSERT_NE(netLinkInfo, nullptr);
    netLinkInfo->httpProxy_.SetHost(TEST_HOST);
    ret = NetConnService::GetInstance()->UpdateNetLinkInfo(g_supplierId, netLinkInfo);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetConnServiceTest, UpdateNetLinkInfoTest002, TestSize.Level1)
{
    sptr<NetLinkInfo> netLinkInfo = new (std::nothrow) NetLinkInfo();
    netLinkInfo->ifaceName_ = "rmnet0";
    INetAddr netAddr;
    netAddr.type_ = INetAddr::IPV4;
    netAddr.hostName_ = "testHost";
    netLinkInfo->netAddrList_.push_back(netAddr);
    auto ret = NetConnService::GetInstance()->UpdateNetLinkInfo(g_supplierId, netLinkInfo);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
    ret = NetConnService::GetInstance()->IsIfaceNameInUse("rmnet0", 1);
    EXPECT_FALSE(ret);
    ret = NetConnService::GetInstance()->IsIfaceNameInUse("rmnet0", 100);
    EXPECT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, RequestNetConnectionTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    sptr<NetSpecifier> netSpecifier = new (std::nothrow) NetSpecifier();
    netSpecifier->netCapabilities_.bearerTypes_.emplace(NetManagerStandard::BEARER_CELLULAR);
    netSpecifier->netCapabilities_.netCaps_.emplace(NetManagerStandard::NET_CAPABILITY_INTERNAL_DEFAULT);
    ASSERT_NE(netSpecifier, nullptr);
    auto ret = NetConnService::GetInstance()->RequestNetConnection(netSpecifier, g_callback, TEST_TIMEOUTMS);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    sptr<INetConnCallback> callback = nullptr;
    uint32_t timeoutMS = 0;
    sptr<NetSpecifier> invalidNetSpecifier = nullptr;
    ret = NetConnService::GetInstance()->RequestNetConnection(invalidNetSpecifier, callback, timeoutMS);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    NetConnService::RegisterType registerType = NetConnService::NetConnService::RegisterType::INVALIDTYPE;
    uint32_t reqId = 0;
    uint32_t uid = 0;
    NetConnService::GetInstance()->FindSameCallback(g_callback, reqId, registerType, uid);
    EXPECT_EQ(registerType, NetConnService::RegisterType::REQUEST);

    ret = NetConnService::GetInstance()->UnregisterNetConnCallback(g_callback);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RequestNetConnectionTest002, TestSize.Level1)
{
    sptr<NetSpecifier> netSpecifier = new (std::nothrow) NetSpecifier();
    int64_t TEST_CALLBACK_UID = 1111;
    auto ret = -1;
    vector<sptr<INetConnCallback>> uidCallbacks;
    for (int32_t i = 1; i <= 2000; ++i) {
        sptr<INetConnCallback> uidCallback = new (std::nothrow) NetConnCallbackStubCb();
        ret = NetConnService::GetInstance()->RequestNetConnectionAsync(netSpecifier, uidCallback, 0,
                                                                                        TEST_CALLBACK_UID);
        EXPECT_EQ(ret, NETMANAGER_SUCCESS);
        uidCallbacks.push_back(uidCallback);
    }
    sptr<INetConnCallback> uidCallback = new (std::nothrow) NetConnCallbackStubCb();
    ret = NetConnService::GetInstance()->RequestNetConnectionAsync(netSpecifier, uidCallback, 0, TEST_CALLBACK_UID);
    EXPECT_EQ(ret, NET_CONN_ERR_NET_OVER_MAX_REQUEST_NUM);
    for (auto& callback : uidCallbacks) {
        ret = NetConnService::GetInstance()->UnregisterNetConnCallbackAsync(callback, TEST_CALLBACK_UID);
        EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    }
}

HWTEST_F(NetConnServiceTest, RegisterNetConnCallbackTest001, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->RegisterNetConnCallback(g_callback);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetConnServiceTest, UnregisterNetConnCallbackTest001, TestSize.Level1)
{
    sptr<INetConnCallback> netCallback = new (std::nothrow) NetConnCallbackStubCb();
    auto ret = NetConnService::GetInstance()->UnregisterNetConnCallback(netCallback);
    EXPECT_EQ(ret, NET_CONN_ERR_CALLBACK_NOT_FOUND);

    ret = NetConnService::GetInstance()->UnregisterNetConnCallback(g_callback);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RegisterNetConnCallbackTest002, TestSize.Level1)
{
    sptr<NetSpecifier> netSpecifier = new (std::nothrow) NetSpecifier();
    ASSERT_NE(netSpecifier, nullptr);
    auto ret = NetConnService::GetInstance()->RegisterNetConnCallback(netSpecifier, g_callback,
                                                                                        TEST_TIMEOUTMS);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RegisterNetConnCallbackTest003, TestSize.Level1)
{
    sptr<NetSpecifier> netSpecifier = new (std::nothrow) NetSpecifier();
    int64_t TEST_CALLBACK_UID = 1111;
    auto ret = -1;
    vector<sptr<INetConnCallback>> uidCallbacks;
    for (int32_t i = 1; i <= 2000; ++i) {
        sptr<INetConnCallback> uidCallback = new (std::nothrow) NetConnCallbackStubCb();
        ret = NetConnService::GetInstance()->RegisterNetConnCallbackAsync(netSpecifier, uidCallback, 0,
                                                                                        TEST_CALLBACK_UID);
        EXPECT_EQ(ret, NETMANAGER_SUCCESS);
        uidCallbacks.push_back(uidCallback);
    }
    sptr<INetConnCallback> uidCallback = new (std::nothrow) NetConnCallbackStubCb();
    ret = NetConnService::GetInstance()->RegisterNetConnCallbackAsync(netSpecifier, uidCallback, 0, TEST_CALLBACK_UID);
    EXPECT_EQ(ret, NET_CONN_ERR_NET_OVER_MAX_REQUEST_NUM);
    for (auto& callback : uidCallbacks) {
        ret = NetConnService::GetInstance()->UnregisterNetConnCallbackAsync(callback, TEST_CALLBACK_UID);
        EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    }
}

HWTEST_F(NetConnServiceTest, RegisterNetConnCallbackTest004, TestSize.Level1)
{
    sptr<NetSpecifier> netSpecifier = new (std::nothrow) NetSpecifier();
    int64_t TEST_CALLBACK_UID = 1111;
    auto ret = -1;
    system::SetParameter("persist.edm.mms_disable", "true");
    vector<sptr<INetConnCallback>> uidCallbacks;
    for (int32_t i = 1; i <= 2000; ++i) {
        sptr<INetConnCallback> uidCallback = new (std::nothrow) NetConnCallbackStubCb();
        ret = NetConnService::GetInstance()->RegisterNetConnCallbackAsync(netSpecifier, uidCallback, 0,
                                                                                        TEST_CALLBACK_UID);
        EXPECT_EQ(ret, NETMANAGER_SUCCESS);
        uidCallbacks.push_back(uidCallback);
    }
    sptr<INetConnCallback> uidCallback = new (std::nothrow) NetConnCallbackStubCb();
    ret = NetConnService::GetInstance()->RegisterNetConnCallbackAsync(netSpecifier, uidCallback, 0, TEST_CALLBACK_UID);
    OHOS::system::SetParameter("persist.edm.mms_disable", "false");
    EXPECT_EQ(ret, NET_CONN_ERR_NET_OVER_MAX_REQUEST_NUM);
    for (auto& callback : uidCallbacks) {
        ret = NetConnService::GetInstance()->UnregisterNetConnCallbackAsync(callback, TEST_CALLBACK_UID);
        EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    }
}

HWTEST_F(NetConnServiceTest, RegisterNetDetectionCallbackTest001, TestSize.Level1)
{
    sptr<INetDetectionCallback> callback_ = nullptr;
    auto ret = NetConnService::GetInstance()->RegisterNetDetectionCallback(TEST_NETID, callback_);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    ret = NetConnService::GetInstance()->RegisterNetDetectionCallback(TEST_NETID, g_detectionCallback);
    EXPECT_EQ(ret, NET_CONN_ERR_NETID_NOT_FOUND);

    ret = NetConnService::GetInstance()->RegisterNetDetectionCallback(MIN_NET_ID, g_detectionCallback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, UnRegisterNetDetectionCallbackTest001, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->UnRegisterNetDetectionCallback(MIN_NET_ID, g_detectionCallback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, UpdateNetStateForTestTest001, TestSize.Level1)
{
    int32_t netState = 0;
    sptr<NetSpecifier> netSpecifier = nullptr;
    auto ret = NetConnService::GetInstance()->UpdateNetStateForTest(netSpecifier, netState);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    netSpecifier = new (std::nothrow) NetSpecifier();
    ret = NetConnService::GetInstance()->UpdateNetStateForTest(netSpecifier, netState);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetAllNetsTest001, TestSize.Level1)
{
    std::list<int32_t> netIdList;
    auto ret = NetConnService::GetInstance()->GetAllNets(netIdList);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetConnectionPropertiesTest001, TestSize.Level1)
{
    NetLinkInfo info;
    auto ret = NetConnService::GetInstance()->GetConnectionProperties(TEST_NETID, info);
    EXPECT_EQ(ret, NET_CONN_ERR_INVALID_NETWORK);

    int32_t defaultNetId = 0;
    ret = NetConnService::GetInstance()->GetDefaultNet(defaultNetId);

    ret = NetConnService::GetInstance()->GetConnectionProperties(defaultNetId, info);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetNetExtAttributeTest001, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->SetNetExtAttribute(TEST_NETID, "text");
    ASSERT_EQ(ret, NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetConnServiceTest, SetNetExtAttributeTest002, TestSize.Level1)
{
    std::string str(10241, 'c');
    int32_t defaultNetId = 0;
    NetConnService::GetInstance()->GetDefaultNet(defaultNetId);
    auto ret = NetConnService::GetInstance()->SetNetExtAttribute(defaultNetId, str);
    ASSERT_EQ(ret, NETMANAGER_ERR_OPERATION_FAILED);
}

HWTEST_F(NetConnServiceTest, SetNetExtAttributeTest003, TestSize.Level1)
{
    int32_t defaultNetId = 0;
    NetConnService::GetInstance()->GetDefaultNet(defaultNetId);
    auto ret = NetConnService::GetInstance()->SetNetExtAttribute(defaultNetId, "test");
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetNetExtAttributeTest001, TestSize.Level1)
{
    std::string str;
    auto ret = NetConnService::GetInstance()->GetNetExtAttribute(TEST_NETID, str);
    ASSERT_EQ(ret, NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetConnServiceTest, GetNetExtAttributeTest002, TestSize.Level1)
{
    int32_t defaultNetId = 0;
    NetConnService::GetInstance()->GetDefaultNet(defaultNetId);
    NetConnService::GetInstance()->SetNetExtAttribute(defaultNetId, "test");
    std::string str;
    auto ret = NetConnService::GetInstance()->GetNetExtAttribute(defaultNetId, str);
    ASSERT_EQ(str, "test");
}

HWTEST_F(NetConnServiceTest, NetDetectionTest001, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->NetDetection(TEST_NETID);
    EXPECT_EQ(ret, NET_CONN_ERR_NETID_NOT_FOUND);

    ret = NetConnService::GetInstance()->NetDetection(MIN_NET_ID);
    EXPECT_EQ(ret, NET_CONN_ERR_NETID_NOT_FOUND);
}

HWTEST_F(NetConnServiceTest, NetDetectionTest002, TestSize.Level1)
{
    std::string rawUrl = "";
    PortalResponse resp;
    auto ret = NetConnService::GetInstance()->NetDetection(rawUrl, resp);
    EXPECT_EQ(ret, NETMANAGER_ERR_OPERATION_FAILED);
}

HWTEST_F(NetConnServiceTest, GetNetIdByIdentifierTest001, TestSize.Level1)
{
    std::list<int32_t> netIdList;
    auto ret = NetConnService::GetInstance()->GetNetIdByIdentifier("", netIdList);
    EXPECT_EQ(ret, NETMANAGER_ERR_INVALID_PARAMETER);

    ret = NetConnService::GetInstance()->GetNetIdByIdentifier(TEST_IDENT, netIdList);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetDefaultNetTest001, TestSize.Level1)
{
    int32_t netId = 0;
    auto ret = NetConnService::GetInstance()->GetDefaultNet(netId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, HasDefaultNetTest001, TestSize.Level1)
{
    bool bFlag = false;
    auto ret = NetConnService::GetInstance()->HasDefaultNet(bFlag);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(bFlag);

    ret = DelayedSingleton<NetConnService>::GetInstance()->HasDefaultNet(bFlag);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_FALSE(bFlag);
}

HWTEST_F(NetConnServiceTest, GetNetCapabilitiesTest001, TestSize.Level1)
{
    int32_t netId = 0;
    int32_t ret = NetConnService::GetInstance()->GetDefaultNet(netId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);

    NetAllCapabilities netAllCap;
    ret = NetConnService::GetInstance()->GetNetCapabilities(TEST_NETID, netAllCap);
    ASSERT_EQ(ret, NET_CONN_ERR_INVALID_NETWORK);

    ret = NetConnService::GetInstance()->GetNetCapabilities(netId, netAllCap);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetAirplaneModeTest001, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->SetAirplaneMode(true);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetAirplaneModeTest002, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->SetAirplaneMode(false);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetAirplaneModeTest004, TestSize.Level1)
{
    system::SetParameter("persist.edm.airplane_mode_disable", "true");
    auto ret = NetConnService::GetInstance()->SetAirplaneMode(true);
    ASSERT_NE(ret, NETMANAGER_SUCCESS);
    ret = NetConnService::GetInstance()->SetAirplaneMode(false);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    system::SetParameter("persist.edm.airplane_mode_disable", "false");
    ret = NetConnService::GetInstance()->SetAirplaneMode(true);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    ret = NetConnService::GetInstance()->SetAirplaneMode(false);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, IsDefaultNetMeteredTest001, TestSize.Level1)
{
    bool bRes = false;
    auto ret = NetConnService::GetInstance()->IsDefaultNetMetered(bRes);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);

    ret = DelayedSingleton<NetConnService>::GetInstance()->IsDefaultNetMetered(bRes);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(bRes);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest001, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_PROXY_HOST, 0, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest002, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_DOMAIN1, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest003, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_DOMAIN2, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest004, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_DOMAIN3, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest005, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_DOMAIN4, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest006, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_DOMAIN5, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest007, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_DOMAIN6, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest008, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_DOMAIN7, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest009, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_DOMAIN8, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest010, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_DOMAIN9, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest011, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_DOMAIN10, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest012, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_IPV4_ADDR, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest013, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_IPV6_ADDR, 8080, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest014, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_LONG_HOST, 8080, {TEST_LONG_EXCLUSION_LIST}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest015, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_IPV4_ADDR, 8080, {}};
    // user is existed, so return succ.
    httpProxy.SetUserId(MAIN_USERID);
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest016, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_LONG_HOST, 8080, {TEST_LONG_EXCLUSION_LIST}};
    // user is not existed, so return error.
    httpProxy.SetUserId(INVALID_USERID);
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_NE(ret, NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest017, TestSize.Level1)
{
    HttpProxy httpProxy = {"", 0, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest018, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_PROXY_HOST, 0, {}};
    auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest019, TestSize.Level1)
{
    int32_t userId;
    int32_t ret = NetConnService::GetInstance()->GetActiveUserId(userId);
    if (ret == NETMANAGER_SUCCESS) {
        HttpProxy httpProxy = {"", 0, {}};
        auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
        ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    }
}

HWTEST_F(NetConnServiceTest, SetGlobalHttpProxyTest020, TestSize.Level1)
{
    int32_t userId;
    int32_t ret = NetConnService::GetInstance()->GetActiveUserId(userId);
    if (ret == NETMANAGER_SUCCESS) {
        HttpProxy httpProxy = {TEST_PROXY_HOST, 0, {}};
        auto ret = NetConnService::GetInstance()->SetGlobalHttpProxy(httpProxy);
        ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    }
}

HWTEST_F(NetConnServiceTest, GetGlobalHttpProxyTest001, TestSize.Level1)
{
    HttpProxy getGlobalHttpProxy;
    int32_t ret = NetConnService::GetInstance()->GetGlobalHttpProxy(getGlobalHttpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetGlobalHttpProxyTest002, TestSize.Level1)
{
    HttpProxy getGlobalHttpProxy;
    getGlobalHttpProxy.SetUserId(MAIN_USERID);
    int32_t ret = NetConnService::GetInstance()->GetGlobalHttpProxy(getGlobalHttpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetGlobalHttpProxyTest003, TestSize.Level1)
{
    HttpProxy getGlobalHttpProxy;
    getGlobalHttpProxy.SetUserId(INVALID_USERID);
    int32_t ret = NetConnService::GetInstance()->GetGlobalHttpProxy(getGlobalHttpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    ASSERT_TRUE(getGlobalHttpProxy.GetHost().empty());
}

HWTEST_F(NetConnServiceTest, GetDefaultHttpProxyTest001, TestSize.Level1)
{
    int32_t bindNetId = 0;
    HttpProxy defaultHttpProxy;
    int32_t ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetDefaultHttpProxyTest002, TestSize.Level1)
{
    int32_t bindNetId = NET_ID;
    HttpProxy defaultHttpProxy;
    int32_t ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetDefaultHttpProxyTest004, TestSize.Level1)
{
    int32_t bindNetId = NET_ID;
    HttpProxy defaultHttpProxy;
    defaultHttpProxy.SetUserId(MAIN_USERID);
    int32_t ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetDefaultHttpProxyTest005, TestSize.Level1)
{
    int32_t bindNetId = NET_ID;
    HttpProxy defaultHttpProxy;
    defaultHttpProxy.SetUserId(INVALID_USERID);
    int32_t ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: GetDefaultHttpProxyTest006
 * @tc.desc: Test NetConnService GetDefaultHttpProxy with root user id.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnServiceTest, GetDefaultHttpProxyTest006, TestSize.Level1)
{
    int32_t bindNetId = NET_ID;
    HttpProxy defaultHttpProxy;
    defaultHttpProxy.SetUserId(0);
    int32_t ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: GetDefaultHttpProxyTest007
 * @tc.desc: Test NetConnService GetDefaultHttpProxy with a cross-account user id.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnServiceTest, GetDefaultHttpProxyTest007, TestSize.Level1)
{
    int32_t bindNetId = NET_ID;
    HttpProxy defaultHttpProxy;
    defaultHttpProxy.SetUserId(101);
    int32_t ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: GetDefaultHttpProxyTest008
 * @tc.desc: Test NetConnService GetDefaultHttpProxy with a negative user id other than -1.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnServiceTest, GetDefaultHttpProxyTest008, TestSize.Level1)
{
    int32_t bindNetId = NET_ID;
    HttpProxy defaultHttpProxy;
    defaultHttpProxy.SetUserId(-2);
    int32_t ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: GetDefaultHttpProxyTest009
 * @tc.desc: Test NetConnService GetDefaultHttpProxy with the caller's own user id.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnServiceTest, GetDefaultHttpProxyTest009, TestSize.Level1)
{
    int32_t bindNetId = NET_ID;
    HttpProxy defaultHttpProxy;
    defaultHttpProxy.SetUserId(100);
    g_mockOsAccountUserId = 100;
    int32_t ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, defaultHttpProxy);
    g_mockOsAccountUserId = -1;
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: GetDefaultHttpProxyTest010
 * @tc.desc: Test NetConnService GetDefaultHttpProxy when getting the local user id fails.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnServiceTest, GetDefaultHttpProxyTest010, TestSize.Level1)
{
    int32_t bindNetId = NET_ID;
    HttpProxy defaultHttpProxy;
    defaultHttpProxy.SetUserId(100);
    g_mockOsAccountFail = true;
    int32_t ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, defaultHttpProxy);
    g_mockOsAccountFail = false;
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetLocalUserIdTest001, TestSize.Level1)
{
    int32_t userId;
    int32_t ret = NetConnService::GetInstance()->GetLocalUserId(userId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: RefreshGlobalHttpProxyTest001
 * @tc.desc: Test NetConnService RefreshGlobalHttpProxy with empty host.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnServiceTest, RefreshGlobalHttpProxyTest001, TestSize.Level1)
{
    sptr<IRefreshHttpProxyCallback> callback = new RefreshHttpProxyCallbackStub();
    int32_t ret = NetConnService::GetInstance()->RefreshGlobalHttpProxy(callback);
    EXPECT_NE(ret, NET_CONN_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RefreshGlobalHttpProxyTest002, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    int32_t userId = 0;
    service->GetActiveUserId(userId);
    HttpProxy cachedProxy;
    cachedProxy.SetHost(TEST_PROXY_HOST);
    cachedProxy.SetPort(8080);
    SecureData userName;
    userName.append(PROXY_NAME, PROXY_NAME_SIZE);
    cachedProxy.SetUserName(userName);
    cachedProxy.SetUserId(userId);
    service->globalHttpProxyCache_.EnsureInsert(userId, cachedProxy);
    service->httpProxyThreadNeedRun_ = true;

    service->refreshInProgress_ = true;
    service->lastRefreshTime_ = std::chrono::steady_clock::now() - std::chrono::seconds(100);
    sptr<IRefreshHttpProxyCallback> callback = new RefreshHttpProxyCallbackStub();
    auto ret = service->RefreshGlobalHttpProxy(callback);
    service->httpProxyThreadNeedRun_ = false;
    service->refreshInProgress_ = false;
    service->refreshCallbacks_.clear();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RefreshGlobalHttpProxyTest003, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    int32_t userId = 0;
    service->GetActiveUserId(userId);
    HttpProxy cachedProxy;
    cachedProxy.SetHost(TEST_PROXY_HOST);
    cachedProxy.SetPort(8080);
    SecureData userName;
    userName.append(PROXY_NAME, PROXY_NAME_SIZE);
    cachedProxy.SetUserName(userName);
    cachedProxy.SetUserId(userId);
    service->globalHttpProxyCache_.EnsureInsert(userId, cachedProxy);
    service->httpProxyThreadNeedRun_ = true;

    service->refreshInProgress_ = false;
    service->lastRefreshTime_ = std::chrono::steady_clock::now() - std::chrono::seconds(100);
    sptr<IRefreshHttpProxyCallback> callback = new RefreshHttpProxyCallbackStub();
    auto ret = service->RefreshGlobalHttpProxy(callback);
    service->httpProxyThreadNeedRun_ = false;
    service->refreshInProgress_ = false;
    service->refreshCallbacks_.clear();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RefreshGlobalHttpProxyTest004, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    int32_t userId = 0;
    service->GetActiveUserId(userId);
    HttpProxy cachedProxy;
    cachedProxy.SetHost(TEST_PROXY_HOST);
    cachedProxy.SetPort(8080);
    SecureData userName;
    userName.append(PROXY_NAME, PROXY_NAME_SIZE);
    cachedProxy.SetUserName(userName);
    cachedProxy.SetUserId(userId);
    service->globalHttpProxyCache_.EnsureInsert(userId, cachedProxy);
    service->httpProxyThreadNeedRun_ = true;

    service->refreshInProgress_ = false;
    service->lastRefreshTime_ = std::chrono::steady_clock::now();
    sptr<IRefreshHttpProxyCallback> callback = new RefreshHttpProxyCallbackStub();
    auto ret = service->RefreshGlobalHttpProxy(callback);
    service->httpProxyThreadNeedRun_ = false;
    service->refreshInProgress_ = false;
    service->refreshCallbacks_.clear();
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetConnServiceTest, IsRefreshRateLimitedTest001, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->lastRefreshTime_ = std::chrono::steady_clock::now();
    service->lastRefreshProxy_.SetHost(TEST_PROXY_HOST);
    service->lastRefreshProxy_.SetPort(8080);
    HttpProxy currentProxy;
    currentProxy.SetHost(TEST_PROXY_HOST);
    currentProxy.SetPort(8080);
    bool limited = service->IsRefreshRateLimited(currentProxy);
    EXPECT_TRUE(limited);
}

HWTEST_F(NetConnServiceTest, IsRefreshRateLimitedTest002, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->lastRefreshTime_ = std::chrono::steady_clock::now() - std::chrono::seconds(20);
    service->lastRefreshProxy_.SetHost(TEST_PROXY_HOST);
    service->lastRefreshProxy_.SetPort(8080);
    HttpProxy currentProxy;
    currentProxy.SetHost(TEST_PROXY_HOST);
    currentProxy.SetPort(8080);
    bool limited = service->IsRefreshRateLimited(currentProxy);
    EXPECT_FALSE(limited);
}

HWTEST_F(NetConnServiceTest, IsRefreshRateLimitedTest003, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->lastRefreshTime_ = std::chrono::steady_clock::now();
    service->lastRefreshProxy_.SetHost(TEST_PROXY_HOST);
    service->lastRefreshProxy_.SetPort(8080);
    HttpProxy currentProxy;
    currentProxy.SetHost("different_host");
    currentProxy.SetPort(8080);
    bool limited = service->IsRefreshRateLimited(currentProxy);
    EXPECT_FALSE(limited);
}

HWTEST_F(NetConnServiceTest, IsRefreshRateLimitedTest004, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->refreshInProgress_ = true;
    service->refreshResultReady_ = false;
    std::thread setter([&service]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        service->NotifyRefreshGlobalHttpProxyResult(SUCCESS_CODE);
    });
    HttpProxy currentProxy;
    currentProxy.SetHost(TEST_PROXY_HOST);
    currentProxy.SetPort(8080);
    HttpProxy httpProxy;
    service->ExecuteRefreshInFfrt(currentProxy);
    setter.join();
    service->refreshInProgress_ = false;
    service->refreshCallbacks_.clear();
}

HWTEST_F(NetConnServiceTest, IsRefreshRateLimitedTest005, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->refreshInProgress_ = true;
    service->refreshResultReady_ = false;
    std::thread setter([&service]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        service->NotifyRefreshGlobalHttpProxyResult(0);
    });
    HttpProxy currentProxy;
    currentProxy.SetHost(TEST_PROXY_HOST);
    currentProxy.SetPort(8080);
    HttpProxy httpProxy;
    service->ExecuteRefreshInFfrt(currentProxy);
    setter.join();
    service->refreshInProgress_ = false;
    service->refreshCallbacks_.clear();
}
    
HWTEST_F(NetConnServiceTest, IsRefreshRateLimitedTest006, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->refreshInProgress_ = false;
    service->lastRefreshTime_ = std::chrono::steady_clock::now() - std::chrono::seconds(20);
    service->lastRefreshProxy_.SetHost(TEST_PROXY_HOST);
    service->lastRefreshProxy_.SetPort(8080);
    service->httpProxyThreadNeedRun_ = true;
    sptr<IRefreshHttpProxyCallback> callback = new RefreshHttpProxyCallbackStub();
    int32_t ret = service->RefreshGlobalHttpProxy(callback);
    service->httpProxyThreadNeedRun_ = false;
    service->refreshInProgress_ = false;
    service->refreshCallbacks_.clear();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, PerformProxyProbeTest001, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    HttpProxy tempProxy;
    tempProxy.host_ = "http://127.0.0.1";
    tempProxy.port_ = 1;
    long code = service->PerformProxyProbe(tempProxy);
    EXPECT_EQ(code, 0);
}

HWTEST_F(NetConnServiceTest, PerformProxyProbeTest002, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    HttpProxy tempProxy;
    tempProxy.host_ = "https://127.0.0.1";
    tempProxy.port_ = 1;
    SecureData username;
    username.append("testuser", 8);
    tempProxy.username_ = username;
    SecureData password;
    password.append("testpass", 8);
    tempProxy.password_ = password;
    long code = service->PerformProxyProbe(tempProxy);
    EXPECT_EQ(code, 0);
}

HWTEST_F(NetConnServiceTest, NotifyRefreshGlobalHttpProxyResultTest001, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->refreshInProgress_ = false;
    service->NotifyRefreshGlobalHttpProxyResult(SUCCESS_CODE);
    EXPECT_FALSE(service->refreshResultReady_);
}

HWTEST_F(NetConnServiceTest, NotifyRefreshGlobalHttpProxyResultTest002, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->refreshInProgress_ = true;
    service->refreshResultReady_ = false;
    service->NotifyRefreshGlobalHttpProxyResult(SUCCESS_CODE);
    EXPECT_TRUE(service->refreshAuthSuccess_);
    EXPECT_TRUE(service->refreshResultReady_);
    service->refreshInProgress_ = false;
    service->refreshResultReady_ = false;
}

HWTEST_F(NetConnServiceTest, NotifyRefreshGlobalHttpProxyResultTest003, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->refreshInProgress_ = true;
    service->refreshResultReady_ = false;
    service->NotifyRefreshGlobalHttpProxyResult(0);
    EXPECT_FALSE(service->refreshAuthSuccess_);
    EXPECT_TRUE(service->refreshResultReady_);
    service->refreshInProgress_ = false;
    service->refreshResultReady_ = false;
}

HWTEST_F(NetConnServiceTest, WaitForNextActiveCycleTest001, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->httpProxyThreadNeedRun_ = false;
    uint32_t retryTimes = RETRY_TIMES;
    service->WaitForNextActiveCycle(retryTimes, 0);
    service->httpProxyThreadNeedRun_ = true;
    EXPECT_EQ(retryTimes, RETRY_TIMES);
}

HWTEST_F(NetConnServiceTest, WaitForNextActiveCycleTest002, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->httpProxyThreadNeedRun_ = true;
    uint32_t retryTimes = RETRY_TIMES;
    service->WaitForNextActiveCycle(retryTimes, 0);
    service->httpProxyThreadNeedRun_ = false;
    EXPECT_EQ(retryTimes, RETRY_TIMES - 1);
}

HWTEST_F(NetConnServiceTest, WaitForNextActiveCycleTest003, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->httpProxyThreadNeedRun_ = false;
    service->httpProxyThreadCv_.notify_all();
    uint32_t retryTimes = 0;
    std::thread notifier([&service]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        service->httpProxyThreadCv_.notify_all();
    });
    service->httpProxyThreadNeedRun_ = true;
    service->WaitForNextActiveCycle(retryTimes, 0);
    service->httpProxyThreadNeedRun_ = false;
    notifier.join();
    EXPECT_EQ(retryTimes, RETRY_TIMES);
}

HWTEST_F(NetConnServiceTest, WaitForNextActiveCycleTest004, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->httpProxyThreadNeedRun_ = false;
    service->httpProxyThreadCv_.notify_all();
    uint32_t retryTimes = RETRY_TIMES;
    std::thread notifier([&service]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        service->httpProxyThreadCv_.notify_all();
    });
    service->httpProxyThreadNeedRun_ = true;
    service->WaitForNextActiveCycle(retryTimes, SUCCESS_CODE);
    service->httpProxyThreadNeedRun_ = false;
    notifier.join();
    EXPECT_EQ(retryTimes, RETRY_TIMES);
}

HWTEST_F(NetConnServiceTest, PrepareRefreshGlobalHttpProxyTest001, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->lastRefreshTime_ = std::chrono::steady_clock::now();
    service->lastRefreshProxy_.SetHost(TEST_PROXY_HOST);
    service->lastRefreshProxy_.SetPort(8080);
    service->refreshInProgress_ = false;
    sptr<IRefreshHttpProxyCallback> callback = new RefreshHttpProxyCallbackStub();
    HttpProxy currentProxy;
    currentProxy.SetHost(TEST_PROXY_HOST);
    currentProxy.SetPort(8080);
    auto ret = service->PrepareRefreshGlobalHttpProxy(currentProxy, callback);
    EXPECT_EQ(ret, NET_CONN_ERR_HTTP_PROXY_INVALID);
    service->refreshInProgress_ = false;
    service->refreshCallbacks_.clear();
}

HWTEST_F(NetConnServiceTest, PrepareRefreshGlobalHttpProxyTest002, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->refreshInProgress_ = true;
    sptr<IRefreshHttpProxyCallback> callback = new RefreshHttpProxyCallbackStub();
    HttpProxy currentProxy;
    currentProxy.SetHost("different_host");
    currentProxy.SetPort(9090);
    auto ret = service->PrepareRefreshGlobalHttpProxy(currentProxy, callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
    service->refreshInProgress_ = false;
    service->refreshCallbacks_.clear();
}

HWTEST_F(NetConnServiceTest, PrepareRefreshGlobalHttpProxyTest003, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->refreshInProgress_ = false;
    service->lastRefreshTime_ = std::chrono::steady_clock::now() - std::chrono::seconds(20);
    service->lastRefreshProxy_.SetHost(TEST_PROXY_HOST);
    service->lastRefreshProxy_.SetPort(8080);
    sptr<IRefreshHttpProxyCallback> callback = new RefreshHttpProxyCallbackStub();
    HttpProxy currentProxy;
    currentProxy.SetHost(TEST_PROXY_HOST);
    currentProxy.SetPort(8080);
    auto ret = service->PrepareRefreshGlobalHttpProxy(currentProxy, callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(service->refreshInProgress_);
    service->refreshInProgress_ = false;
    service->refreshCallbacks_.clear();
}

HWTEST_F(NetConnServiceTest, ExecuteRefreshInFfrtTimeoutTest, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    service->refreshInProgress_ = true;
    service->refreshResultReady_ = false;
    sptr<IRefreshHttpProxyCallback> callback = new RefreshHttpProxyCallbackStub();
    service->refreshCallbacks_.insert(callback);
    HttpProxy currentProxy;
    currentProxy.SetHost(TEST_PROXY_HOST);
    currentProxy.SetPort(8080);
    service->ExecuteRefreshInFfrt(currentProxy);
    EXPECT_FALSE(service->refreshInProgress_);
    service->refreshCallbacks_.clear();
}

HWTEST_F(NetConnServiceTest, LoadCurrentProxyForRefreshTest001, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    int32_t userId = 0;
    service->GetActiveUserId(userId);
    HttpProxy cachedProxy;
    cachedProxy.SetHost("");
    HttpProxy currentProxy;
    service->globalHttpProxyCache_.EnsureInsert(userId, cachedProxy);
    auto ret = service->LoadCurrentProxyForRefresh(currentProxy);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetConnServiceTest, LoadCurrentProxyForRefreshTest002, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    int32_t userId = 0;
    service->GetActiveUserId(userId);
    HttpProxy cachedProxy;
    cachedProxy.SetHost(TEST_PROXY_HOST);
    cachedProxy.SetPort(8080);
    HttpProxy currentProxy;
    service->globalHttpProxyCache_.EnsureInsert(userId, cachedProxy);
    auto ret = service->LoadCurrentProxyForRefresh(currentProxy);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetConnServiceTest, LoadCurrentProxyForRefreshTest003, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    int32_t userId = 0;
    service->GetActiveUserId(userId);
    HttpProxy cachedProxy;
    cachedProxy.SetHost(TEST_PROXY_HOST);
    cachedProxy.SetPort(8080);
    SecureData userName;
    userName.append(PROXY_NAME, PROXY_NAME_SIZE);
    cachedProxy.SetUserName(userName);
    cachedProxy.SetUserId(userId);
    service->globalHttpProxyCache_.EnsureInsert(userId, cachedProxy);
    service->httpProxyThreadNeedRun_ = false;
    HttpProxy currentProxy;
    auto ret = service->LoadCurrentProxyForRefresh(currentProxy);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetConnServiceTest, LoadCurrentProxyForRefreshTest004, TestSize.Level1)
{
    auto &service = NetConnService::GetInstance();
    int32_t userId = 0;
    service->GetActiveUserId(userId);
    HttpProxy cachedProxy;
    cachedProxy.SetHost(TEST_PROXY_HOST);
    cachedProxy.SetPort(8080);
    SecureData userName;
    userName.append(PROXY_NAME, PROXY_NAME_SIZE);
    cachedProxy.SetUserName(userName);
    cachedProxy.SetUserId(userId);
    service->globalHttpProxyCache_.EnsureInsert(userId, cachedProxy);
    service->httpProxyThreadNeedRun_ = true;
    HttpProxy currentProxy;
    auto ret = service->LoadCurrentProxyForRefresh(currentProxy);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    service->httpProxyThreadNeedRun_ = false;
}

HWTEST_F(NetConnServiceTest, GetActiveUserIdTest001, TestSize.Level1)
{
    int32_t userId;
    int32_t ret = NetConnService::GetInstance()->GetActiveUserId(userId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetTest001, TestSize.Level1)
{
    std::list<int32_t> netIdList;
    int32_t ret = NetConnService::GetInstance()->GetSpecificNet(BEARER_CELLULAR, netIdList);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = NetConnService::GetInstance()->GetSpecificNet(BEARER_DEFAULT, netIdList);
    EXPECT_EQ(ret, NET_CONN_ERR_NET_TYPE_NOT_FOUND);

    ret = NetConnService::GetInstance()->GetSpecificNetByIdent(BEARER_CELLULAR, "test", netIdList);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = NetConnService::GetInstance()->GetSpecificNetByIdent(BEARER_DEFAULT, "test", netIdList);
    EXPECT_EQ(ret, NET_CONN_ERR_NET_TYPE_NOT_FOUND);

    ret = NetConnService::GetInstance()->RestrictBackgroundChanged(false);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = NetConnService::GetInstance()->RestrictBackgroundChanged(false);
    EXPECT_EQ(ret, NET_CONN_ERR_NET_NO_RESTRICT_BACKGROUND);

    NetConnService::GetInstance()->HandleDetectionResult(TEST_NOTEXISTSUPPLIER, VERIFICATION_STATE);
    NetConnService::GetInstance()->HandleDetectionResult(g_supplierId, VERIFICATION_STATE);

    std::vector<std::u16string> args;
    args.emplace_back(u"dummy data");
    ret = NetConnService::GetInstance()->Dump(SOCKET_FD, args);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = DelayedSingleton<NetConnService>::GetInstance()->Dump(SOCKET_FD, args);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetIfaceNamesTest001, TestSize.Level1)
{
    std::list<std::string> ifaceNames;
    auto ret = NetConnService::GetInstance()->GetIfaceNames(BEARER_DEFAULT, ifaceNames);
    EXPECT_EQ(ret, NET_CONN_ERR_NET_TYPE_NOT_FOUND);

    ret = NetConnService::GetInstance()->GetIfaceNames(BEARER_VPN, ifaceNames);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetIfaceNameByTypeTest001, TestSize.Level1)
{
    std::string ifaceName;
    auto ret = NetConnService::GetInstance()->GetIfaceNameByType(BEARER_DEFAULT, TEST_IDENT, ifaceName);
    EXPECT_EQ(ret, NET_CONN_ERR_NET_TYPE_NOT_FOUND);

    ret = NetConnService::GetInstance()->GetIfaceNameByType(BEARER_BLUETOOTH, TEST_IDENT, ifaceName);
    EXPECT_EQ(ret, NET_CONN_ERR_NO_SUPPLIER);

    ret = NetConnService::GetInstance()->GetIfaceNameByType(BEARER_VPN, TEST_IDENT, ifaceName);
    EXPECT_TRUE(ret == NET_CONN_ERR_NO_SUPPLIER || ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetIfaceNameIdentMapsTest001, TestSize.Level1)
{
    SafeMap<std::string, std::string> data;
    auto ret = NetConnService::GetInstance()->GetIfaceNameIdentMaps(BEARER_CELLULAR, data);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetAppNetTest001, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->SetAppNet(TEST_NETID);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RegisterNetInterfaceCallbackTest001, TestSize.Level1)
{
    sptr<INetInterfaceStateCallback> callback = nullptr;
    auto ret = NetConnService::GetInstance()->RegisterNetInterfaceCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
    ret = NetConnService::GetInstance()->UnregisterNetInterfaceCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    callback = new (std::nothrow) NetInterfaceStateCallbackStub();
    ret = NetConnService::GetInstance()->RegisterNetInterfaceCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
    ret = NetConnService::GetInstance()->UnregisterNetInterfaceCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    NetConnService::GetInstance()->interfaceStateCallback_ =
        new (std::nothrow) NetConnService::NetInterfaceStateCallback();
    ASSERT_NE(NetConnService::GetInstance()->interfaceStateCallback_, nullptr);
    NetsysController::GetInstance().RegisterCallback(NetConnService::GetInstance()->interfaceStateCallback_);

    ret = NetConnService::GetInstance()->RegisterNetInterfaceCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = NetConnService::GetInstance()->UnregisterNetInterfaceCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetNetInterfaceConfigurationTest001, TestSize.Level1)
{
    NetInterfaceConfiguration config;
    auto ret = NetConnService::GetInstance()->GetNetInterfaceConfiguration("wlan0", config);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, AddNetworkRouteTest001, TestSize.Level1)
{
    int32_t netId = 10;
    std::string ifName = "wlan0";
    std::string destination = "0.0.0.0/0";
    std::string nextHop = "0.0.0.1234";
    int32_t ret = NetConnService::GetInstance()->AddNetworkRoute(netId, ifName, destination, nextHop);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, RemoveNetworkRouteTest001, TestSize.Level1)
{
    int32_t netId = 10;
    std::string ifName = "wlan0";
    std::string destination = "0.0.0.0/0";
    std::string nextHop = "0.0.0.1234";
    int32_t ret = NetConnService::GetInstance()->RemoveNetworkRoute(netId, ifName, destination, nextHop);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, AddInterfaceAddressTest001, TestSize.Level1)
{
    std::string ifName = "wlan0";
    std::string ipAddr = "0.0.0.1";
    int32_t prefixLength = 23;
    int32_t ret = NetConnService::GetInstance()->AddInterfaceAddress(ifName, ipAddr, prefixLength);
    EXPECT_NE(NetsysController::GetInstance().netsysService_, nullptr);
}

HWTEST_F(NetConnServiceTest, DelInterfaceAddressTest001, TestSize.Level1)
{
    std::string ifName = "wlan0";
    std::string ipAddr = "0.0.0.1";
    int32_t prefixLength = 23;
    int32_t ret = NetConnService::GetInstance()->DelInterfaceAddress(ifName, ipAddr, prefixLength);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, AddStaticArpTest001, TestSize.Level1)
{
    std::string ipAddr = "192.168.1.100";
    std::string macAddr = "aa:bb:cc:dd:ee:ff";
    std::string ifName = "wlan0";
    int32_t ret = NetConnService::GetInstance()->AddStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, DelStaticArpTest001, TestSize.Level1)
{
    std::string ipAddr = "192.168.1.100";
    std::string macAddr = "aa:bb:cc:dd:ee:ff";
    std::string ifName = "wlan0";
    int32_t ret = NetConnService::GetInstance()->DelStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, AddStaticIpv6AddrTest001, TestSize.Level1)
{
    std::string ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    std::string macAddr = "aa:bb:cc:dd:ee:ff";
    std::string ifName = "chba0";
    int32_t ret = NetConnService::GetInstance()->AddStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, DelStaticIpv6AddrTest001, TestSize.Level1)
{
    std::string ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    std::string macAddr = "aa:bb:cc:dd:ee:ff";
    std::string ifName = "chba0";
    int32_t ret = NetConnService::GetInstance()->DelStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NetConnServiceBranchTest001, TestSize.Level1)
{
    NetConnService::GetInstance()->OnStart();
    EXPECT_EQ(NetConnService::GetInstance()->state_, NetConnService::STATE_RUNNING);
    NetConnService::GetInstance()->OnStop();
    EXPECT_EQ(NetConnService::GetInstance()->state_, NetConnService::STATE_STOPPED);
    bool result = NetConnService::GetInstance()->Init();
    EXPECT_FALSE(result);

    uint32_t reqId = 0;
    result = NetConnService::GetInstance()->FindSameCallback(nullptr, reqId);
    EXPECT_FALSE(result);

    sptr<NetSupplier> supplier = nullptr;
    std::shared_ptr<NetActivate> netActivateNetwork = nullptr;
    auto ret = NetConnService::GetInstance()->FindBestNetworkForRequest(supplier, netActivateNetwork);
    EXPECT_EQ(ret, ZERO_VALUE);

    NetConnService::GetInstance()->SendAllRequestToNetwork(nullptr);

    NetConnService::GetInstance()->SendRequestToAllNetwork(nullptr);

    sptr<NetLinkInfo> netLinkInfo = new (std::nothrow) NetLinkInfo();
    ASSERT_NE(netLinkInfo, nullptr);
    netLinkInfo->httpProxy_.SetHost(TEST_HOST);
    ret = NetConnService::GetInstance()->UpdateNetLinkInfo(g_supplierId, netLinkInfo);
    EXPECT_EQ(ret, NETMANAGER_ERROR);

    supplier = NetConnService::GetInstance()->FindNetSupplier(g_supplierId);
    ASSERT_NE(supplier, nullptr);

    CallbackType type = CallbackType::CALL_TYPE_LOST;
    NetConnService::GetInstance()->CallbackForSupplier(supplier, type);
    type = CallbackType::CALL_TYPE_UPDATE_CAP;
    NetConnService::GetInstance()->CallbackForSupplier(supplier, type);
    type = CallbackType::CALL_TYPE_UPDATE_LINK;
    NetConnService::GetInstance()->CallbackForSupplier(supplier, type);
    type = CallbackType::CALL_TYPE_BLOCK_STATUS;
    NetConnService::GetInstance()->CallbackForSupplier(supplier, type);

    uint32_t validType = INVALID_VALUE;
    type = static_cast<CallbackType>(validType);
    NetConnService::GetInstance()->CallbackForSupplier(supplier, type);

    ret = NetConnService::GetInstance()->RegisterNetConnCallbackAsync(nullptr, nullptr, 0, TEST_UID);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetConnServiceTest, NetConnServiceBranchTest002, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->UnregisterNetConnCallbackAsync(nullptr, TEST_UID);
    EXPECT_NE(ret, NETSYS_SUCCESS);

    sptr<NetSupplier> supplier = nullptr;
    sptr<NetSupplier> newSupplier = nullptr;
    NetConnService::GetInstance()->MakeDefaultNetWork(supplier, newSupplier);

    ret = NetConnService::GetInstance()->ActivateNetwork(nullptr, nullptr, 0, 0);
    EXPECT_NE(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NetDetectionForDnsHealthTest001, TestSize.Level1)
{
    int32_t netId = 0;
    auto ret = NetConnService::GetInstance()->GetDefaultNet(netId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    bool dnsHealthSuccess = true;
    bool dnsHealthFail = false;
    ret = NetConnService::GetInstance()->NetDetectionForDnsHealth(netId, dnsHealthSuccess);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
    ret = NetConnService::GetInstance()->NetDetectionForDnsHealth(netId, dnsHealthFail);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, FactoryResetNetworkTest001, TestSize.Level1)
{
    NetConnService::GetInstance()->netFactoryResetCallback_ =
        new (std::nothrow) NetFactoryResetCallback();
    ASSERT_NE(NetConnService::GetInstance()->netFactoryResetCallback_, nullptr);
    auto ret = NetConnService::GetInstance()->FactoryResetNetwork();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RegisterNetFactoryResetCallbackTest001, TestSize.Level1)
{
    sptr<INetFactoryResetCallback> callback = nullptr;
    auto ret = NetConnService::GetInstance()->RegisterNetFactoryResetCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    NetConnService::GetInstance()->netFactoryResetCallback_ =
        new (std::nothrow) NetFactoryResetCallback();
    ASSERT_NE(NetConnService::GetInstance()->netFactoryResetCallback_, nullptr);

    callback = new (std::nothrow) NetFactoryResetCallbackStub();
    ret = NetConnService::GetInstance()->RegisterNetFactoryResetCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NetConnServiceBranchTest003, TestSize.Level1)
{
    HttpProxy proxy;
    uint32_t supplierId = 0;
    std::string testString = "test";
    int32_t testInt = 0;
    int32_t callingUid = IPCSkeleton::GetCallingUid();
    std::set<NetCap> netCaps;
    NetConnService::GetInstance()->netConnEventHandler_ = nullptr;
    NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_BLUETOOTH, testString, netCaps, supplierId);
    NetConnService::GetInstance()->UnregisterNetSupplier(supplierId);
    NetConnService::GetInstance()->UpdateGlobalHttpProxy(proxy);
    NetConnService::GetInstance()->OnNetActivateTimeOut(nullptr);
    NetConnService::GetInstance()->UnregisterNetSupplierAsync(supplierId, true, callingUid);
    sptr<NetSupplier> supplier = nullptr;
    NetConnService::GetInstance()->CallbackForSupplier(supplier, CallbackType::CALL_TYPE_AVAILABLE);

    sptr<INetSupplierCallback> supplierCallback = nullptr;
    auto ret = NetConnService::GetInstance()->RegisterNetSupplierCallbackAsync(supplierId, supplierCallback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    ret = NetConnService::GetInstance()->RegisterNetSupplierCallback(supplierId, supplierCallback);
    EXPECT_EQ(ret, NETMANAGER_ERROR);

    sptr<INetConnCallback> callback = nullptr;
    uint32_t timeoutMS = 0;
    sptr<NetSpecifier> netSpecifier = nullptr;
    ret = NetConnService::GetInstance()->RegisterNetConnCallback(netSpecifier, callback, timeoutMS);
    EXPECT_EQ(ret, NETMANAGER_ERROR);

    ret = NetConnService::GetInstance()->RequestNetConnection(netSpecifier, callback, timeoutMS);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    ret = NetConnService::GetInstance()->UnregisterNetConnCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERROR);

    sptr<INetDetectionCallback> detectionCallback = nullptr;
    ret = NetConnService::GetInstance()->RegUnRegNetDetectionCallback(testInt, detectionCallback, false);
    EXPECT_EQ(ret, NETMANAGER_ERROR);

    ret = NetConnService::GetInstance()->UpdateNetStateForTest(netSpecifier, testInt);
    EXPECT_EQ(ret, NETMANAGER_ERROR);

    sptr<NetSupplierInfo> netSupplierInfo = nullptr;
    ret = NetConnService::GetInstance()->UpdateNetSupplierInfo(testInt, netSupplierInfo);
    EXPECT_EQ(ret, NETMANAGER_ERROR);

    sptr<NetLinkInfo> netLinkInfo = nullptr;
    ret = NetConnService::GetInstance()->UpdateNetLinkInfo(testInt, netLinkInfo);
    EXPECT_EQ(ret, NETMANAGER_ERROR);

    ret = NetConnService::GetInstance()->NetDetection(testInt);
    EXPECT_EQ(ret, NETMANAGER_ERROR);

    ret = NetConnService::GetInstance()->RestrictBackgroundChanged(false);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, NetConnServiceBranchTest004, TestSize.Level1)
{
    NetConnService::GetInstance()->RequestAllNetworkExceptDefault();

    NetConnService::NetInterfaceStateCallback stateCallback;
    std::string testString = "test";
    int32_t testInt = 0;
    auto ret = stateCallback.OnInterfaceAddressUpdated(testString, testString, testInt, testInt);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = stateCallback.OnInterfaceAddressRemoved(testString, testString, testInt, testInt);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = stateCallback.OnInterfaceAdded(testString);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = stateCallback.OnInterfaceRemoved(testString);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = stateCallback.OnInterfaceChanged(testString, false);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = stateCallback.OnInterfaceLinkStateChanged(testString, false);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = stateCallback.OnRouteChanged(false, testString, testString, testString);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    NetsysControllerCallback::DhcpResult dhcpResult;
    ret = stateCallback.OnDhcpSuccess(dhcpResult);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = stateCallback.OnBandwidthReachedLimit(testString, testString);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    sptr<INetInterfaceStateCallback> interfaceStateCallback = nullptr;
    ret = stateCallback.RegisterInterfaceCallback(interfaceStateCallback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
    ret = stateCallback.UnregisterInterfaceCallback(interfaceStateCallback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetConnServiceTest, NetConnServiceBranchTest005, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    NetHttpProxyTracker httpProxyTracker;
    std::string exclusions = "";
    std::tuple<std::vector<std::string>, std::vector<std::string>> unusedRegexLists;
    (void)service->GetPreferredRegex(unusedRegexLists);
    std::list<std::string> list = httpProxyTracker.ParseExclusionList(exclusions);
    EXPECT_TRUE(list.empty());

    std::string result = httpProxyTracker.GetExclusionsAsString(list);
    EXPECT_TRUE(result.empty());

    uint32_t supplierId = 10;
    int32_t type = 0;
    auto ret = service->RegisterSlotType(supplierId, type);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);

    std::string slotType = "";
    ret = service->GetSlotType(slotType);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    std::string url = "";
    PreferCellularType preferCellular = PreferCellularType::NOT_PREFER;
    ret = service->IsPreferCellularUrl(url, preferCellular);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    service->netFactoryResetCallback_ = nullptr;
    ret = service->FactoryResetNetwork();
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetConnServiceTest, NetConnServiceBranchTest007, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->UnregisterNetConnCallbackAsync(nullptr, TEST_UID);
    EXPECT_NE(ret, NETSYS_SUCCESS);

    sptr<NetSupplier> supplier = nullptr;
    sptr<NetSupplier> newSupplier = nullptr;
    NetConnService::GetInstance()->MakeDefaultNetWork(supplier, newSupplier);

    ret = NetConnService::GetInstance()->ActivateNetwork(nullptr, nullptr, 0, 0, REQUEST);
    EXPECT_NE(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetConnServiceTest, FindSupplierWithInternetByBearerType001, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_MMS);
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t callingUid = IPCSkeleton::GetCallingUid();
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplierAsync(NetBearType::BEARER_WIFI, TEST_IDENT,
        netCaps, supplierId, callingUid);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    std::vector<sptr<NetSupplier>> suppliers =
        NetConnService::GetInstance()->FindSupplierWithInternetByBearerType(NetBearType::BEARER_WIFI, TEST_IDENT);
    EXPECT_FALSE(suppliers.empty());
}

HWTEST_F(NetConnServiceTest, UpdateSupplierScore001, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_MMS);
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t callingUid = IPCSkeleton::GetCallingUid();
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplierAsync(NetBearType::BEARER_WIFI, TEST_IDENT,
        netCaps, supplierId, callingUid);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    NetConnService::GetInstance()->MakeDefaultNetWork(NetConnService::GetInstance()->defaultNetSupplier_,
        NetConnService::GetInstance()->netSuppliers_[supplierId]);
    ret = NetConnService::GetInstance()->UpdateSupplierScoreAsync(supplierId, QUALITY_POOR_STATE);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    auto supplier = NetConnService::GetInstance()->FindNetSupplier(supplierId);
    supplier->SetDetectionDone();
    EXPECT_EQ(supplier->GetRealScore(), supplier->GetNetScore() - DIFF_SCORE_BETWEEN_GOOD_POOR);
}

HWTEST_F(NetConnServiceTest, UpdateSupplierScore002, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_MMS);
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t callingUid = IPCSkeleton::GetCallingUid();
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplierAsync(NetBearType::BEARER_WIFI, TEST_IDENT,
        netCaps, supplierId, callingUid);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = NetConnService::GetInstance()->UpdateSupplierScoreAsync(supplierId, QUALITY_POOR_STATE);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, UpdateSupplierScore003, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_MMS);
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t callingUid = IPCSkeleton::GetCallingUid();
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplierAsync(NetBearType::BEARER_WIFI, TEST_IDENT,
        netCaps, supplierId, callingUid);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    sptr<NetLinkInfo> netLinkInfo = new (std::nothrow) NetLinkInfo();
    ASSERT_NE(netLinkInfo, nullptr);
    netLinkInfo->ifaceName_ = "wlan0";
    INetAddr netAddr;
    netAddr.type_ = INetAddr::IPV4;
    netAddr.hostName_ = "testHost";
    netLinkInfo->netAddrList_.push_back(netAddr);
    ret = NetConnService::GetInstance()->UpdateNetLinkInfoAsync(supplierId, netLinkInfo, callingUid);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = NetConnService::GetInstance()->UpdateSupplierScoreAsync(supplierId, QUALITY_POOR_STATE);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetDefaultSupplierId001, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_MMS);
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t callingUid = IPCSkeleton::GetCallingUid();
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplierAsync(NetBearType::BEARER_WIFI, TEST_IDENT,
        netCaps, supplierId, callingUid);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = NetConnService::GetInstance()->GetDefaultSupplierId(NetBearType::BEARER_WIFI, TEST_IDENT,
        supplierId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, EnableVnicNetwork001, TestSize.Level1)
{
    sptr<NetManagerStandard::NetLinkInfo> linkInfo = nullptr;
    std::set<int32_t> uids;

    linkInfo = new (std::nothrow) NetManagerStandard::NetLinkInfo();
    ASSERT_NE(linkInfo, nullptr);

    int32_t ret = NetConnService::GetInstance()->EnableVnicNetworkAsync(linkInfo, uids);
    EXPECT_EQ(ret, NET_CONN_ERR_INVALID_NETWORK);
}

HWTEST_F(NetConnServiceTest, EnableVnicNetwork002, TestSize.Level1)
{
    sptr<NetManagerStandard::NetLinkInfo> linkInfo = nullptr;
    std::set<int32_t> uids;

    linkInfo = new (std::nothrow) NetManagerStandard::NetLinkInfo();
    ASSERT_NE(linkInfo, nullptr);

    NetManagerStandard::INetAddr inetAddr;
    inetAddr.type_ = NetManagerStandard::INetAddr::IpType::IPV4;
    inetAddr.family_ = 0x01;
    inetAddr.address_ = "10.0.0.2";
    inetAddr.netMask_ = "255.255.255.0";
    inetAddr.hostName_ = "localhost";
    inetAddr.port_ = 80;
    inetAddr.prefixlen_ = 24;

    linkInfo->ifaceName_ = "vnic-tun";
    linkInfo->netAddrList_.push_back(inetAddr);
    linkInfo->mtu_ = 1500;

    int32_t ret = NetConnService::GetInstance()->EnableVnicNetworkAsync(linkInfo, uids);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, DisableVnicNetwork001, TestSize.Level1)
{
    int32_t ret = NetConnService::GetInstance()->DisableVnicNetworkAsync();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, CmdCloseSocketsUid002, TestSize.Level1)
{
    int32_t netId = 100;
    uint32_t uid = 20020157;
    int32_t ret = NetConnService::GetInstance()->CloseSocketsUid(netId, uid);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, SystemReadyTest002, TestSize.Level1)
{
    if (!NetConnService::GetInstance()->registerToService_) {
        NetConnService::GetInstance()->state_ = NetConnService::STATE_STOPPED;
    }

    NetConnService::GetInstance()->OnStart();
    int32_t ret = NetConnService::GetInstance()->SystemReady();
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, UnregisterNetSupplierTest001, TestSize.Level1)
{
    uint32_t supplierId = 0;
    NetConnService::GetInstance()->netConnEventHandler_ = nullptr;
    int32_t ret = NetConnService::GetInstance()->UnregisterNetSupplier(supplierId);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, RegisterNetSupplierCallbackAsync001, TestSize.Level1)
{
    uint32_t supplierId = -1;
    sptr<INetSupplierCallback> callback = new (std::nothrow) NetSupplierCallbackStubTestCb();
    ASSERT_NE(callback, nullptr);
    auto ret = NetConnService::GetInstance()->RegisterNetSupplierCallbackAsync(supplierId, callback);
    EXPECT_EQ(ret, NET_CONN_ERR_NO_SUPPLIER);
}

HWTEST_F(NetConnServiceTest, RequestNetConnectionAsyncTest001, TestSize.Level1)
{
    uint32_t callingUid = 1;
    sptr<NetSpecifier> netSpecifier = nullptr;
    sptr<INetConnCallback> uidCallback = nullptr;
    int32_t ret = NetConnService::GetInstance()->RequestNetConnectionAsync(netSpecifier, uidCallback, 0, callingUid);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetConnServiceTest, NetDetectionForDnsHealthSyncTest001, TestSize.Level1)
{
    int32_t netId = 1;
    bool dnsHealthSuccess = true;
    auto netConnService = std::make_shared<NetConnService>();
    int32_t ret = netConnService->NetDetectionForDnsHealthSync(netId, dnsHealthSuccess);
    EXPECT_EQ(ret, NET_DETECTION_FAIL);
    auto network = std::make_shared<Network>(netId, netId, NetBearType::BEARER_ETHERNET, nullptr);
    std::set<NetCap> netCasps;
    netConnService->netSuppliers_[99] =
        sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_ETHERNET, "", netCasps);
    netConnService->netSuppliers_[99]->SetNetwork(network);
    ret = netConnService->NetDetectionForDnsHealthSync(netId, dnsHealthSuccess);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NNetDetectionForDnsHealthSyncTest001, TestSize.Level1)
{
    int32_t netId = 1;
    bool dnsHealthSuccess = true;
    auto netConnService = std::make_shared<NetConnService>();
    int32_t ret = netConnService->NetDetectionForDnsHealthSync(netId, dnsHealthSuccess);
    EXPECT_EQ(ret, NET_DETECTION_FAIL);
    auto network = std::make_shared<Network>(netId, netId, NetBearType::BEARER_ETHERNET, nullptr);
    std::set<NetCap> netCasps;
    netConnService->netSuppliers_[99] =
        sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_ETHERNET, "", netCasps);
    netConnService->netSuppliers_[99]->SetNetwork(network);
    ret = netConnService->NetDetectionForDnsHealthSync(netId, dnsHealthSuccess);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetIfaceNameIdentMapsTest002, TestSize.Level1)
{
    SafeMap<std::string, std::string> data;
    auto ret = NetConnService::GetInstance()->GetIfaceNameIdentMaps((NetBearType)-1, data);
    EXPECT_EQ(ret, NET_CONN_ERR_NET_TYPE_NOT_FOUND);
    ret = NetConnService::GetInstance()->GetIfaceNameIdentMaps(BEARER_CELLULAR, data);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetConnServiceTest, NotFindBestSupplierTest001, TestSize.Level1)
{
    uint32_t reqId = 0;
    std::shared_ptr<NetActivate> active = nullptr;
    std::string netSupplierIdent = "test";
    const std::set<NetCap> netCaps = {NetCap::NET_CAPABILITY_SUPL};
    sptr<NetSupplier> supplier = new (std::nothrow) NetSupplier(NetBearType::BEARER_WIFI, netSupplierIdent, netCaps);
    sptr<INetConnCallback> callback = nullptr;
    NetConnService::GetInstance()->NotFindBestSupplier(reqId, active, supplier, callback);
    ASSERT_TRUE(callback == nullptr);

    callback = new (std::nothrow) NetConnCallbackStubCb();
    NetConnService::GetInstance()->NotFindBestSupplier(reqId, active, supplier, callback);
    ASSERT_TRUE(callback != nullptr);
}

HWTEST_F(NetConnServiceTest, GetDefaultHttpProxyTest003, TestSize.Level1)
{
    HttpProxy httpProxy = {"", 8080, {}};
    int32_t ret = NetConnService::GetInstance()->GetGlobalHttpProxy(httpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);

    int32_t bindNetId = 0;
    ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, httpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);

    httpProxy = {"host", 8080, {}};
    ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, httpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);

    NetConnService::GetInstance()->defaultNetSupplier_ = nullptr;
    ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, httpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);

    std::string netSupplierIdent = "test";
    const std::set<NetCap> netCaps = {NetCap::NET_CAPABILITY_SUPL};
    sptr<NetSupplier> supplier = new (std::nothrow) NetSupplier(NetBearType::BEARER_WIFI, netSupplierIdent, netCaps);
    NetConnService::GetInstance()->defaultNetSupplier_ = supplier;
    ret = NetConnService::GetInstance()->GetDefaultHttpProxy(bindNetId, httpProxy);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, IsValidDecValueTest001, TestSize.Level1)
{
    std::string inputValue = "12345678910";
    bool ret = NetConnService::GetInstance()->IsValidDecValue(inputValue);
    ASSERT_FALSE(ret);

    inputValue = "123456";
    ret = NetConnService::GetInstance()->IsValidDecValue(inputValue);
    ASSERT_TRUE(ret);

    inputValue = "6.66";
    ret = NetConnService::GetInstance()->IsValidDecValue(inputValue);
    ASSERT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, RegisterPreAirplaneCallbackTest001, TestSize.Level1)
{
    sptr<IPreAirplaneCallback> callback = nullptr;
    int32_t ret = NetConnService::GetInstance()->RegisterPreAirplaneCallback(callback);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);

    ret = NetConnService::GetInstance()->UnregisterPreAirplaneCallback(callback);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetAirplaneModeTest003, TestSize.Level1)
{
    bool state = true;
    sptr<IPreAirplaneCallback> preAirplane;
    std::map<int32_t, sptr<IPreAirplaneCallback>> preAirplaneMap{{1, preAirplane}};
    NetConnService::GetInstance()->preAirplaneCallbacks_ = preAirplaneMap;
    int32_t ret = NetConnService::GetInstance()->SetAirplaneMode(state);
    ASSERT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetConnServiceTest, NetDetectionForDnsHealthTest002, TestSize.Level1)
{
    int32_t netId = 1;
    bool dnsHealthSuccess = true;
    NetConnService::GetInstance()->Init();
    int32_t ret = NetConnService::GetInstance()->NetDetectionForDnsHealth(netId, dnsHealthSuccess);
    ASSERT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, NetConnServiceBranchTest006, TestSize.Level1)
{
    std::string addr = "addr";
    std::string ifName = "name";
    int flags = 1;
    int scope = 1;
    NetConnService::NetInterfaceStateCallback stateCallback;
    sptr<INetInterfaceStateCallback> ifaceStateCallback = nullptr;
    stateCallback.ifaceStateCallbacks_.push_back(ifaceStateCallback);

    int32_t ret = stateCallback.OnInterfaceAddressUpdated(addr, ifName, flags, scope);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    ret = stateCallback.OnInterfaceAddressRemoved(addr, ifName, flags, scope);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    ret = stateCallback.OnInterfaceAdded(addr);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    ret = stateCallback.OnInterfaceRemoved(addr);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    ret = stateCallback.OnInterfaceChanged(addr, true);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    ret = stateCallback.OnInterfaceLinkStateChanged(addr, true);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    ret = stateCallback.RegisterInterfaceCallback(ifaceStateCallback);
    ASSERT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    ifaceStateCallback = new (std::nothrow) NetInterfaceStateCallbackStub();
    NetConnService::GetInstance()->RequestAllNetworkExceptDefault();
    ret = stateCallback.RegisterInterfaceCallback(ifaceStateCallback);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, OnAddSystemAbilityTest002, TestSize.Level1)
{
    int32_t systemAbilityId = COMM_NETSYS_NATIVE_SYS_ABILITY_ID;
    std::string deviceId = "654321";
    NetConnService::GetInstance()->hasSARemoved_ = false;
    NetConnService::GetInstance()->OnAddSystemAbility(systemAbilityId, deviceId);
    ASSERT_FALSE(NetConnService::GetInstance()->hasSARemoved_);
    NetConnService::GetInstance()->OnRemoveSystemAbility(systemAbilityId, deviceId);
    ASSERT_TRUE(NetConnService::GetInstance()->hasSARemoved_);
    NetConnService::GetInstance()->OnAddSystemAbility(systemAbilityId, deviceId);
    ASSERT_FALSE(NetConnService::GetInstance()->hasSARemoved_);

    systemAbilityId = ACCESS_TOKEN_MANAGER_SERVICE_ID;
    NetConnService::GetInstance()->registerToService_ = true;
    NetConnService::GetInstance()->OnAddSystemAbility(systemAbilityId, deviceId);
    ASSERT_TRUE(NetConnService::GetInstance()->registerToService_);
    NetConnService::GetInstance()->registerToService_ = false;
    NetConnService::GetInstance()->OnAddSystemAbility(systemAbilityId, deviceId);
    ASSERT_TRUE(NetConnService::GetInstance()->registerToService_);
}

HWTEST_F(NetConnServiceTest, RegisterSlotTypeTest002, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    uint32_t supplierId = 0;
    int32_t type = 1;
    std::string netSupplierIdent = "test";
    const std::set<NetCap> netCaps = {NetCap::NET_CAPABILITY_SUPL};
    sptr<NetSupplier> supplier = new (std::nothrow) NetSupplier(NetBearType::BEARER_WIFI, netSupplierIdent, netCaps);
    std::map<uint32_t, sptr<NetSupplier>> netSupplierMap = {{1, supplier}};
    service->netSuppliers_ = netSupplierMap;
    service->netConnEventRunner_ = AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
    ASSERT_NE(service->netConnEventRunner_, nullptr);
    service->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(service->netConnEventRunner_);
    int32_t ret = service->RegisterSlotType(supplierId, type);
    EXPECT_EQ(ret, NETMANAGER_ERR_INVALID_PARAMETER);

    supplierId = 1;
    ret = service->RegisterSlotType(supplierId, type);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetSlotTypeTest001, TestSize.Level1)
{
    std::string slotType = "";
    NetConnService::GetInstance()->defaultNetSupplier_ = nullptr;
    NetConnService::GetInstance()->Init();
    int32_t ret = NetConnService::GetInstance()->GetSlotType(slotType);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    std::string netSupplierIdent = "test";
    const std::set<NetCap> netCaps = {NetCap::NET_CAPABILITY_SUPL};
    sptr<NetSupplier> supplier = new (std::nothrow) NetSupplier(NetBearType::BEARER_WIFI, netSupplierIdent, netCaps);
    NetConnService::GetInstance()->defaultNetSupplier_ = supplier;
    ret = NetConnService::GetInstance()->GetSlotType(slotType);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, OnRemoteDiedTest001, TestSize.Level1)
{
    wptr<IRemoteObject> remoteObject = nullptr;
    NetConnService::GetInstance()->OnRemoteDied(remoteObject);
    ASSERT_TRUE(remoteObject == nullptr);
}

HWTEST_F(NetConnServiceTest, DisableVnicNetworkTest001, TestSize.Level1)
{
    NetConnService::GetInstance()->netConnEventHandler_ = nullptr;
    int32_t ret = NetConnService::GetInstance()->DisableVnicNetwork();
    ASSERT_EQ(ret, NETMANAGER_ERROR);
    NetConnService::GetInstance()->Init();
    ret = NetConnService::GetInstance()->DisableVnicNetwork();
    ASSERT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, EnableDistributedClientNetTest001, TestSize.Level1)
{
    std::string virnicAddr = "127.0.0.1";
    std::string virnicName = "virnic";
    std::string iif = "iif";
    NetConnService::GetInstance()->netConnEventHandler_ = nullptr;
    int32_t ret = NetConnService::GetInstance()->EnableDistributedClientNet(virnicAddr, virnicName, iif);
    ASSERT_EQ(ret, NETMANAGER_ERROR);
    NetConnService::GetInstance()->Init();
    ret = NetConnService::GetInstance()->EnableDistributedClientNet(virnicAddr, virnicName, iif);
    ASSERT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, EnableDistributedClientNetTest002, TestSize.Level1)
{
    std::string virnicAddr = "";
    std::string virnicName = "virnic";
    std::string iif = "";
    int32_t ret = NetConnService::GetInstance()->EnableDistributedClientNetAsync(virnicAddr, virnicName, iif);
    ASSERT_EQ(ret, NET_CONN_ERR_INVALID_NETWORK);
    iif = "iif";
    ret = NetConnService::GetInstance()->EnableDistributedClientNetAsync(virnicAddr, virnicName, iif);
    ASSERT_EQ(ret, NET_CONN_ERR_INVALID_NETWORK);
    virnicAddr = "127.0.0.1";
    NetConnService::GetInstance()->netConnEventHandler_ = nullptr;
    ret = NetConnService::GetInstance()->EnableDistributedClientNetAsync(virnicAddr, virnicName, iif);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    NetConnService::GetInstance()->Init();
    ret = NetConnService::GetInstance()->EnableDistributedClientNetAsync(virnicAddr, virnicName, iif);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, EnableDistributedServerNetTest001, TestSize.Level1)
{
    std::string devIface = "devIface";
    std::string virnicAddr = "127.0.0.1";
    std::string iif = "iif";
    std::string gw = "0.0.0.0";
    NetConnService::GetInstance()->netConnEventHandler_ = nullptr;
    int32_t ret = NetConnService::GetInstance()->EnableDistributedServerNet(iif, devIface, virnicAddr, gw);
    ASSERT_EQ(ret, NETMANAGER_ERROR);
    NetConnService::GetInstance()->Init();
    ret = NetConnService::GetInstance()->EnableDistributedServerNet(iif, devIface, virnicAddr, gw);
    ASSERT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, EnableDistributedServerNetTest002, TestSize.Level1)
{
    std::string virnicAddr = "";
    std::string iif = "";
    std::string devIface = "devIface";
    std::string gw = "";
    int32_t ret = NetConnService::GetInstance()->EnableDistributedServerNetAsync(iif, devIface, virnicAddr, gw);
    ASSERT_EQ(ret, NET_CONN_ERR_INVALID_NETWORK);
    iif = "iif";
    ret = NetConnService::GetInstance()->EnableDistributedServerNetAsync(iif, devIface, virnicAddr, gw);
    ASSERT_EQ(ret, NET_CONN_ERR_INVALID_NETWORK);
    virnicAddr = "127.0.0.1";
    NetConnService::GetInstance()->netConnEventHandler_ = nullptr;
    ret = NetConnService::GetInstance()->EnableDistributedServerNetAsync(iif, devIface, virnicAddr, gw);
    ASSERT_GE(ret, NETMANAGER_ERR_OPERATION_FAILED);
    NetConnService::GetInstance()->Init();
    ret = NetConnService::GetInstance()->EnableDistributedServerNetAsync(iif, devIface, virnicAddr, gw);
    ASSERT_EQ(ret, NETMANAGER_ERR_OPERATION_FAILED);
}

HWTEST_F(NetConnServiceTest, DisableDistributedNetTest001, TestSize.Level1)
{
    bool isServer = false;
    std::string virnicName = "virnic";
    std::string dstAddr = "1.1.1.1";
    NetConnService::GetInstance()->netConnEventHandler_ = nullptr;
    int32_t ret = NetConnService::GetInstance()->DisableDistributedNet(isServer, virnicName, dstAddr);
    ASSERT_EQ(ret, NETMANAGER_ERROR);
    NetConnService::GetInstance()->Init();
    ret = NetConnService::GetInstance()->DisableDistributedNet(isServer, virnicName, dstAddr);
    ASSERT_EQ(ret, NETMANAGER_ERROR);

    NetConnService::GetInstance()->netConnEventHandler_ = nullptr;
    ret = NetConnService::GetInstance()->DisableDistributedNetAsync(isServer, virnicName, dstAddr);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    NetConnService::GetInstance()->Init();
    ret = NetConnService::GetInstance()->DisableDistributedNetAsync(isServer, virnicName, dstAddr);
    ASSERT_EQ(ret, NETMANAGER_ERR_OPERATION_FAILED);
}

HWTEST_F(NetConnServiceTest, SetInterfaceUpTest001, TestSize.Level1)
{
    std::string ifName = "wlan0";
    auto ret = NetConnService::GetInstance()->SetInterfaceUp(ifName);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetInterfaceDownTest001, TestSize.Level1)
{
    std::string ifName = "wlan0";
    auto ret = NetConnService::GetInstance()->SetInterfaceDown(ifName);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetAllInterfaceStatusTest001, TestSize.Level1)
{
    std::vector<InterfaceAdminStatus> statusList;
    auto ret = NetConnService::GetInstance()->GetAllInterfaceStatus(statusList);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    for (const auto &status : statusList) {
        EXPECT_FALSE(status.ifName.empty());
    }
}

HWTEST_F(NetConnServiceTest, MockNetsysClientInterfaceStatusTest001, TestSize.Level1)
{
    auto impl = static_cast<NetsysControllerServiceImpl *>(NetsysController::GetInstance().netsysService_.GetRefPtr());
    ASSERT_NE(impl, nullptr);

    auto &mockApi = impl->mockNetsysClient_.mockApi_;
    const bool downMockExisted = mockApi.count(MOCK_SETINTERFACEDOWN_API) > 0;
    const bool upMockExisted = mockApi.count(MOCK_SETINTERFACEUP_API) > 0;
    mockApi.insert(MOCK_SETINTERFACEDOWN_API);
    mockApi.insert(MOCK_SETINTERFACEUP_API);

    EXPECT_EQ(NetsysController::GetInstance().SetInterfaceDown(TEST_IFNAME_WIFI), NETMANAGER_SUCCESS);
    EXPECT_EQ(NetsysController::GetInstance().SetInterfaceUp(TEST_IFNAME_WIFI), NETMANAGER_SUCCESS);

    if (!downMockExisted) {
        mockApi.erase(MOCK_SETINTERFACEDOWN_API);
    }
    if (!upMockExisted) {
        mockApi.erase(MOCK_SETINTERFACEUP_API);
    }
}

namespace {
void SetupGetAllStatusMock(const sptr<NetsysNative::MockINetsysService> &mockNetsysService,
    const std::vector<std::string> &ifaceNames)
{
    EXPECT_CALL(*mockNetsysService, InterfaceGetList(::testing::_))
        .WillRepeatedly(::testing::Invoke([ifaceNames](std::vector<std::string> &list) -> int32_t {
            list = ifaceNames;
            return NETMANAGER_SUCCESS;
        }));
    EXPECT_CALL(*mockNetsysService, GetInterfaceConfig(::testing::_))
        .WillRepeatedly(::testing::Invoke([](nmd::InterfaceConfigurationParcel &cfg) -> int32_t {
            if (cfg.ifName == TEST_IFNAME_UNSUPPORTED) {
                return NETMANAGER_ERR_INVALID_INTERFACE;
            }
            if (cfg.ifName == TEST_IFNAME_ETHERNET) {
                cfg.flags = {TEST_IFACE_FLAG_UP};
            } else {
                cfg.flags = {TEST_IFACE_FLAG_BROADCAST};
            }
            return NETMANAGER_SUCCESS;
        }));
}
} // namespace

HWTEST_F(NetConnServiceTest, NetsysControllerGetAllInterfaceStatusTest001, TestSize.Level1)
{
    auto impl = static_cast<NetsysControllerServiceImpl *>(NetsysController::GetInstance().netsysService_.GetRefPtr());
    ASSERT_NE(impl, nullptr);
    ASSERT_NE(impl->netsysClient_, nullptr);
    sptr<NetsysNative::MockINetsysService> mockNetsysService = sptr<NetsysNative::MockINetsysService>::MakeSptr();
    ASSERT_NE(mockNetsysService, nullptr);

    auto originService = impl->netsysClient_->netsysNativeService_;
    impl->netsysClient_->netsysNativeService_ = mockNetsysService;
    EXPECT_EQ(NetsysController::GetInstance().MarkAdminDown(TEST_IFNAME_WIFI), NETMANAGER_SUCCESS);

    std::vector<std::string> ifaceNames = {TEST_IFNAME_ETHERNET, TEST_IFNAME_WIFI, TEST_IFNAME_UNSUPPORTED};
    SetupGetAllStatusMock(mockNetsysService, ifaceNames);

    std::vector<InterfaceAdminStatus> statusList;
    const size_t expectedStatusCount = ifaceNames.size() - TEST_UNSUPPORTED_IFACE_COUNT;
    EXPECT_EQ(NetsysController::GetInstance().GetAllInterfaceStatus(statusList), NETMANAGER_SUCCESS);
    EXPECT_EQ(statusList.size(), expectedStatusCount);
    if (statusList.size() == expectedStatusCount) {
        EXPECT_EQ(statusList[0].ifName, TEST_IFNAME_ETHERNET);
        EXPECT_TRUE(statusList[0].linkUp);
        EXPECT_FALSE(statusList[0].adminDown);
        EXPECT_EQ(statusList[1].ifName, TEST_IFNAME_WIFI);
        EXPECT_FALSE(statusList[1].linkUp);
        EXPECT_TRUE(statusList[1].adminDown);
    }

    const bool mockConfigExisted = impl->mockNetsysClient_.mockApi_.count(MOCK_GETINTERFACECONFIG_API) > 0;
    impl->mockNetsysClient_.mockApi_.insert(MOCK_GETINTERFACECONFIG_API);
    statusList.clear();
    EXPECT_EQ(NetsysController::GetInstance().GetAllInterfaceStatus(statusList), NETMANAGER_SUCCESS);
    EXPECT_EQ(statusList.size(), ifaceNames.size());

    impl->mockNetsysClient_.mockGetInterfaceConfigRet_ = NETMANAGER_ERR_OPERATION_FAILED;
    statusList.clear();
    EXPECT_EQ(NetsysController::GetInstance().GetAllInterfaceStatus(statusList), NETMANAGER_SUCCESS);
    EXPECT_TRUE(statusList.empty());
    impl->mockNetsysClient_.mockGetInterfaceConfigRet_ = NETMANAGER_SUCCESS;

    if (!mockConfigExisted) {
        impl->mockNetsysClient_.mockApi_.erase(MOCK_GETINTERFACECONFIG_API);
    }

    EXPECT_EQ(NetsysController::GetInstance().ClearAdminDown(TEST_IFNAME_WIFI), NETMANAGER_SUCCESS);
    impl->netsysClient_->netsysNativeService_ = originService;
}

HWTEST_F(NetConnServiceTest, NetsysControllerAdminDownGuardTest001, TestSize.Level1)
{
    auto impl = static_cast<NetsysControllerServiceImpl *>(NetsysController::GetInstance().netsysService_.GetRefPtr());
    ASSERT_NE(impl, nullptr);
    ASSERT_NE(impl->netsysClient_, nullptr);
    sptr<NetsysNative::MockINetsysService> mockNetsysService = sptr<NetsysNative::MockINetsysService>::MakeSptr();
    ASSERT_NE(mockNetsysService, nullptr);

    auto originService = impl->netsysClient_->netsysNativeService_;
    impl->netsysClient_->netsysNativeService_ = mockNetsysService;
    EXPECT_CALL(*mockNetsysService, SetInterfaceConfig(::testing::_))
        .WillRepeatedly(::testing::Return(NETMANAGER_SUCCESS));

    std::string adminDownIface = TEST_IFNAME_ADMIN_DOWN;
    EXPECT_EQ(NetsysController::GetInstance().MarkAdminDown(adminDownIface), NETMANAGER_SUCCESS);

    nmd::InterfaceConfigurationParcel cfg;
    cfg.ifName = adminDownIface;
    cfg.flags = {TEST_IFACE_FLAG_UP, TEST_IFACE_FLAG_BROADCAST};
    EXPECT_EQ(NetsysController::GetInstance().SetInterfaceConfig(cfg), NETMANAGER_ERR_INTERFACE_ADMIN_DOWN);

    cfg.flags = {TEST_IFACE_FLAG_BROADCAST};
    EXPECT_EQ(NetsysController::GetInstance().SetInterfaceConfig(cfg), NETMANAGER_SUCCESS);

    cfg.ifName = TEST_IFNAME_ADMIN_UP;
    cfg.flags = {TEST_IFACE_FLAG_UP};
    EXPECT_EQ(NetsysController::GetInstance().SetInterfaceConfig(cfg), NETMANAGER_SUCCESS);
    EXPECT_EQ(NetsysController::GetInstance().SetInterfaceUp(adminDownIface), NETMANAGER_ERR_INTERFACE_ADMIN_DOWN);

    EXPECT_EQ(NetsysController::GetInstance().ClearAdminDown(adminDownIface), NETMANAGER_SUCCESS);
    impl->netsysClient_->netsysNativeService_ = originService;
}

HWTEST_F(NetConnServiceTest, NetsysControllerForceSetUpBypassAdminDownTest001, TestSize.Level1)
{
    const std::string adminDownIface = TEST_IFNAME_ADMIN_DOWN;
    EXPECT_EQ(NetsysController::GetInstance().MarkAdminDown(adminDownIface), NETMANAGER_SUCCESS);
    ASSERT_TRUE(NetsysController::GetInstance().IsAdminDown(adminDownIface));
    EXPECT_EQ(NetsysController::GetInstance().SetInterfaceUp(adminDownIface), NETMANAGER_ERR_INTERFACE_ADMIN_DOWN);
    int32_t ret = NetsysController::GetInstance().ForceSetUp(adminDownIface);
    EXPECT_NE(ret, NETMANAGER_ERR_INTERFACE_ADMIN_DOWN);
    EXPECT_TRUE(NetsysController::GetInstance().IsAdminDown(adminDownIface));
    EXPECT_EQ(NetsysController::GetInstance().ClearAdminDown(adminDownIface), NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetNetInterfaceIpAddressTest001, TestSize.Level1)
{
    std::string ifName = "wlan0";
    std::string ipAddr = "0.0.0.1";
    auto ret = NetConnService::GetInstance()->SetNetInterfaceIpAddress(ifName, ipAddr);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, UpdateNetCaps001, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_MMS);
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);

    auto ret = NetConnService::GetInstance()->UpdateNetCaps(netCaps, g_supplierId);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnServiceTest, UpdateNetCaps002, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    netCaps.insert(NetCap::NET_CAPABILITY_NOT_VPN);
    std::string netConnManagerWorkThread = "NET_CONN_MANAGER_WORK_THREAD";
    NetConnService::GetInstance()->netConnEventRunner_ = AppExecFwk::EventRunner::Create(netConnManagerWorkThread);
    NetConnService::GetInstance()->netConnEventHandler_
        = std::make_shared<NetConnEventHandler>(NetConnService::GetInstance()->netConnEventRunner_);
        
    auto ret = NetConnService::GetInstance()->UpdateNetCaps(netCaps, g_supplierId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}


HWTEST_F(NetConnServiceTest, SendHttpProxyChangeBroadcast001, TestSize.Level1)
{
    NetHttpProxyTracker httpProxyTracker;
    HttpProxy httpProxy;
    httpProxy.SetPort(0);
    httpProxyTracker.ReadFromSettingsData(httpProxy);
    NetConnService::GetInstance()->SendHttpProxyChangeBroadcast(httpProxy);
    int32_t userId;
    int32_t ret = NetConnService::GetInstance()->GetActiveUserId(userId);
    if (ret == NETMANAGER_SUCCESS) {
        NetConnService::GetInstance()->SendHttpProxyChangeBroadcast(httpProxy);
        EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    }
}

HWTEST_F(NetConnServiceTest, SetPacUrlTest001, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->SetPacUrl("text");
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetPacUrlTest001, TestSize.Level1)
{
    std::string pacUrl;
    auto ret = NetConnService::GetInstance()->GetPacUrl(pacUrl);
    ASSERT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetAppIsFrozenedTest001, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->SetAppIsFrozened(20020177, true);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetAppIsFrozenedTest002, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->SetAppIsFrozened(20020177, false);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, EnableAppFrozenedCallbackLimitationTest001, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->EnableAppFrozenedCallbackLimitation(true);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, SetReuseSupplierIdTest001, TestSize.Level1)
{
    uint32_t supplierId = 1004;
    uint32_t reuseSupplierId = 1008;
    bool add = false;
    auto ret = NetConnService::GetInstance()->SetReuseSupplierId(supplierId, reuseSupplierId, add);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    supplierId = -1;
    ret = NetConnService::GetInstance()->SetReuseSupplierId(supplierId, reuseSupplierId, add);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, ReplaceUserIdForUriTest001, TestSize.Level1)
{
    NetHttpProxyTracker httpProxyTracker;
    const char *uri = "";
    int32_t userId = 123;
    auto ret = httpProxyTracker.ReplaceUserIdForUri(uri, userId);
    EXPECT_EQ(ret, "");
}

HWTEST_F(NetConnServiceTest, QueryTraceRouteTest001, TestSize.Level1)
{
    const std::string destination = "www.text.com";
    int32_t maxJumpNumber = 30;
    int32_t packetsType = 1;
    std::string traceRouteInfo = "";
    auto ret = NetConnService::GetInstance()->QueryTraceRoute(destination, maxJumpNumber,
        packetsType, traceRouteInfo, true);
    EXPECT_EQ("", traceRouteInfo);
}

HWTEST_F(NetConnServiceTest, QueryTraceRouteTest002, TestSize.Level1)
{
    const std::string destination = "test";
    int32_t maxJumpNumber = 30;
    int32_t packetsType = 1;
    std::string traceRouteInfo = "";
    auto ret = NetConnService::GetInstance()->QueryTraceRoute(destination, maxJumpNumber,
        packetsType, traceRouteInfo, true);
    EXPECT_EQ("", traceRouteInfo);
}

HWTEST_F(NetConnServiceTest, OnReceiveEventTest001, TestSize.Level1)
{
    EventFwk::CommonEventData data;
    EventFwk::Want want;
    want.SetAction("usual.event.USER_SWITCHED");
    data.SetWant(want);
    NetConnService::GetInstance()->OnReceiveEvent(data);
    EXPECT_TRUE(NetConnService::GetInstance()->isDataShareReady_);
}

HWTEST_F(NetConnServiceTest, OnReceiveEventTest002, TestSize.Level1)
{
    EventFwk::CommonEventData data;
    EventFwk::Want want;
    want.SetAction("usual.event.DATA_SHARE_READY");
    data.SetWant(want);
    NetConnService::GetInstance()->OnReceiveEvent(data);
    EXPECT_TRUE(NetConnService::GetInstance()->isDataShareReady_);
}

HWTEST_F(NetConnServiceTest, OnReceiveEventTest003, TestSize.Level1)
{
    EventFwk::CommonEventData data;
    EventFwk::Want want;
    want.SetAction("usual.event.POWER_MANAGER_STATE_CHANGED");
    data.SetWant(want);
    NetConnService::GetInstance()->OnReceiveEvent(data);
    EXPECT_TRUE(NetConnService::GetInstance()->isDataShareReady_);
}

HWTEST_F(NetConnServiceTest, OnReceiveEventTest004, TestSize.Level1)
{
    EventFwk::CommonEventData data;
    EventFwk::Want want;
    want.SetAction("usual.event.SCREEN_OFF");
    data.SetWant(want);
    NetConnService::GetInstance()->OnReceiveEvent(data);
    EXPECT_TRUE(NetConnService::GetInstance()->isDataShareReady_);
}

HWTEST_F(NetConnServiceTest, OnReceiveEventTest005, TestSize.Level1)
{
    EventFwk::CommonEventData data;
    EventFwk::Want want;
    want.SetAction("usual.event.SCREEN_ON");
    data.SetWant(want);
    NetConnService::GetInstance()->OnReceiveEvent(data);
    EXPECT_TRUE(NetConnService::GetInstance()->isDataShareReady_);
}

HWTEST_F(NetConnServiceTest, RegUnRegisterNetProbeCallback001, TestSize.Level1)
{
    int32_t testNetId = 9999;
    std::shared_ptr<IDualStackProbeCallback> cb = nullptr;
    auto ret = NetConnService::GetInstance()->RegUnRegisterNetProbeCallback(testNetId, cb, false);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RegUnRegisterNetProbeCallback002, TestSize.Level1)
{
    int32_t testNetId = 9999;
    std::shared_ptr<IDualStackProbeCallback> cb = std::make_shared<NetProbeCallbackTest>();
    auto ret = NetConnService::GetInstance()->RegUnRegisterNetProbeCallback(testNetId, cb, false);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, RegUnRegisterNetProbeCallback003, TestSize.Level1)
{
    int32_t testNetId = 999;
    auto netConnService = std::make_shared<NetConnService>();
    auto network = std::make_shared<Network>(testNetId, testNetId, NetBearType::BEARER_ETHERNET, nullptr);
    std::set<NetCap> netCasps;
    netConnService->netSuppliers_[99] =
        sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_ETHERNET, "", netCasps);
    netConnService->netSuppliers_[99]->SetNetwork(network);
    std::shared_ptr<IDualStackProbeCallback> cb = std::make_shared<NetProbeCallbackTest>();
    auto ret = netConnService->RegUnRegisterNetProbeCallback(testNetId, cb, true);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = netConnService->RegUnRegisterNetProbeCallback(testNetId, cb, false);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NetProbe001, TestSize.Level1)
{
    int32_t testNetId = 9999;
    auto ret = NetConnService::GetInstance()->DualStackProbe(testNetId);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NetProbe002, TestSize.Level1)
{
    int32_t testNetId = 9999;
    auto netConnService = std::make_shared<NetConnService>();
    auto ret = netConnService->DualStackProbe(testNetId);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NetProbe003, TestSize.Level1)
{
    int32_t testNetId = 100;
    auto ret = NetConnService::GetInstance()->DualStackProbe(testNetId);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NetProbe004, TestSize.Level1)
{
    int32_t netId;
    NetConnService::GetInstance()->GetDefaultNet(netId);
    auto ret = NetConnService::GetInstance()->DualStackProbe(netId);
    EXPECT_NE(netId, 0);
}

HWTEST_F(NetConnServiceTest, UpdateNetProbeTime001, TestSize.Level1)
{
    int32_t testProbeTime = 5 * 1000;
    int32_t supplierId = 9999;
    auto netConnService = std::make_shared<NetConnService>();
    auto ret = netConnService->UpdateDualStackProbeTime(testProbeTime);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    netConnService->netSuppliers_[supplierId] = nullptr;
    ret = netConnService->UpdateDualStackProbeTime(testProbeTime);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetIpNeighTableTest001, TestSize.Level1)
{
    std::vector<NetIpMacInfo> ipMacInfo;
    auto ret = NetConnService::GetInstance()->GetIpNeighTable(ipMacInfo);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, CreateVlanTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    auto netConnService = std::make_shared<NetConnService>();
    auto ret = netConnService->CreateVlan(ifName, vlanId);
    EXPECT_TRUE(ret == NETMANAGER_ERR_OPERATION_FAILED || ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, DestroyVlanTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    auto netConnService = std::make_shared<NetConnService>();
    auto ret = netConnService->DestroyVlan(ifName, vlanId);
    EXPECT_TRUE(ret == NETMANAGER_ERR_OPERATION_FAILED || ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, AddVlanIpTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    std::string ip = "192.148.1.1";
    uint32_t mask = 24;
    auto netConnService = std::make_shared<NetConnService>();
    auto ret = netConnService->AddVlanIp(ifName, vlanId, ip, mask);
    EXPECT_TRUE(ret == NETMANAGER_ERR_OPERATION_FAILED || ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, DeleteVlanIpTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    std::string ip = "192.148.1.1";
    uint32_t mask = 24;
    auto netConnService = std::make_shared<NetConnService>();
    auto ret = netConnService->DeleteVlanIp(ifName, vlanId, ip, mask);
    EXPECT_TRUE(ret == NETMANAGER_ERR_ADDR_NOT_FOUND || ret == NETMANAGER_ERR_OPERATION_FAILED ||
                ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetConnectOwnerUidTest001, TestSize.Level1)
{
    int32_t uid = 0;
    NetConnInfo info;
    info.protocolType_ = IPPROTO_TCP;
    info.family_ = NetConnInfo::Family::IPv4;
    info.localAddress_ = "192.168.1.100";
    info.localPort_ = 1111;
    info.remoteAddress_ = "192.168.1.200";
    info.remotePort_ = 2222;
    auto ret = NetConnService::GetInstance()->GetConnectOwnerUid(info, uid);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, GetSystemNetPortStatesTest001, TestSize.Level1)
{
    NetPortStatesInfo netPortStatesInfo;
    auto ret = NetConnService::GetInstance()->GetSystemNetPortStates(netPortStatesInfo);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, FindProxyForURL001, TestSize.Level1)
{
    std::string url = "";
    std::string host = "";
    std::string proxy = "11";
    NetConnService::GetInstance()->FindProxyForURL(url, host, proxy);
    EXPECT_TRUE(proxy.empty());
}

HWTEST_F(NetConnServiceTest, FindProxyForURL002, TestSize.Level1)
{
    std::string url = "http://127.0.0.1:3888/test";
    std::string host = "";
    std::string proxy = "11";
    NetConnService::GetInstance()->FindProxyForURL(url, host, proxy);
    EXPECT_TRUE(host.empty());
}

HWTEST_F(NetConnServiceTest, IsPreferCellularUrlTest001, TestSize.Level1) {
    std::string url = "https://rcs.cmpassport.com";
    PreferCellularType preferCellular = PreferCellularType::NOT_PREFER;
    auto ret = NetConnService::GetInstance()->IsPreferCellularUrl(url, preferCellular);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(preferCellular != PreferCellularType::END);
}

HWTEST_F(NetConnServiceTest, IsPreferCellularUrlTest002, TestSize.Level1) {
    std::string url = "https://example.ctm.net";
    PreferCellularType preferCellular = PreferCellularType::NOT_PREFER;
    auto ret = NetConnService::GetInstance()->IsPreferCellularUrl(url, preferCellular);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(preferCellular != PreferCellularType::END);
}

HWTEST_F(NetConnServiceTest, IsPreferCellularUrlTest003, TestSize.Level1) {
    std::string url = "https://exampleasjfaspoifqanfakjb";
    PreferCellularType preferCellular = PreferCellularType::NOT_PREFER;
    auto ret = NetConnService::GetInstance()->IsPreferCellularUrl(url, preferCellular);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(preferCellular != PreferCellularType::END);
}

HWTEST_F(NetConnServiceTest, IsInPreferredListTest001, TestSize.Level1) {
    std::string hostName = "example.com";
    std::vector<std::regex> regexList = {std::regex("^example\\.[a-z]{2,}$"), std::regex("^test\\.[a-z]{2,}$")};
    auto ret = NetConnService::GetInstance()->IsInPreferredList(hostName, regexList);
    EXPECT_TRUE(ret);
}

HWTEST_F(NetConnServiceTest, IsInPreferredListTest002, TestSize.Level1) {
    std::string hostName = "example.org";
    std::vector<std::regex> regexList = {std::regex("^example\\.[a-z]{2,}$"), std::regex("^test\\.[a-z]{2,}$")};
    auto ret = NetConnService::GetInstance()->IsInPreferredList(hostName, regexList);
    EXPECT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, IsInPreferredListTest003, TestSize.Level1) {
    std::string hostName = "example.com";
    std::vector<std::regex> regexList = {};
    auto ret = NetConnService::GetInstance()->IsInPreferredList(hostName, regexList);
    EXPECT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, IsInPreferredListTest004, TestSize.Level1) {
    std::string hostName = "";
    std::vector<std::regex> regexList = {std::regex("^example\\.[a-z]{2,}$"), std::regex("^test\\.[a-z]{2,}$")};
    auto ret = NetConnService::GetInstance()->IsInPreferredList(hostName, regexList);
    EXPECT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, IsInPreferredListTest005, TestSize.Level1) {
    std::string hostName = "example.com";
    std::vector<std::string> patterns = {"invalid[regex", "another[invalid[regex"};
    auto compiled = NetConnService::GetInstance()->CompilePreferredRegexList(patterns);
    EXPECT_TRUE(compiled.empty());
    auto ret = NetConnService::GetInstance()->IsInPreferredList(hostName, compiled);
    EXPECT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, IsInPreferredListTest006, TestSize.Level1) {
    std::string hostName = "example.com";
    std::string oversizedPattern(257, 'a');
    std::vector<std::string> patterns = {"^example\\.[a-z]{2,}$", oversizedPattern};
    auto compiled = NetConnService::GetInstance()->CompilePreferredRegexList(patterns);
    ASSERT_EQ(compiled.size(), 1);
    auto ret = NetConnService::GetInstance()->IsInPreferredList(hostName, compiled);
    EXPECT_TRUE(ret);
}

HWTEST_F(NetConnServiceTest, IsInPreferredListTest007, TestSize.Level1) {
    std::string hostName = "example.com";
    std::string maxLengthPattern(256, 'a');
    std::vector<std::string> patterns = {maxLengthPattern};
    auto compiled = NetConnService::GetInstance()->CompilePreferredRegexList(patterns);
    ASSERT_EQ(compiled.size(), 1);
    auto ret = NetConnService::GetInstance()->IsInPreferredList(hostName, compiled);
    EXPECT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, IsInPreferredListTest008, TestSize.Level1) {
    std::string hostName = "example.com";
    std::vector<std::string> patterns = {std::string("inv\0alid[", 9), "^example\\.[a-z]{2,}$"};
    auto compiled = NetConnService::GetInstance()->CompilePreferredRegexList(patterns);
    ASSERT_EQ(compiled.size(), 1);
    auto ret = NetConnService::GetInstance()->IsInPreferredList(hostName, compiled);
    EXPECT_TRUE(ret);
}

HWTEST_F(NetConnServiceTest, UpdateUidDeadFlowResetTest001, TestSize.Level1)
{
    std::vector<std::string> bundleNameVec;
    bundleNameVec.push_back("com.test.bundle1");
    bundleNameVec.push_back("com.test.bundle2");
    int32_t ret = NetConnService::GetInstance()->UpdateUidDeadFlowReset(bundleNameVec);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, UpdateUidDeadFlowResetTest002, TestSize.Level1)
{
    std::vector<std::string> bundleNameVec;
    int32_t ret = NetConnService::GetInstance()->UpdateUidDeadFlowReset(bundleNameVec);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, IsDeadFlowResetTargetBundleTest001, TestSize.Level1)
{
    std::vector<std::string> bundleNameVec;
    bundleNameVec.push_back("com.test.target");
    bundleNameVec.push_back("com.test.other");
    int32_t ret = NetConnService::GetInstance()->UpdateUidDeadFlowReset(bundleNameVec);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    bool flag = false;
    ret = NetConnService::GetInstance()->IsDeadFlowResetTargetBundle("com.test.target", flag);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(flag);
}

HWTEST_F(NetConnServiceTest, IsDeadFlowResetTargetBundleTest002, TestSize.Level1)
{
    std::vector<std::string> bundleNameVec;
    bundleNameVec.push_back("com.test.bundle1");
    int32_t ret = NetConnService::GetInstance()->UpdateUidDeadFlowReset(bundleNameVec);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    bool flag = false;
    ret = NetConnService::GetInstance()->IsDeadFlowResetTargetBundle("com.test.notexist", flag);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_FALSE(flag);
}

HWTEST_F(NetConnServiceTest, IsDeadFlowResetTargetBundleTest003, TestSize.Level1)
{
    std::vector<std::string> bundleNameVec;
    int32_t ret = NetConnService::GetInstance()->UpdateUidDeadFlowReset(bundleNameVec);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    bool flag = false;
    ret = NetConnService::GetInstance()->IsDeadFlowResetTargetBundle("com.test.empty", flag);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_FALSE(flag);
}

HWTEST_F(NetConnServiceTest, IsDeadFlowResetTargetBundleTest004, TestSize.Level1)
{
    bool flag = false;
    int32_t ret = NetConnService::GetInstance()->IsDeadFlowResetTargetBundle("", flag);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_FALSE(flag);
}

HWTEST_F(NetConnServiceTest, DecreaseNetActivates001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    netConnService->DecreaseNetActivates(1099, callback);
    EXPECT_TRUE(netConnService->netUidActivates_.empty());
}

HWTEST_F(NetConnServiceTest, DecreaseNetActivates002, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    sptr<INetConnCallback> callback1 = sptr<NetConnCallbackStubCb>::MakeSptr();
    sptr<INetConnCallback> callback2 = sptr<NetConnCallbackStubCb>::MakeSptr();
    sptr<NetSpecifier> netSpecifier = nullptr;
    auto active1 = netConnService->CreateNetActivateRequest(netSpecifier, callback1, 0, 0, 1099);
    auto active2 = netConnService->CreateNetActivateRequest(netSpecifier, callback2, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active1);
    netConnService->netUidActivates_[1099].push_back(active2);
    netConnService->DecreaseNetActivates(1099, callback2);
    EXPECT_EQ(netConnService->netUidActivates_.size(), 1);
}

HWTEST_F(NetConnServiceTest, DecreaseNetActivates003, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    netConnService->netUidActivates_[1099].push_back(nullptr);
    netConnService->DecreaseNetActivates(1099, callback);
    EXPECT_FALSE(netConnService->netUidActivates_.empty());
}

HWTEST_F(NetConnServiceTest, DecreaseNetActivates004, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    sptr<NetSpecifier> netSpecifier = sptr<NetSpecifier>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, nullptr, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active);
    netConnService->DecreaseNetActivates(1099, callback);
    EXPECT_FALSE(netConnService->netUidActivates_.empty());
}

HWTEST_F(NetConnServiceTest, ActivateNetwork001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    netConnService->controlFunc_ = [](const NetRequest &netRequest) -> bool { return true; };
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    sptr<NetSpecifier> netSpecifier = sptr<NetSpecifier>::MakeSptr();
    auto ret = netConnService->ActivateNetwork(netSpecifier, callback, 0, 0, 0);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, OnNetActivateTimeOut001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    netConnService->OnNetActivateTimeOut(nullptr);
    EXPECT_EQ(netConnService->netConnEventHandler_, nullptr);
}

HWTEST_F(NetConnServiceTest, OnNetActivateTimeOut002, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    sptr<NetSpecifier> netSpecifier = nullptr;
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netConnService->OnNetActivateTimeOut(active);
    EXPECT_EQ(netConnService->netConnEventHandler_, nullptr);
}

HWTEST_F(NetConnServiceTest, OnNetActivateTimeOut003, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    netConnService->netConnEventRunner_ = AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
    ASSERT_NE(netConnService->netConnEventRunner_, nullptr);
    netConnService->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(netConnService->netConnEventRunner_);
    netConnService->OnNetActivateTimeOut(nullptr);
    EXPECT_NE(netConnService->netConnEventHandler_, nullptr);
}

HWTEST_F(NetConnServiceTest, OnNetActivateTimeOut004, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    netConnService->netConnEventRunner_ = AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
    ASSERT_NE(netConnService->netConnEventRunner_, nullptr);
    netConnService->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(netConnService->netConnEventRunner_);
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    sptr<NetSpecifier> netSpecifier = nullptr;
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netConnService->OnNetActivateTimeOut(active);
    EXPECT_NE(netConnService->netConnEventHandler_, nullptr);
}

HWTEST_F(NetConnServiceTest, OnNetActivateTimeOut005, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    netConnService->netConnEventRunner_ = AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
    ASSERT_NE(netConnService->netConnEventRunner_, nullptr);
    netConnService->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(netConnService->netConnEventRunner_);
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    sptr<NetSpecifier> netSpecifier = nullptr;
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    std::set<NetCap> netCasps;
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_ETHERNET, "", netCasps);
    active->SetServiceSupply(netSupplier);
    netConnService->OnNetActivateTimeOut(active);
    EXPECT_NE(netConnService->netConnEventHandler_, nullptr);
    EXPECT_TRUE(netSupplier->requestList_.empty());
}

HWTEST_F(NetConnServiceTest, FindSameCallback001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    uint32_t reqId = 0;
    NetConnService::RegisterType registerType = NetConnService::RegisterType::INVALIDTYPE;
    uint32_t uid = 0;
    netConnService->netUidActivates_[1099].push_back(nullptr);
    sptr<NetSpecifier> netSpecifier = nullptr;
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active);
    bool ret = netConnService->FindSameCallback(callback, reqId, registerType, uid);
    EXPECT_EQ(uid, 1099);
    EXPECT_EQ(reqId, active->GetRequestId());
    EXPECT_TRUE(ret);
}

HWTEST_F(NetConnServiceTest, FindSameCallback002, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    uint32_t reqId = 0;
    NetConnService::RegisterType registerType = NetConnService::RegisterType::INVALIDTYPE;
    uint32_t uid = 0;
    sptr<NetSpecifier> netSpecifier = nullptr;
    auto active1 = netConnService->CreateNetActivateRequest(netSpecifier, nullptr, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active1);
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active2 = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active2);
    bool ret = netConnService->FindSameCallback(callback, reqId, registerType, uid);
    EXPECT_EQ(uid, 1099);
    EXPECT_EQ(reqId, active2->GetRequestId());
    EXPECT_TRUE(ret);
}

HWTEST_F(NetConnServiceTest, FindSameCallback003, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    uint32_t reqId = 0;
    NetConnService::RegisterType registerType = NetConnService::RegisterType::INVALIDTYPE;
    uint32_t uid = 0;
    sptr<NetSpecifier> netSpecifier = nullptr;
    sptr<INetConnCallback> callback1 = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active1 = netConnService->CreateNetActivateRequest(netSpecifier, callback1, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active1);
    sptr<INetConnCallback> callback2 = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active2 = netConnService->CreateNetActivateRequest(netSpecifier, callback2, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active2);
    bool ret = netConnService->FindSameCallback(callback2, reqId, registerType, uid);
    EXPECT_EQ(uid, 1099);
    EXPECT_EQ(reqId, active2->GetRequestId());
    EXPECT_TRUE(ret);
}

HWTEST_F(NetConnServiceTest, FindSameCallback004, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    uint32_t reqId = 0;
    NetConnService::RegisterType registerType = NetConnService::RegisterType::INVALIDTYPE;
    uint32_t uid = 0;
    sptr<NetSpecifier> netSpecifier = nullptr;
    sptr<INetConnCallback> callback1 = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active2 = netConnService->CreateNetActivateRequest(netSpecifier, callback1, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(nullptr);
    sptr<INetConnCallback> callback2 = sptr<NetConnCallbackStubCb>::MakeSptr();
    bool ret = netConnService->FindSameCallback(callback2, reqId, registerType, uid);
    EXPECT_EQ(uid, 0);
    EXPECT_EQ(reqId, 0);
    EXPECT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, FindBestNetworkForAllRequest001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    netConnService->netUidActivates_[1099].push_back(nullptr);
    netConnService->FindBestNetworkForAllRequest();
    EXPECT_EQ(netConnService->netUidActivates_.size(), 1);
}

HWTEST_F(NetConnServiceTest, FindBestNetworkForAllRequest002, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_ETHERNET, "Test", netCaps);
    auto network = std::make_shared<Network>(100, 1000, NetBearType::BEARER_ETHERNET, nullptr);
    network->UpdateNetConnState(NET_CONN_STATE_CONNECTED);
    netSupplier->SetNetwork(network);
    netConnService->netSuppliers_.emplace(1000, netSupplier);
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active);
    netConnService->FindBestNetworkForAllRequest();
    EXPECT_EQ(netConnService->netUidActivates_.size(), 1);
    EXPECT_EQ(active->GetServiceSupply(), netSupplier);
}

HWTEST_F(NetConnServiceTest, FindBestNetworkForAllRequest003, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_ETHERNET, "Test", netCaps);
    auto network = std::make_shared<Network>(100, 1000, NetBearType::BEARER_ETHERNET, nullptr);
    network->UpdateNetConnState(NET_CONN_STATE_CONNECTED);
    netSupplier->SetNetwork(network);
    netConnService->netSuppliers_.emplace(1000, netSupplier);
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    auto callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    active->SetServiceSupply(netSupplier);
    netConnService->netUidActivates_[1099].push_back(active);
    netConnService->FindBestNetworkForAllRequest();
    EXPECT_EQ(netConnService->netUidActivates_.size(), 1);
    EXPECT_EQ(active->GetServiceSupply(), netSupplier);
}

HWTEST_F(NetConnServiceTest, FindBestNetworkForAllRequest004, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSupplier1 = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_ETHERNET, "Test", netCaps);
    auto netSupplier2 = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_ETHERNET, "Test", netCaps);
    netSupplier1->isAcceptUnvaliad = true;
    netSupplier2->netScore_ = 0;
    auto network = std::make_shared<Network>(100, 1000, NetBearType::BEARER_ETHERNET, nullptr);
    network->UpdateNetConnState(NET_CONN_STATE_CONNECTED);
    netSupplier1->SetNetwork(network);
    netConnService->netSuppliers_.emplace(1000, netSupplier1);
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    auto callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    active->SetServiceSupply(netSupplier2);
    netConnService->netUidActivates_[1099].push_back(active);
    netConnService->FindBestNetworkForAllRequest();
    EXPECT_EQ(netConnService->netUidActivates_.size(), 1);
    EXPECT_EQ(active->GetServiceSupply(), netSupplier1);
}

HWTEST_F(NetConnServiceTest, RequestAllNetworkExceptDefault001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    netConnService->defaultNetSupplier_ = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_ETHERNET, "Test", netCaps);
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    netConnService->defaultNetActivate_  = netConnService->CreateNetActivateRequest(netSpecifier, nullptr, 0, 0, 1099);
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    netSupplier->isAcceptUnvaliad = true;
    netConnService->netSuppliers_.emplace(1000, netSupplier);
    EXPECT_TRUE(netSupplier->requestList_.empty());
    netConnService->RequestAllNetworkExceptDefault();
    EXPECT_FALSE(netSupplier->requestList_.empty());
}

HWTEST_F(NetConnServiceTest, SendAllRequestToNetwork001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    netConnService->netUidActivates_[1099].push_back(nullptr);
    auto netSpecifier1 = sptr<NetSpecifier>::MakeSptr();
    netSpecifier1->SetCapability(NET_CAPABILITY_INTERNET);
    netSpecifier1->SetType(BEARER_ETHERNET);
    auto callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active1 = netConnService->CreateNetActivateRequest(netSpecifier1, callback, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active1);
    auto netSpecifier2 = sptr<NetSpecifier>::MakeSptr();
    netSpecifier2->SetCapability(NET_CAPABILITY_INTERNET);
    netSpecifier2->SetType(BEARER_WIFI);
    auto active2 = netConnService->CreateNetActivateRequest(netSpecifier2, callback, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active2);
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    EXPECT_TRUE(netSupplier->requestList_.empty());
    netConnService->SendAllRequestToNetwork(netSupplier);
    EXPECT_FALSE(netSupplier->requestList_.empty());
}

HWTEST_F(NetConnServiceTest, CallbackForSupplier001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    netSpecifier->SetType(BEARER_WIFI);
    auto callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netActivates.push_back(active);
    netConnService->netUidActivates_.emplace(1099, netActivates);
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    netConnService->CallbackForSupplier(netSupplier, CALL_TYPE_AVAILABLE);
    EXPECT_FALSE(netSupplier->HasBestRequest(active->GetRequestId()));
    EXPECT_NE(active->GetNetCallback(), nullptr);
}

HWTEST_F(NetConnServiceTest, CallbackForSupplier002, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    netSpecifier->SetType(BEARER_WIFI);
    sptr<NetConnCallbackStubCb> callback = nullptr;
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netActivates.push_back(active);
    netConnService->netUidActivates_.emplace(1099, netActivates);
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    netConnService->CallbackForSupplier(netSupplier, CALL_TYPE_AVAILABLE);
    EXPECT_FALSE(netSupplier->HasBestRequest(active->GetRequestId()));
    EXPECT_EQ(active->GetNetCallback(), nullptr);
}

HWTEST_F(NetConnServiceTest, CallbackForSupplier003, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    netSpecifier->SetType(BEARER_WIFI);
    sptr<NetConnCallbackStubCb> callback = nullptr;
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netActivates.push_back(active);
    netConnService->netUidActivates_.emplace(1099, netActivates);
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    netSupplier->AddBestRequest(active->GetRequestId());
    netConnService->CallbackForSupplier(netSupplier, CALL_TYPE_AVAILABLE);
    EXPECT_TRUE(netSupplier->HasBestRequest(active->GetRequestId()));
    EXPECT_EQ(active->GetNetCallback(), nullptr);
}

HWTEST_F(NetConnServiceTest, CallbackForSupplier004, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    netSpecifier->SetType(BEARER_WIFI);
    auto callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netActivates.push_back(active);
    netConnService->netUidActivates_.emplace(1099, netActivates);
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    netSupplier->AddBestRequest(active->GetRequestId());
    netConnService->CallbackForSupplier(netSupplier, CALL_TYPE_LOST);
    EXPECT_TRUE(netSupplier->HasBestRequest(active->GetRequestId()));
    EXPECT_NE(active->GetNetCallback(), nullptr);
    EXPECT_FALSE(netConnService->FindNotifyLostDelayCache(netSupplier->GetNetId()));
    EXPECT_FALSE(netConnService->CheckNotifyLostDelay(active, netSupplier->GetNetId(), CALL_TYPE_LOST));
}

HWTEST_F(NetConnServiceTest, CallbackForSupplier005, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    netSpecifier->SetType(BEARER_WIFI);
    auto callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netActivates.push_back(active);
    netConnService->netUidActivates_.emplace(1099, netActivates);
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    netSupplier->AddBestRequest(active->GetRequestId());
    netConnService->notifyLostDelayCache_.EnsureInsert(0, true);
    netConnService->CallbackForSupplier(netSupplier, CALL_TYPE_LOST);
    EXPECT_TRUE(netSupplier->HasBestRequest(active->GetRequestId()));
    EXPECT_NE(active->GetNetCallback(), nullptr);
    EXPECT_TRUE(netConnService->FindNotifyLostDelayCache(netSupplier->GetNetId()));
    EXPECT_FALSE(netConnService->CheckNotifyLostDelay(active, netSupplier->GetNetId(), CALL_TYPE_LOST));
}

HWTEST_F(NetConnServiceTest, CallbackForSupplier006, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    netSpecifier->SetType(BEARER_WIFI);
    auto callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netActivates.push_back(active);
    netConnService->netUidActivates_.emplace(1099, netActivates);
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    netSupplier->AddBestRequest(active->GetRequestId());
    netConnService->netConnEventRunner_ = AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
    ASSERT_NE(netConnService->netConnEventRunner_, nullptr);
    netConnService->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(netConnService->netConnEventRunner_);
    netConnService->uidLostDelaySet_.insert(active->GetUid());
    netConnService->CallbackForSupplier(netSupplier, CALL_TYPE_LOST);
    EXPECT_TRUE(netSupplier->HasBestRequest(active->GetRequestId()));
    EXPECT_NE(active->GetNetCallback(), nullptr);
    EXPECT_FALSE(netConnService->FindNotifyLostDelayCache(netSupplier->GetNetId()));
    EXPECT_TRUE(netConnService->CheckNotifyLostDelay(active, netSupplier->GetNetId(), CALL_TYPE_LOST));
}

HWTEST_F(NetConnServiceTest, CallbackForSupplier007, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    netSpecifier->SetType(BEARER_WIFI);
    auto callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netActivates.push_back(active);
    netConnService->netUidActivates_.emplace(1099, netActivates);
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    netSupplier->AddBestRequest(active->GetRequestId());
    netConnService->notifyLostDelayCache_.EnsureInsert(0, true);
    netConnService->netConnEventRunner_ = AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
    ASSERT_NE(netConnService->netConnEventRunner_, nullptr);
    netConnService->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(netConnService->netConnEventRunner_);
    netConnService->uidLostDelaySet_.insert(active->GetUid());
    netConnService->CallbackForSupplier(netSupplier, CALL_TYPE_LOST);
    EXPECT_TRUE(netSupplier->HasBestRequest(active->GetRequestId()));
    EXPECT_NE(active->GetNetCallback(), nullptr);
    EXPECT_TRUE(netConnService->FindNotifyLostDelayCache(netSupplier->GetNetId()));
    EXPECT_TRUE(netConnService->CheckNotifyLostDelay(active, netSupplier->GetNetId(), CALL_TYPE_LOST));
}

HWTEST_F(NetConnServiceTest, IsSupplierMatchRequestAndNetwork001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    bool ret = netConnService->IsSupplierMatchRequestAndNetwork(netSupplier);
    EXPECT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, IsSupplierMatchRequestAndNetwork002, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapability(NET_CAPABILITY_INTERNET);
    netSpecifier->SetType(BEARER_WIFI);
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netActivates.push_back(active);
    netConnService->netUidActivates_.emplace(1099, netActivates);
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    bool ret = netConnService->IsSupplierMatchRequestAndNetwork(netSupplier);
    EXPECT_TRUE(ret);
}

HWTEST_F(NetConnServiceTest, IsSupplierMatchRequestAndNetwork003, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    std::set<NetCap> netCaps = { NET_CAPABILITY_INTERNET };
    auto netSupplier = sptr<NetSupplier>::MakeSptr(NetBearType::BEARER_WIFI, "Test", netCaps);
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(nullptr, callback, 0, 0, 1099);
    netActivates.push_back(active);
    netConnService->netUidActivates_.emplace(1099, netActivates);
    bool ret = netConnService->IsSupplierMatchRequestAndNetwork(netSupplier);
    EXPECT_FALSE(ret);
}

HWTEST_F(NetConnServiceTest, RegisterNetRequestControlFunc001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    bool ret = netConnService->RegisterNetRequestControlFunc([](const NetRequest& netRequest) -> bool { return true; });
    EXPECT_TRUE(ret);
}

HWTEST_F(NetConnServiceTest, GetAllNetRequest001, TestSize.Level1)
{
    std::vector<NetRequest> netRequestList;
    NetRequest netRequest;
    netRequestList.push_back(netRequest);
    auto netConnService = std::make_shared<NetConnService>();
    EXPECT_FALSE(netRequestList.empty());
    netConnService->GetAllNetRequest(netRequestList);
    EXPECT_TRUE(netRequestList.empty());
}

HWTEST_F(NetConnServiceTest, GetAllNetRequest002, TestSize.Level1)
{
    std::vector<NetRequest> netRequestList;
    NetRequest netRequest;
    netRequestList.push_back(netRequest);
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates;
    netConnService->netUidActivates_.emplace(1099, netActivates);
    EXPECT_FALSE(netRequestList.empty());
    netConnService->GetAllNetRequest(netRequestList);
    EXPECT_TRUE(netRequestList.empty());
}

HWTEST_F(NetConnServiceTest, GetAllNetRequest003, TestSize.Level1)
{
    std::vector<NetRequest> netRequestList;
    NetRequest netRequest;
    netRequestList.push_back(netRequest);
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    netConnService->netUidActivates_.emplace(1099, netActivates);
    EXPECT_FALSE(netRequestList.empty());
    netConnService->GetAllNetRequest(netRequestList);
    EXPECT_TRUE(netRequestList.empty());
}

HWTEST_F(NetConnServiceTest, GetAllNetRequest004, TestSize.Level1)
{
    std::vector<NetRequest> netRequestList;
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    netConnService->netUidActivates_.emplace(1099, netActivates);
    sptr<NetSpecifier> netSpecifier = nullptr;
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netConnService->netUidActivates_[1099].push_back(active);
    EXPECT_TRUE(netRequestList.empty());
    netConnService->GetAllNetRequest(netRequestList);
    EXPECT_FALSE(netRequestList.empty());
}

HWTEST_F(NetConnServiceTest, UpdateNetRequestControlState001, TestSize.Level1)
{
    std::vector<NetRequest> netRequestList;
    auto netConnService = std::make_shared<NetConnService>();
    netConnService->UpdateNetRequestControlState(netRequestList);
    EXPECT_TRUE(netConnService->netUidActivates_.empty());
}

HWTEST_F(NetConnServiceTest, UpdateNetRequestControlState002, TestSize.Level1)
{
    std::vector<NetRequest> netRequestList;
    NetRequest netRequest;
    netRequest.uid = 1099;
    netRequestList.push_back(netRequest);
    auto netConnService = std::make_shared<NetConnService>();
    netConnService->UpdateNetRequestControlState(netRequestList);
    EXPECT_TRUE(netConnService->netUidActivates_.empty());
}

HWTEST_F(NetConnServiceTest, UpdateNetRequestControlState003, TestSize.Level1)
{
    std::vector<NetRequest> netRequestList;
    NetRequest netRequest;
    netRequest.uid = 1099;
    netRequestList.push_back(netRequest);
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates;
    netConnService->netUidActivates_.emplace(1099, netActivates);
    netConnService->UpdateNetRequestControlState(netRequestList);
    EXPECT_FALSE(netConnService->netUidActivates_.empty());
}

HWTEST_F(NetConnServiceTest, UpdateNetRequestControlState004, TestSize.Level1)
{
    std::vector<NetRequest> netRequestList;
    NetRequest netRequest;
    netRequest.uid = 1099;
    netRequest.isControlled = true;
    netRequestList.push_back(netRequest);
    auto netConnService = std::make_shared<NetConnService>();
    std::vector<std::shared_ptr<NetActivate>> netActivates = {nullptr};
    sptr<NetSpecifier> netSpecifier = nullptr;
    sptr<INetConnCallback> callback = sptr<NetConnCallbackStubCb>::MakeSptr();
    auto active = netConnService->CreateNetActivateRequest(netSpecifier, callback, 0, 0, 1099);
    netActivates.push_back(active);
    netConnService->netUidActivates_.emplace(1099, netActivates);
    EXPECT_FALSE(active->GetNetRequest().isControlled);
    netConnService->UpdateNetRequestControlState(netRequestList);
    EXPECT_TRUE(active->GetNetRequest().isControlled);
    EXPECT_FALSE(netConnService->netUidActivates_.empty());
}

using namespace testing;

namespace {
// RAII guard: 构造时把 NetsysController 单例的 netsysService_ 置空，
// 析构时恢复原值。用例中途 ASSERT 退出时 guard 析构仍会执行，避免
// 单例残留 nullptr 污染后续用例。
class NullServiceScopeGuard {
public:
    NullServiceScopeGuard()
        : saved_(NetsysController::GetInstance().netsysService_)
    {
        NetsysController::GetInstance().netsysService_ = nullptr;
    }
    ~NullServiceScopeGuard()
    {
        NetsysController::GetInstance().netsysService_ = saved_;
    }
    NullServiceScopeGuard(const NullServiceScopeGuard &) = delete;
    NullServiceScopeGuard &operator=(const NullServiceScopeGuard &) = delete;

private:
    sptr<INetsysControllerService> saved_;
};
} // namespace

HWTEST_F(NetConnServiceTest, AdminDownMarkClearTest001, TestSize.Level1)
{
    std::string testIface = "test_admin_mark";
    EXPECT_FALSE(NetsysController::GetInstance().IsAdminDown(testIface));

    EXPECT_EQ(NetsysController::GetInstance().MarkAdminDown(testIface), NETMANAGER_SUCCESS);
    EXPECT_TRUE(NetsysController::GetInstance().IsAdminDown(testIface));

    EXPECT_EQ(NetsysController::GetInstance().ClearAdminDown(testIface), NETMANAGER_SUCCESS);
    EXPECT_FALSE(NetsysController::GetInstance().IsAdminDown(testIface));
}

HWTEST_F(NetConnServiceTest, AdminDownSetUpInterceptTest001, TestSize.Level1)
{
    std::string testIface = "test_admin_up_reject";
    EXPECT_EQ(NetsysController::GetInstance().MarkAdminDown(testIface), NETMANAGER_SUCCESS);

    EXPECT_EQ(NetConnService::GetInstance()->SetInterfaceUp(testIface), NETMANAGER_ERR_INTERFACE_ADMIN_DOWN);
    // adminDownMap_ 由 TearDown 兜底清理，无需本用例手工 ClearAdminDown
}

HWTEST_F(NetConnServiceTest, AdminDownSetUpAfterClearTest001, TestSize.Level1)
{
    std::string testIface = "test_admin_up_allow";
    EXPECT_EQ(NetsysController::GetInstance().MarkAdminDown(testIface), NETMANAGER_SUCCESS);
    EXPECT_EQ(NetsysController::GetInstance().ClearAdminDown(testIface), NETMANAGER_SUCCESS);
    EXPECT_FALSE(NetsysController::GetInstance().IsAdminDown(testIface));
}

HWTEST_F(NetConnServiceTest, AdminDownNullServiceTest001, TestSize.Level1)
{
    NullServiceScopeGuard nullGuard;

    std::string testIface = TEST_IFNAME_ADMIN_NULL;
    EXPECT_EQ(NetsysController::GetInstance().MarkAdminDown(testIface), NETSYS_NETSYSSERVICE_NULL);
    EXPECT_EQ(NetsysController::GetInstance().ClearAdminDown(testIface), NETSYS_NETSYSSERVICE_NULL);
    EXPECT_FALSE(NetsysController::GetInstance().IsAdminDown(testIface));
    EXPECT_EQ(NetsysController::GetInstance().ForceSetUp(testIface), NETSYS_NETSYSSERVICE_NULL);
}

HWTEST_F(NetConnServiceTest, AdminDownClearFailCallbackTest001, TestSize.Level1)
{
    NullServiceScopeGuard nullGuard;

    NetConnService::NetInterfaceStateCallback stateCallback;
    std::string testIface = "test_admin_clear_fail";
    EXPECT_EQ(stateCallback.OnInterfaceAdded(testIface), NETMANAGER_SUCCESS);
    EXPECT_EQ(stateCallback.OnInterfaceRemoved(testIface), NETMANAGER_SUCCESS);
    EXPECT_EQ(stateCallback.OnInterfaceLinkStateChanged(testIface, true), NETMANAGER_SUCCESS);
    // guard 析构自动恢复 netsysService_
}

#ifdef NETMANAGER_ENABLE_PAC_PROXY
HWTEST_F(NetConnServiceTest, SetProxyOffTest001, TestSize.Level1)
{
    std::shared_ptr<NetConnService> netConnService = nullptr;
    netConnService = std::make_shared<NetConnService>();
    EXPECT_TRUE(netConnService != nullptr);
    auto ret = netConnService->SetProxyOff();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}
#endif // NETMANAGER_ENABLE_PAC_PROXY

HWTEST_F(NetConnServiceTest, RenewDhcpTest001, TestSize.Level1)
{
    auto ret = NetConnService::GetInstance()->RenewDhcp(TEST_NOTEXIST_NETID);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetConnServiceTest, RenewDhcpTest002, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_CELLULAR,
        "renewDhcpCellular", netCaps, supplierId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    sptr<NetSupplier> supplier = NetConnService::GetInstance()->FindNetSupplier(supplierId);
    ASSERT_NE(supplier, nullptr);

    ret = NetConnService::GetInstance()->RenewDhcp(supplier->GetNetId());
    EXPECT_EQ(ret, NETMANAGER_ERR_INVALID_PARAMETER);
    NetConnService::GetInstance()->UnregisterNetSupplier(supplierId);
}

HWTEST_F(NetConnServiceTest, RenewDhcpTest003, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_WIFI,
        "renewDhcpWifiNoNetwork", netCaps, supplierId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    sptr<NetSupplier> supplier = NetConnService::GetInstance()->FindNetSupplier(supplierId);
    ASSERT_NE(supplier, nullptr);
    supplier->SetNetwork(nullptr);
    ret = NetConnService::GetInstance()->RenewDhcp(supplier->GetNetId());
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
    NetConnService::GetInstance()->UnregisterNetSupplier(supplierId);
}

HWTEST_F(NetConnServiceTest, RenewDhcpTest004, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_WIFI,
        "renewDhcpWifiNoIface", netCaps, supplierId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    sptr<NetSupplier> supplier = NetConnService::GetInstance()->FindNetSupplier(supplierId);
    ASSERT_NE(supplier, nullptr);
    ret = NetConnService::GetInstance()->RenewDhcp(supplier->GetNetId());
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
    NetConnService::GetInstance()->UnregisterNetSupplier(supplierId);
}

HWTEST_F(NetConnServiceTest, RenewDhcpTest005, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_WIFI,
        "renewDhcpWifiFail", netCaps, supplierId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    sptr<NetSupplier> supplier = NetConnService::GetInstance()->FindNetSupplier(supplierId);
    ASSERT_NE(supplier, nullptr);
    sptr<NetSupplierInfo> supplierInfo = new (std::nothrow) NetSupplierInfo();
    ASSERT_NE(supplierInfo, nullptr);
    supplierInfo->isAvailable_ = true;
    ASSERT_EQ(NetConnService::GetInstance()->UpdateNetSupplierInfo(supplierId, supplierInfo), NETMANAGER_SUCCESS);
    sptr<NetLinkInfo> netLinkInfo = new (std::nothrow) NetLinkInfo();
    ASSERT_NE(netLinkInfo, nullptr);
    netLinkInfo->ifaceName_ = "wlan0";
    ASSERT_EQ(NetConnService::GetInstance()->UpdateNetLinkInfo(supplierId, netLinkInfo), NETMANAGER_SUCCESS);

    auto netsysService = NetsysController::GetInstance().netsysService_;
    NetsysController::GetInstance().netsysService_ = nullptr;
    ret = NetConnService::GetInstance()->RenewDhcp(supplier->GetNetId());
    NetsysController::GetInstance().netsysService_ = netsysService;
    // Inner netsys / netsysnative error codes (NETSYS_NETSYSSERVICE_NULL, NETMANAGER_ERR_GET_PROXY_FAIL)
    // must not leak to the caller: NetConnService::RenewDhcp normalizes every non-success result to
    // NETMANAGER_ERR_INTERNAL(2100003) at its exit, matching the @ohos.net.connection.d.ts contract.
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
    ret = NetConnService::GetInstance()->RenewDhcp(supplier->GetNetId());
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
    NetConnService::GetInstance()->UnregisterNetSupplier(supplierId);
}

HWTEST_F(NetConnServiceTest, RenewDhcpTest006, TestSize.Level1)
{
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_WIFI,
        "renewDhcpWifiNetworkOwner", netCaps, supplierId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    sptr<NetSupplier> supplier = NetConnService::GetInstance()->FindNetSupplier(supplierId);
    ASSERT_NE(supplier, nullptr);

    uint32_t networkSupplierId = 0;
    ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_WIFI,
        "renewDhcpWifiNetworkHolder", netCaps, networkSupplierId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    sptr<NetSupplier> networkSupplier = NetConnService::GetInstance()->FindNetSupplier(networkSupplierId);
    ASSERT_NE(networkSupplier, nullptr);

    int32_t netId = networkSupplier->GetNetId();
    supplier->SetNetwork(networkSupplier->GetNetwork());
    networkSupplier->SetNetwork(nullptr);
    ret = NetConnService::GetInstance()->RenewDhcp(netId);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
    NetConnService::GetInstance()->UnregisterNetSupplier(supplierId);
    NetConnService::GetInstance()->UnregisterNetSupplier(networkSupplierId);
}

namespace {
/**
 * NetConnService::RenewDhcp() forwards to NetsysController::RenewDhcpClient(), which performs a
 * real IPC to netsysnative (SA 1158) when the api is not mocked. NetsysControllerServiceImpl
 * already has an in-process mock branch for RenewDhcpClient (it returns NETMANAGER_SUCCESS),
 * so these tests only register the mocked api name on the real service instance and remove it
 * again on destruction, which keeps the refresh path free of real IPC.
 */
class RenewDhcpClientMockGuard {
public:
    RenewDhcpClientMockGuard()
    {
        impl_ = static_cast<NetsysControllerServiceImpl *>(NetsysController::GetInstance().netsysService_.GetRefPtr());
        if (impl_ != nullptr) {
            impl_->mockNetsysClient_.mockApi_.insert(MOCK_RENEWDHCPCLIENT_API);
        }
    }

    ~RenewDhcpClientMockGuard()
    {
        if (impl_ != nullptr) {
            impl_->mockNetsysClient_.mockApi_.erase(MOCK_RENEWDHCPCLIENT_API);
        }
    }

    bool IsMockEnabled() const
    {
        return impl_ != nullptr;
    }

private:
    NetsysControllerServiceImpl *impl_ = nullptr;
};
} // namespace

HWTEST_F(NetConnServiceTest, RenewDhcpTest007, TestSize.Level1)
{
    RenewDhcpClientMockGuard mockGuard;
    ASSERT_TRUE(mockGuard.IsMockEnabled());

    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_ETHERNET,
        "renewDhcpEthernet", netCaps, supplierId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    sptr<NetSupplier> supplier = NetConnService::GetInstance()->FindNetSupplier(supplierId);
    ASSERT_NE(supplier, nullptr);
    std::shared_ptr<Network> network = supplier->GetNetwork();
    ASSERT_NE(network, nullptr);
    network->netLinkInfo_.ifaceName_ = "eth0";
    network->netLinkInfo_.isIpv6LinkValid_ = false;

    ret = NetConnService::GetInstance()->RenewDhcp(supplier->GetNetId());
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    NetConnService::GetInstance()->UnregisterNetSupplier(supplierId);
}

HWTEST_F(NetConnServiceTest, RenewDhcpTest008, TestSize.Level1)
{
    RenewDhcpClientMockGuard mockGuard;
    ASSERT_TRUE(mockGuard.IsMockEnabled());

    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    int32_t ret = NetConnService::GetInstance()->RegisterNetSupplier(NetBearType::BEARER_WIFI,
        "renewDhcpWifiIpv6", netCaps, supplierId);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    sptr<NetSupplier> supplier = NetConnService::GetInstance()->FindNetSupplier(supplierId);
    ASSERT_NE(supplier, nullptr);
    std::shared_ptr<Network> network = supplier->GetNetwork();
    ASSERT_NE(network, nullptr);
    network->netLinkInfo_.ifaceName_ = "wlan0";
    network->netLinkInfo_.isIpv6LinkValid_ = true;

    ret = NetConnService::GetInstance()->RenewDhcp(supplier->GetNetId());
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    NetConnService::GetInstance()->UnregisterNetSupplier(supplierId);
}

/**
 * @tc.name: HttpProxyCallbackBranches
 * @tc.desc: Test HTTP proxy callback registration, notification, removal, and remote death branches.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnServiceTest, HttpProxyCallbackBranches, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    EXPECT_EQ(service->RegisterHttpProxyCallback(nullptr), NETMANAGER_ERR_LOCAL_PTR_NULL);
    EXPECT_EQ(service->UnregisterHttpProxyCallback(nullptr), NETMANAGER_ERR_LOCAL_PTR_NULL);
    sptr<IHttpProxyCallback> nullRemoteCallback = new HttpProxyCallbackForTest(nullptr);
    EXPECT_EQ(service->RegisterHttpProxyCallback(nullRemoteCallback), NETMANAGER_ERR_LOCAL_PTR_NULL);
    EXPECT_EQ(service->UnregisterHttpProxyCallback(nullRemoteCallback), NETMANAGER_ERR_LOCAL_PTR_NULL);
    service->NotifyHttpProxyChanged(); // Empty subscriber branch.

    sptr<IRemoteObject> rejectedRemote = new RejectDeathRecipientRemote();
    sptr<IHttpProxyCallback> rejectedCallback = new HttpProxyCallbackForTest(rejectedRemote);
    EXPECT_EQ(service->RegisterHttpProxyCallback(rejectedCallback), NETMANAGER_ERR_IPC_CONNECT_STUB_FAIL);

    sptr<IRemoteObject> remote = new MockNetIRemoteObject();
    sptr<HttpProxyCallbackForTest> stub = new HttpProxyCallbackForTest(remote);
    int notifications = 0;
    stub->SetCallback([&notifications]() { ++notifications; });
    sptr<IHttpProxyCallback> callback = stub;
    EXPECT_EQ(service->RegisterHttpProxyCallback(callback), NETMANAGER_SUCCESS);
    EXPECT_EQ(service->RegisterHttpProxyCallback(callback), NETMANAGER_SUCCESS); // Duplicate branch.
    service->NotifyHttpProxyChanged();
    EXPECT_EQ(notifications, 1);
    EXPECT_EQ(service->UnregisterHttpProxyCallback(callback), NETMANAGER_SUCCESS);
    EXPECT_EQ(service->UnregisterHttpProxyCallback(callback), NETMANAGER_SUCCESS); // Missing branch.
    service->NotifyHttpProxyChanged();
    EXPECT_EQ(notifications, 1);

    EXPECT_EQ(service->RegisterHttpProxyCallback(callback), NETMANAGER_SUCCESS);
    auto recipient = service->httpProxyCallbacks_.at(remote).second;
    wptr<IRemoteObject> weakRemote(remote);
    recipient->OnRemoteDied(weakRemote);
    EXPECT_TRUE(service->httpProxyCallbacks_.empty());
    service->NotifyHttpProxyChanged();
    EXPECT_EQ(notifications, 1);
    wptr<IRemoteObject> emptyRemote;
    recipient->OnRemoteDied(emptyRemote); // Null promotion branch.
    sptr<NetConnService::HttpProxyDeathRecipient> expiredServiceRecipient =
        new NetConnService::HttpProxyDeathRecipient(std::weak_ptr<NetConnService>());
    expiredServiceRecipient->OnRemoteDied(weakRemote); // Expired service branch.
    service->httpProxyCallbacks_.emplace(remote,
        std::make_pair(sptr<IHttpProxyCallback>(nullptr), sptr<NetConnService::HttpProxyDeathRecipient>(nullptr)));
    service->NotifyHttpProxyChanged(); // Defensive null callback branch.
    service->httpProxyCallbacks_.clear();
}

#ifdef FEATURE_SUPPORT_POWERMANAGER
HWTEST_F(NetConnServiceTest, RegisterNetSupplierInSleepTest001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    ASSERT_NE(netConnService, nullptr);
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    int32_t callingUid = IPCSkeleton::GetCallingUid();

    netConnService->isInSleep_.store(true);
    uint32_t sleepSupplierId = 0;
    auto ret = netConnService->RegisterNetSupplierAsync(NetBearType::BEARER_WIFI, "sleepSupplierTest",
        netCaps, sleepSupplierId, callingUid);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    auto sleepSupplier = netConnService->FindNetSupplier(sleepSupplierId);
    ASSERT_NE(sleepSupplier, nullptr);
    auto sleepNetwork = sleepSupplier->GetNetwork();
    ASSERT_NE(sleepNetwork, nullptr);
    EXPECT_TRUE(sleepNetwork->forbidDetectionFlag_.load());

    netConnService->isInSleep_.store(false);
    uint32_t awakeSupplierId = 0;
    ret = netConnService->RegisterNetSupplierAsync(NetBearType::BEARER_WIFI, "awakeSupplierTest",
        netCaps, awakeSupplierId, callingUid);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    auto awakeSupplier = netConnService->FindNetSupplier(awakeSupplierId);
    ASSERT_NE(awakeSupplier, nullptr);
    auto awakeNetwork = awakeSupplier->GetNetwork();
    ASSERT_NE(awakeNetwork, nullptr);
    EXPECT_FALSE(awakeNetwork->forbidDetectionFlag_.load());
}

HWTEST_F(NetConnServiceTest, StartAllNetDetectionAfterSleepTest001, TestSize.Level1)
{
    auto netConnService = std::make_shared<NetConnService>();
    ASSERT_NE(netConnService, nullptr);
    auto eventRunner = AppExecFwk::EventRunner::Create("SLEEP_DETECTION_TEST");
    ASSERT_NE(eventRunner, nullptr);
    netConnService->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(eventRunner);
    ASSERT_NE(netConnService->netConnEventHandler_, nullptr);

    netConnService->isInSleep_.store(true);
    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    auto ret = netConnService->RegisterNetSupplierAsync(NetBearType::BEARER_WIFI, "sleepStartAllSupplierTest",
        netCaps, supplierId, IPCSkeleton::GetCallingUid());
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    auto supplier = netConnService->FindNetSupplier(supplierId);
    ASSERT_NE(supplier, nullptr);
    auto network = supplier->GetNetwork();
    ASSERT_NE(network, nullptr);
    EXPECT_TRUE(network->forbidDetectionFlag_.load());

    netConnService->isInSleep_.store(false);
    netConnService->StartAllNetDetection();
    EXPECT_FALSE(network->forbidDetectionFlag_.load());
}

#endif // FEATURE_SUPPORT_POWERMANAGER

namespace {
constexpr const char *TEST_LOCAL_REGEX_PATH = "/system/etc/prefer_cellular_regex_list.txt";
constexpr const char *TEST_CLOUD_PUSH_DIR = "/data/local/tmp/netmgr_prefer_cellular_dt_test/RcpCellular/generic";
constexpr const char *TEST_CLOUD_PUSH_REGEX_PATH =
    "/data/local/tmp/netmgr_prefer_cellular_dt_test/RcpCellular/generic/prefer_cellular_regex_list.txt";
constexpr const char *TEST_CLOUD_PUSH_COPY_DIR = "/data/local/tmp/netmgr_prefer_cellular_dt_test_copy";
constexpr const char *TEST_CLOUD_PUSH_COPY_PATH =
    "/data/local/tmp/netmgr_prefer_cellular_dt_test_copy/prefer_cellular_regex_push_list.txt";
constexpr const char *TEST_CLOUD_PUSH_COPY_TMP_PATH =
    "/data/local/tmp/netmgr_prefer_cellular_dt_test_copy/prefer_cellular_regex_push_list.txt.tmp";
constexpr const char *TEST_DUE_SA_CFG_UPDATED_ACTION = "usual.event.DUE_SA_CFG_UPDATED";
constexpr const char *TEST_RECEIVE_UPDATE_PERMISSION = "ohos.permission.RECEIVE_UPDATE_MESSAGE";
constexpr int32_t TEST_PREFER_CELLULAR_SUBSCRIBE_RETRY_MAX = 10;
constexpr const char *TEST_TEMP_REGEX_PATH = "/data/local/tmp/prefer_cellular_regex_list_dt_test.txt";
constexpr const char *TEST_REGEX_SYMLINK_ESCAPE_PATH =
    "/data/local/tmp/prefer_cellular_regex_symlink_escape_dt_test";
constexpr const char *TEST_REGEX_SYMLINK_OK_PATH =
    "/data/local/tmp/prefer_cellular_regex_symlink_ok_dt_test";
constexpr const char *TEST_OUTSIDE_DIR_REGEX_PATH = "/proc/version";
constexpr size_t TEST_CLOUD_PUSH_OVERSIZE_FILE_SIZE = 1024 * 1024 + 1;
constexpr std::string_view TEST_REGEX_ALLOWED_DIR = "/data/local/tmp/";

constexpr bool StartsWithAllowedDir(std::string_view path)
{
    return path.substr(0, TEST_REGEX_ALLOWED_DIR.size()) == TEST_REGEX_ALLOWED_DIR;
}

static_assert(StartsWithAllowedDir(TEST_CLOUD_PUSH_DIR));
static_assert(StartsWithAllowedDir(TEST_CLOUD_PUSH_REGEX_PATH));
static_assert(StartsWithAllowedDir(TEST_CLOUD_PUSH_COPY_DIR));
static_assert(StartsWithAllowedDir(TEST_CLOUD_PUSH_COPY_PATH));
static_assert(StartsWithAllowedDir(TEST_CLOUD_PUSH_COPY_TMP_PATH));
static_assert(StartsWithAllowedDir(TEST_TEMP_REGEX_PATH));
static_assert(StartsWithAllowedDir(TEST_REGEX_SYMLINK_ESCAPE_PATH));
static_assert(StartsWithAllowedDir(TEST_REGEX_SYMLINK_OK_PATH));

bool FileExists(const std::string &path)
{
    std::ifstream file(path);
    return file.is_open();
}

bool WriteFileToString(const std::string &path, const std::string &content)
{
    std::ofstream file(path);
    if (!file.is_open()) {
        return false;
    }
    file << content;
    file.flush();
    return file.good();
}

bool MakeDirPath(const std::string &dirPath)
{
    if (dirPath.empty() || dirPath.front() != '/') {
        return false;
    }
    size_t pos = 0;
    while (pos < dirPath.size()) {
        size_t next = dirPath.find('/', pos + 1);
        if (next == std::string::npos) {
            next = dirPath.size();
        }
        std::string current = dirPath.substr(0, pos == 0 ? 1 : next);
        if (current.size() > 1 && mkdir(current.c_str(), S_IRWXU | S_IRWXG | S_IROTH | S_IXOTH) != 0 &&
            errno != EEXIST) {
            return false;
        }
        pos = next;
    }
    return true;
}

void RemoveTestPath(const std::string &path)
{
    (void)unlink(path.c_str());
    (void)rmdir(path.c_str());
}

std::string BaseNameOf(const std::string &path)
{
    const auto lastSlashPos = path.find_last_of('/');
    return lastSlashPos == std::string::npos ? path : path.substr(lastSlashPos + 1);
}

void RemoveTestRegexFiles()
{
    RemoveTestPath(TEST_CLOUD_PUSH_REGEX_PATH);
    RemoveTestPath(TEST_TEMP_REGEX_PATH);
    RemoveTestPath(TEST_CLOUD_PUSH_COPY_PATH);
    RemoveTestPath(TEST_CLOUD_PUSH_COPY_TMP_PATH);
    RemoveTestPath(TEST_REGEX_SYMLINK_ESCAPE_PATH);
    RemoveTestPath(TEST_REGEX_SYMLINK_OK_PATH);
}

void AllowTempRegexDirForTest(const std::shared_ptr<NetConnService> &service)
{
    service->preferredRegexAllowedDirs_.push_back(std::string(TEST_REGEX_ALLOWED_DIR));
}

void PointRegexPathsToTest(const std::shared_ptr<NetConnService> &service)
{
    service->cloudPushRegexPath_ = TEST_CLOUD_PUSH_REGEX_PATH;
    service->cloudPushRegexCopyPath_ = TEST_CLOUD_PUSH_COPY_PATH;
    AllowTempRegexDirForTest(service);
}

bool EnsureCloudRegexTestEnvOrSkip()
{
    RemoveTestRegexFiles();
    if (!MakeDirPath(TEST_CLOUD_PUSH_DIR) || !MakeDirPath(TEST_CLOUD_PUSH_COPY_DIR)) {
        GTEST_LOG_(WARNING) << "cannot prepare regex test dirs under /data/local/tmp, skip this case";
        return false;
    }
    return true;
}

bool PrepareCloudRegexFileOrSkip(const std::string &content)
{
    if (!EnsureCloudRegexTestEnvOrSkip()) {
        return false;
    }
    if (!WriteFileToString(TEST_CLOUD_PUSH_REGEX_PATH, content)) {
        GTEST_LOG_(WARNING) << "cannot write cloud regex test file, skip this case";
        return false;
    }
    return true;
}

EventFwk::CommonEventData MakeCfgUpdateEvent(const std::string &action, const std::string &type,
    const std::string &subtype)
{
    AAFwk::Want want;
    want.SetAction(action);
    want.SetParam("type", type);
    want.SetParam("subtype", subtype);
    EventFwk::CommonEventData data;
    data.SetWant(want);
    return data;
}

EventFwk::CommonEventData MakeCfgUpdateEvent(const std::string &action)
{
    return MakeCfgUpdateEvent(action, "RcpCellular", "generic");
}

class ExhaustedFdGuard {
public:
    ExhaustedFdGuard()
    {
        struct rlimit curLimit = {};
        if (getrlimit(RLIMIT_NOFILE, &curLimit) == 0) {
            originalLimit_ = curLimit;
            hasOriginalLimit_ = true;
            entrySoftLimit_ = curLimit.rlim_cur;
            if (curLimit.rlim_cur > targetSoftLimit) {
                struct rlimit loweredLimit = curLimit;
                loweredLimit.rlim_cur = targetSoftLimit;
                if (setrlimit(RLIMIT_NOFILE, &loweredLimit) == 0) {
                    lowered_ = true;
                }
            }
        }
        int fd = -1;
        while (heldFds_.size() < maxHeldFds && (fd = dup(STDERR_FILENO)) >= 0) {
            heldFds_.push_back(fd);
        }
    }
    ~ExhaustedFdGuard()
    {
        for (const int fd : heldFds_) {
            close(fd);
        }
        if (lowered_ && hasOriginalLimit_) {
            if (setrlimit(RLIMIT_NOFILE, &originalLimit_) != 0) {
                GTEST_LOG_(WARNING) << "restore RLIMIT_NOFILE failed, errno=" << errno;
            }
        }
    }
    bool Exhausted() const
    {
        errno = 0;
        return dup(STDERR_FILENO) < 0 && errno == EMFILE;
    }
    rlim_t EntrySoftLimit() const
    {
        return entrySoftLimit_;
    }

private:
    static constexpr size_t maxHeldFds = 8192;
    static constexpr rlim_t targetSoftLimit = 256;
    std::vector<int> heldFds_;
    struct rlimit originalLimit_ = {};
    bool hasOriginalLimit_ = false;
    bool lowered_ = false;
    rlim_t entrySoftLimit_ = 0;
};

void BuildTestPreferSubscriber(const std::shared_ptr<NetConnService> &service)
{
    EventFwk::MatchingSkills matchingSkills;
    matchingSkills.AddEvent(TEST_DUE_SA_CFG_UPDATED_ACTION);
    EventFwk::CommonEventSubscribeInfo subscribeInfo(matchingSkills);
    subscribeInfo.SetPermission(TEST_RECEIVE_UPDATE_PERMISSION);
    std::weak_ptr<NetConnService> self = service;
    service->preferCellularSubscriberPtr_ = std::make_shared<NetConnService::NetConnListener>(subscribeInfo,
        [self](auto&& PH1) {
            std::shared_ptr<NetConnService> srv = self.lock();
            if (srv == nullptr) {
                return;
            }
            srv->OnReceiveEvent(std::forward<decltype(PH1)>(PH1));
        });
}

std::vector<std::string> MergeUniqueKeepOrder(const std::vector<std::string> &first,
                                              const std::vector<std::string> &second)
{
    std::vector<std::string> merged = first;
    merged.insert(merged.end(), second.begin(), second.end());
    std::set<std::string> seen;
    merged.erase(std::remove_if(merged.begin(), merged.end(),
                                [&seen](const std::string &item) { return !seen.insert(item).second; }),
                 merged.end());
    return merged;
}

bool HasEntry(const std::vector<std::string> &list, const std::string &entry)
{
    return std::find(list.begin(), list.end(), entry) != list.end();
}

size_t CountEntry(const std::vector<std::string> &list, const std::string &entry)
{
    return static_cast<size_t>(std::count(list.begin(), list.end(), entry));
}

template<typename Predicate>
bool WaitUntil(Predicate &&condition, int32_t timeoutMs)
{
    constexpr int32_t pollStepMs = 20;
    constexpr useconds_t usecPerMs = 1000;
    constexpr useconds_t pollStepUs = pollStepMs * usecPerMs;
    for (int32_t waited = 0; waited < timeoutMs; waited += pollStepMs) {
        if (condition()) {
            return true;
        }
        usleep(pollStepUs);
    }
    return condition();
}
}

HWTEST_F(NetConnServiceTest, NetConnService_GetPreferredRegex_WithSpecifiedPath, TestSize.Level1)
{
    const std::string content =
        "^legacy\\.first\\.example\\.com$\n"
        "#####^current\\.first\\.example\\.com#####\n"
        "stripped\r\tlegacy\tline\r\n"
        "#####a#####\n"
        "##########\n";
    ASSERT_TRUE(WriteFileToString(TEST_TEMP_REGEX_PATH, content));
    auto service = std::make_shared<NetConnService>();
    AllowTempRegexDirForTest(service);
    std::tuple<std::vector<std::string>, std::vector<std::string>> lists;
    EXPECT_TRUE(service->GetPreferredRegex(lists, TEST_TEMP_REGEX_PATH));
    const auto &legacy = std::get<0>(lists);
    const auto &current = std::get<1>(lists);
    ASSERT_EQ(legacy.size(), 3U);
    EXPECT_EQ(legacy[0], "^legacy\\.first\\.example\\.com$");
    EXPECT_EQ(legacy[1], "strippedlegacyline");
    EXPECT_EQ(legacy[2], "##########");
    ASSERT_EQ(current.size(), 2U);
    EXPECT_EQ(current[0], "^current\\.first\\.example\\.com$");
    EXPECT_EQ(current[1], "a");
    (void)unlink(TEST_TEMP_REGEX_PATH);
}

HWTEST_F(NetConnServiceTest, NetConnService_GetPreferredRegex_EmptyPathFallsBackToLocal, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    std::tuple<std::vector<std::string>, std::vector<std::string>> byNoArg;
    std::tuple<std::vector<std::string>, std::vector<std::string>> byExplicitLocal;
    std::tuple<std::vector<std::string>, std::vector<std::string>> byEmptyPath;
    EXPECT_TRUE(service->GetPreferredRegex(byNoArg));
    EXPECT_TRUE(service->GetPreferredRegex(byExplicitLocal, TEST_LOCAL_REGEX_PATH));
    EXPECT_TRUE(service->GetPreferredRegex(byEmptyPath, ""));
    EXPECT_EQ(byEmptyPath, byExplicitLocal);
    EXPECT_EQ(byNoArg, byExplicitLocal);
}

HWTEST_F(NetConnServiceTest, NetConnService_GetPreferredRegex_FileNotExistReturnsEmpty, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    std::tuple<std::vector<std::string>, std::vector<std::string>> lists;
    EXPECT_TRUE(service->GetPreferredRegex(lists, "/data/local/tmp/no_such_regex_file_dt_test.txt"));
    EXPECT_TRUE(std::get<0>(lists).empty());
    EXPECT_TRUE(std::get<1>(lists).empty());
}

HWTEST_F(NetConnServiceTest, NetConnService_GetPreferredRegex_PathOutsideExpectedDirsRejected, TestSize.Level1)
{
    if (!FileExists(TEST_OUTSIDE_DIR_REGEX_PATH)) {
        GTEST_SKIP() << "outside-dir sample file not available";
    }
    auto service = std::make_shared<NetConnService>();
    AllowTempRegexDirForTest(service);
    std::tuple<std::vector<std::string>, std::vector<std::string>> lists;
    EXPECT_FALSE(service->GetPreferredRegex(lists, TEST_OUTSIDE_DIR_REGEX_PATH));
    EXPECT_TRUE(std::get<0>(lists).empty());
    EXPECT_TRUE(std::get<1>(lists).empty());
}

HWTEST_F(NetConnServiceTest, NetConnService_GetPreferredRegex_SymlinkEscapeRejected, TestSize.Level1)
{
    if (!FileExists(TEST_OUTSIDE_DIR_REGEX_PATH)) {
        GTEST_SKIP() << "outside-dir sample file not available";
    }
    RemoveTestPath(TEST_REGEX_SYMLINK_ESCAPE_PATH);
    if (symlink(TEST_OUTSIDE_DIR_REGEX_PATH, TEST_REGEX_SYMLINK_ESCAPE_PATH) != 0) {
        GTEST_SKIP() << "cannot prepare escaping symlink, errno=" << errno;
    }
    auto service = std::make_shared<NetConnService>();
    AllowTempRegexDirForTest(service);
    std::tuple<std::vector<std::string>, std::vector<std::string>> lists;
    EXPECT_FALSE(service->GetPreferredRegex(lists, TEST_REGEX_SYMLINK_ESCAPE_PATH));
    EXPECT_TRUE(std::get<0>(lists).empty());
    EXPECT_TRUE(std::get<1>(lists).empty());
    (void)unlink(TEST_REGEX_SYMLINK_ESCAPE_PATH);
}

HWTEST_F(NetConnServiceTest, NetConnService_GetPreferredRegex_SymlinkToAllowedFileReadable, TestSize.Level1)
{
    const std::string content = "^legacy\\.symlink\\.example\\.com$\n";
    RemoveTestPath(TEST_REGEX_SYMLINK_OK_PATH);
    if (!WriteFileToString(TEST_TEMP_REGEX_PATH, content) ||
        symlink(TEST_TEMP_REGEX_PATH, TEST_REGEX_SYMLINK_OK_PATH) != 0) {
        (void)unlink(TEST_TEMP_REGEX_PATH);
        GTEST_SKIP() << "cannot prepare symlink test files under /data/local/tmp, errno=" << errno;
    }
    auto service = std::make_shared<NetConnService>();
    AllowTempRegexDirForTest(service);
    std::tuple<std::vector<std::string>, std::vector<std::string>> lists;
    EXPECT_TRUE(service->GetPreferredRegex(lists, TEST_REGEX_SYMLINK_OK_PATH));
    EXPECT_EQ(std::get<0>(lists).size(), 1U);
    EXPECT_EQ(std::get<0>(lists)[0], "^legacy\\.symlink\\.example\\.com$");
    (void)unlink(TEST_REGEX_SYMLINK_OK_PATH);
    (void)unlink(TEST_TEMP_REGEX_PATH);
}

HWTEST_F(NetConnServiceTest, NetConnService_GetPreferredRegex_DotDotSegmentsCanonicalizedToAllowedDir, TestSize.Level1)
{
    const std::string content = "^legacy\\.dots\\.example\\.com$\n";
    ASSERT_TRUE(WriteFileToString(TEST_TEMP_REGEX_PATH, content));
    const std::string dottedPath =
        std::string(TEST_REGEX_ALLOWED_DIR) + "./../tmp/" + BaseNameOf(TEST_TEMP_REGEX_PATH);
    auto service = std::make_shared<NetConnService>();
    AllowTempRegexDirForTest(service);
    std::tuple<std::vector<std::string>, std::vector<std::string>> lists;
    EXPECT_TRUE(service->GetPreferredRegex(lists, dottedPath));
    EXPECT_EQ(std::get<0>(lists).size(), 1U);
    EXPECT_EQ(std::get<0>(lists)[0], "^legacy\\.dots\\.example\\.com$");
    (void)unlink(TEST_TEMP_REGEX_PATH);
}

HWTEST_F(NetConnServiceTest, NetConnService_MergePreferredRegex_CloudFileMissing, TestSize.Level1)
{
    RemoveTestRegexFiles();
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    std::tuple<std::vector<std::string>, std::vector<std::string>> merged;
    EXPECT_TRUE(service->MergePreferredRegex(merged));
    std::tuple<std::vector<std::string>, std::vector<std::string>> local;
    EXPECT_TRUE(service->GetPreferredRegex(local, TEST_LOCAL_REGEX_PATH));
    EXPECT_EQ(std::get<0>(merged), MergeUniqueKeepOrder(std::get<0>(local), {}));
    EXPECT_EQ(std::get<1>(merged), MergeUniqueKeepOrder(std::get<1>(local), {}));
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_MergePreferredRegex_UnionDedupKeepOrder, TestSize.Level1)
{
    const std::string cloudContent =
        "^cloudlegacy[0-9]+\\.example\\.com$\n"
        "^dupline\\.example\\.com$\n"
        "^dupline\\.example\\.com$\n"
        "#####.*\\.cloudcur\\.example\\.com#####\n";
    if (!PrepareCloudRegexFileOrSkip(cloudContent)) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    std::tuple<std::vector<std::string>, std::vector<std::string>> merged;
    EXPECT_TRUE(service->MergePreferredRegex(merged));
    std::tuple<std::vector<std::string>, std::vector<std::string>> local;
    std::tuple<std::vector<std::string>, std::vector<std::string>> cloud;
    EXPECT_TRUE(service->GetPreferredRegex(local, TEST_LOCAL_REGEX_PATH));
    EXPECT_TRUE(service->GetPreferredRegex(cloud, TEST_CLOUD_PUSH_REGEX_PATH));
    EXPECT_EQ(std::get<0>(merged), MergeUniqueKeepOrder(std::get<0>(local), std::get<0>(cloud)));
    EXPECT_EQ(std::get<1>(merged), MergeUniqueKeepOrder(std::get<1>(local), std::get<1>(cloud)));
    EXPECT_EQ(CountEntry(std::get<0>(merged), "^dupline\\.example\\.com$"), 1U);
    EXPECT_TRUE(HasEntry(std::get<0>(merged), "^cloudlegacy[0-9]+\\.example\\.com$"));
    EXPECT_TRUE(HasEntry(std::get<1>(merged), ".*\\.cloudcur\\.example\\.com"));
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_GetPreferredRegexFromCache_LazyLoadOnceAndRefresh, TestSize.Level1)
{
    const std::string cloudFileA = "^cachelazyA[0-9]+\\.example\\.com$\n";
    const std::string cloudFileB = "^cachelazyB[0-9]+\\.example\\.com$\n";
    if (!PrepareCloudRegexFileOrSkip(cloudFileA)) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    EXPECT_EQ(service->preferredRegexSnapshot_, nullptr);
    auto first = service->GetPreferredRegexFromCache();
    EXPECT_NE(service->preferredRegexSnapshot_, nullptr);
    EXPECT_TRUE(service->IsInPreferredList("cachelazyA1.example.com", first->legacyRegex));
    ASSERT_TRUE(WriteFileToString(TEST_CLOUD_PUSH_REGEX_PATH, cloudFileB));
    auto second = service->GetPreferredRegexFromCache();
    EXPECT_EQ(second, first);
    service->OnReceiveEvent(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));
    auto third = service->GetPreferredRegexFromCache();
    EXPECT_NE(third, first);
    EXPECT_FALSE(service->IsInPreferredList("cachelazyA1.example.com", third->legacyRegex));
    EXPECT_TRUE(service->IsInPreferredList("cachelazyB1.example.com", third->legacyRegex));
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_OnReceiveEvent_InvalidAction, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    service->preferredRegexSnapshot_ = service->BuildPreferredRegexSnapshot(
        std::make_tuple(std::vector<std::string>{"^sentinel\\.example\\.com$"}, std::vector<std::string>{}));
    service->OnReceiveEvent(MakeCfgUpdateEvent("usual.event.SOME_OTHER_ACTION"));
    auto lists = service->GetPreferredRegexFromCache();
    EXPECT_EQ(lists, service->preferredRegexSnapshot_);
    ASSERT_EQ(lists->legacyRegex.size(), 1U);
    EXPECT_TRUE(service->IsInPreferredList("sentinel.example.com", lists->legacyRegex));
    EXPECT_TRUE(lists->currentRegex.empty());
}

HWTEST_F(NetConnServiceTest, NetConnService_HandlePreferCellularCfgUpdate_UnrelatedType, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    service->preferredRegexSnapshot_ = service->BuildPreferredRegexSnapshot(
        std::make_tuple(std::vector<std::string>{"^sentinel\\.example\\.com$"}, std::vector<std::string>{}));
    service->OnReceiveEvent(
        MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION, "emcomTest1", "generic"));
    auto lists = service->GetPreferredRegexFromCache();
    EXPECT_EQ(lists, service->preferredRegexSnapshot_);
    ASSERT_EQ(lists->legacyRegex.size(), 1U);
    EXPECT_TRUE(service->IsInPreferredList("sentinel.example.com", lists->legacyRegex));
    EXPECT_TRUE(lists->currentRegex.empty());
}

HWTEST_F(NetConnServiceTest, NetConnService_HandlePreferCellularCfgUpdate_ValidActionIdempotent, TestSize.Level1)
{
    const std::string cloudContent = "^idempotent[0-9]+\\.example\\.com$\n";
    if (!PrepareCloudRegexFileOrSkip(cloudContent)) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    service->OnReceiveEvent(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));
    auto first = service->GetPreferredRegexFromCache();
    ASSERT_NE(first, nullptr);
    ASSERT_EQ(first->legacyRegex.size(), 1U);
    EXPECT_TRUE(service->IsInPreferredList("idempotent1.example.com", first->legacyRegex));
    service->OnReceiveEvent(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));
    auto second = service->GetPreferredRegexFromCache();
    ASSERT_EQ(second->legacyRegex.size(), 1U);
    EXPECT_TRUE(service->IsInPreferredList("idempotent1.example.com", second->legacyRegex));
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_HandlePreferCellularCfgUpdate_KeepSnapshotOnMergeFailure, TestSize.Level1)
{
    if (!FileExists(TEST_OUTSIDE_DIR_REGEX_PATH)) {
        GTEST_SKIP() << "outside-dir sample file not available";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    service->preferredRegexSnapshot_ = service->BuildPreferredRegexSnapshot(
        std::make_tuple(std::vector<std::string>{"^keepsnap[0-9]+\\.example\\.com$"}, std::vector<std::string>{}));
    auto sentinel = service->preferredRegexSnapshot_;
    service->cloudPushRegexCopyPath_ = TEST_OUTSIDE_DIR_REGEX_PATH;
    service->OnReceiveEvent(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));
    auto snapshot = service->GetPreferredRegexFromCache();
    ASSERT_NE(snapshot, nullptr);
    EXPECT_EQ(snapshot, sentinel);
    EXPECT_TRUE(service->IsInPreferredList("keepsnap1.example.com", snapshot->legacyRegex));
}

HWTEST_F(NetConnServiceTest, NetConnService_HandlePreferCellularCfgUpdate_KeepSnapshotOnOpenFailure, TestSize.Level1)
{
    const std::string cloudContent = "^keepopen[0-9]+\\.example\\.com$\n";
    if (!PrepareCloudRegexFileOrSkip(cloudContent)) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    service->OnReceiveEvent(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));
    auto sentinel = service->GetPreferredRegexFromCache();
    ASSERT_NE(sentinel, nullptr);
    ASSERT_TRUE(service->IsInPreferredList("keepopen1.example.com", sentinel->legacyRegex));
    {
        ExhaustedFdGuard fdGuard;
        if (!fdGuard.Exhausted()) {
            GTEST_SKIP() << "cannot exhaust process fds on this environment, RLIMIT_NOFILE soft limit=" <<
                fdGuard.EntrySoftLimit();
        }
        service->OnReceiveEvent(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));
        auto snapshot = service->GetPreferredRegexFromCache();
        ASSERT_NE(snapshot, nullptr);
        EXPECT_EQ(snapshot, sentinel);
        EXPECT_TRUE(service->IsInPreferredList("keepopen1.example.com", snapshot->legacyRegex));
    }
    const std::string healedContent = "^keepopenhealed[0-9]+\\.example\\.com$\n";
    ASSERT_TRUE(WriteFileToString(TEST_CLOUD_PUSH_REGEX_PATH, healedContent));
    service->OnReceiveEvent(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));
    auto healed = service->GetPreferredRegexFromCache();
    ASSERT_NE(healed, nullptr);
    EXPECT_NE(healed, sentinel);
    EXPECT_TRUE(service->IsInPreferredList("keepopenhealed1.example.com", healed->legacyRegex));
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_HandlePreferCellularCfgUpdate_CopyDirNotInAllowedDirsKeepsSnapshot,
    TestSize.Level1)
{
    struct CleanupGuard {
        ~CleanupGuard() { RemoveTestRegexFiles(); }
    } cleanupGuard;
    RemoveTestRegexFiles();
    const std::string cloudContent = "^outsidedir[0-9]+\\.example\\.com$\n";
    if (!PrepareCloudRegexFileOrSkip(cloudContent)) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    auto service = std::make_shared<NetConnService>();
    service->cloudPushRegexPath_ = TEST_CLOUD_PUSH_REGEX_PATH;
    service->cloudPushRegexCopyPath_ = TEST_CLOUD_PUSH_COPY_PATH;
    service->preferredRegexSnapshot_ = service->BuildPreferredRegexSnapshot(
        std::make_tuple(std::vector<std::string>{"^outsidekeep[0-9]+\\.example\\.com$"}, std::vector<std::string>{}));
    auto sentinel = service->preferredRegexSnapshot_;

    // allowedDirs 前置校验：目录不在白名单时在 tmp 创建/rename 之前直接拒绝，不得触碰目标目录
    EXPECT_FALSE(service->CopyCloudPushRegexFile());
    EXPECT_FALSE(FileExists(TEST_CLOUD_PUSH_COPY_PATH));

    // 端到端：事件驱动后快照仍保留旧内容
    service->OnReceiveEvent(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));
    auto snapshot = service->GetPreferredRegexFromCache();
    ASSERT_NE(snapshot, nullptr);
    EXPECT_EQ(snapshot, sentinel);
    EXPECT_EQ(snapshot->legacyRegex.size(), 1U);
    EXPECT_TRUE(service->IsInPreferredList("outsidekeep1.example.com", snapshot->legacyRegex));
    EXPECT_FALSE(service->IsInPreferredList("outsidedir1.example.com", snapshot->legacyRegex));
}

HWTEST_F(NetConnServiceTest, NetConnService_IsPreferCellularUrl_GroupsAndPriority, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    service->preferredRegexSnapshot_ = service->BuildPreferredRegexSnapshot(
        std::make_tuple(std::vector<std::string>{"^both\\.example\\.com$", "^leg\\.example\\.com$"},
                        std::vector<std::string>{"^both\\.example\\.com$", "^cur\\.example\\.com$"}));
    PreferCellularType preferCellular = PreferCellularType::NOT_PREFER;
    EXPECT_EQ(service->IsPreferCellularUrl("http://leg.example.com", preferCellular), NETMANAGER_SUCCESS);
    EXPECT_EQ(preferCellular, PreferCellularType::LEGACY);
    EXPECT_EQ(service->IsPreferCellularUrl("http://cur.example.com", preferCellular), NETMANAGER_SUCCESS);
    EXPECT_EQ(preferCellular, PreferCellularType::CURRENT);
    EXPECT_EQ(service->IsPreferCellularUrl("http://both.example.com", preferCellular), NETMANAGER_SUCCESS);
    EXPECT_EQ(preferCellular, PreferCellularType::LEGACY);
    EXPECT_EQ(service->IsPreferCellularUrl("http://unknown.example.com", preferCellular), NETMANAGER_SUCCESS);
    EXPECT_EQ(preferCellular, PreferCellularType::NOT_PREFER);
}

HWTEST_F(NetConnServiceTest, NetConnService_IsPreferCellularUrl_InvalidRegexNotPrefer, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    service->preferredRegexSnapshot_ = service->BuildPreferredRegexSnapshot(
        std::make_tuple(std::vector<std::string>{"("}, std::vector<std::string>{"["}));
    ASSERT_TRUE(service->preferredRegexSnapshot_->legacyRegex.empty());
    ASSERT_TRUE(service->preferredRegexSnapshot_->currentRegex.empty());
    PreferCellularType preferCellular = PreferCellularType::NOT_PREFER;
    EXPECT_EQ(service->IsPreferCellularUrl("http://any.example.com", preferCellular), NETMANAGER_SUCCESS);
    EXPECT_EQ(preferCellular, PreferCellularType::NOT_PREFER);
}

HWTEST_F(NetConnServiceTest, NetConnService_CloudPushDispatchToUnionVerdict, TestSize.Level1)
{
    const std::string cloudContent =
        "^cloudlegacy[0-9]+\\.example\\.com$\n"
        "#####.*\\.cloudcur\\.example\\.com#####\n";
    if (!PrepareCloudRegexFileOrSkip(cloudContent)) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    BuildTestPreferSubscriber(service);
    ASSERT_NE(service->preferCellularSubscriberPtr_, nullptr);
    service->preferCellularSubscriberPtr_->eventReceiver_(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));
    PreferCellularType preferCellular = PreferCellularType::NOT_PREFER;
    EXPECT_EQ(service->IsPreferCellularUrl("http://cloudlegacy8.example.com", preferCellular), NETMANAGER_SUCCESS);
    EXPECT_EQ(preferCellular, PreferCellularType::LEGACY);
    EXPECT_EQ(service->IsPreferCellularUrl("http://x.cloudcur.example.com", preferCellular), NETMANAGER_SUCCESS);
    EXPECT_EQ(preferCellular, PreferCellularType::CURRENT);
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_SubscribePreferCellularCfgUpdate_AlreadySubscribed, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    BuildTestPreferSubscriber(service);
    auto handleBefore = service->preferCellularSubscriberPtr_;
    ASSERT_NE(handleBefore, nullptr);
    service->SubscribePreferCellularCfgUpdate();
    EXPECT_EQ(service->preferCellularSubscriberPtr_, handleBefore);
}

HWTEST_F(NetConnServiceTest, NetConnService_SubscribeCommonEvent_ReuseSubscriberOnRepeat, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    service->SubscribeCommonEvent();
    auto firstHandle = service->subscriberPtr_;
    ASSERT_NE(firstHandle, nullptr);
    service->SubscribeCommonEvent();
    EXPECT_EQ(service->subscriberPtr_, firstHandle);
    EventFwk::CommonEventManager::UnSubscribeCommonEvent(firstHandle);
}

HWTEST_F(NetConnServiceTest, NetConnService_CesDeathSelfHeal, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    BuildTestPreferSubscriber(service);
    ASSERT_NE(service->preferCellularSubscriberPtr_, nullptr);
    service->preferCellularSubscribeRetryCount_ = 5;
    auto systemHandle = service->subscriberPtr_;
    service->OnRemoveSystemAbility(COMMON_EVENT_SERVICE_ID, "");
    EXPECT_EQ(service->preferCellularSubscriberPtr_, nullptr);
    EXPECT_EQ(service->preferCellularSubscribeRetryCount_, 0);
    EXPECT_EQ(service->subscriberPtr_, systemHandle);
    service->OnRemoveSystemAbility(COMMON_EVENT_SERVICE_ID, "");
    EXPECT_EQ(service->preferCellularSubscriberPtr_, nullptr);
    EXPECT_EQ(service->preferCellularSubscribeRetryCount_, 0);
    service->OnRemoveSystemAbility(COMM_NETSYS_NATIVE_SYS_ABILITY_ID, "");
    EXPECT_EQ(service->preferCellularSubscriberPtr_, nullptr);
    EXPECT_EQ(service->preferCellularSubscribeRetryCount_, 0);
    service->OnAddSystemAbility(COMMON_EVENT_SERVICE_ID, "");
    EXPECT_EQ(service->preferCellularSubscriberPtr_, nullptr);
}

HWTEST_F(NetConnServiceTest, NetConnService_CloudPushSubscribeRetryLifecycle, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    service->netConnEventRunner_ = AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
    ASSERT_NE(service->netConnEventRunner_, nullptr);
    service->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(service->netConnEventRunner_);

    BuildTestPreferSubscriber(service);
    ASSERT_NE(service->preferCellularSubscriberPtr_, nullptr);
    service->SchedulePreferCellularSubscribeRetry();
    service->DoPreferCellularSubscribeRetry();
    EXPECT_EQ(service->preferCellularSubscribeRetryCount_, 0);
    EXPECT_NE(service->preferCellularSubscriberPtr_, nullptr);

    service->preferCellularSubscriberPtr_ = nullptr;
    service->preferCellularSubscribeRetryCount_ = TEST_PREFER_CELLULAR_SUBSCRIBE_RETRY_MAX;
    service->SchedulePreferCellularSubscribeRetry();
    service->DoPreferCellularSubscribeRetry();
    EXPECT_EQ(service->preferCellularSubscribeRetryCount_, TEST_PREFER_CELLULAR_SUBSCRIBE_RETRY_MAX);

    service->preferCellularSubscribeRetryCount_ = 0;
    service->SchedulePreferCellularSubscribeRetry();
    service->netConnEventHandler_->RemoveAsyncTask("prefer_cellular_subscribe_retry");
    service->DoPreferCellularSubscribeRetry();
    EXPECT_EQ(service->preferCellularSubscribeRetryCount_, 1);
    if (service->preferCellularSubscriberPtr_ != nullptr) {
        EventFwk::CommonEventManager::UnSubscribeCommonEvent(service->preferCellularSubscriberPtr_);
    }

    service->preferCellularSubscriberPtr_ = nullptr;
    service->preferCellularSubscribeRetryCount_ = TEST_PREFER_CELLULAR_SUBSCRIBE_RETRY_MAX - 1;
    service->netConnEventHandler_->RemoveAsyncTask("prefer_cellular_subscribe_retry");
    service->DoPreferCellularSubscribeRetry();
    EXPECT_EQ(service->preferCellularSubscribeRetryCount_, TEST_PREFER_CELLULAR_SUBSCRIBE_RETRY_MAX);
    if (service->preferCellularSubscriberPtr_ != nullptr) {
        EventFwk::CommonEventManager::UnSubscribeCommonEvent(service->preferCellularSubscriberPtr_);
    }
    service->netConnEventHandler_->RemoveAsyncTask("prefer_cellular_subscribe_retry");
}

HWTEST_F(NetConnServiceTest, NetConnService_SubscribeCallback_WeakPtrLifecycle, TestSize.Level1)
{
    std::shared_ptr<NetConnService> service = std::make_shared<NetConnService>();
    BuildTestPreferSubscriber(service);
    ASSERT_NE(service->preferCellularSubscriberPtr_, nullptr);
    auto listener = service->preferCellularSubscriberPtr_;
    service.reset();
    listener->eventReceiver_(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));

    auto aliveService = std::make_shared<NetConnService>();
    BuildTestPreferSubscriber(aliveService);
    ASSERT_NE(aliveService->preferCellularSubscriberPtr_, nullptr);
    if (!EnsureCloudRegexTestEnvOrSkip()) {
        GTEST_SKIP() << "regex test dirs under /data/local/tmp unavailable";
    }
    PointRegexPathsToTest(aliveService);
    auto sentinel = aliveService->BuildPreferredRegexSnapshot(
        std::make_tuple(std::vector<std::string>{"^sentinel\\.example\\.com$"}, std::vector<std::string>{}));
    aliveService->preferredRegexSnapshot_ = sentinel;
    aliveService->preferCellularSubscriberPtr_->eventReceiver_(MakeCfgUpdateEvent(TEST_DUE_SA_CFG_UPDATED_ACTION));
    auto refreshed = aliveService->GetPreferredRegexFromCache();
    ASSERT_NE(refreshed, nullptr);
    EXPECT_NE(refreshed, sentinel);
    std::tuple<std::vector<std::string>, std::vector<std::string>> mergedLists;
    EXPECT_TRUE(aliveService->MergePreferredRegex(mergedLists));
    EXPECT_EQ(refreshed->legacyRegex.size(), aliveService->CompilePreferredRegexList(std::get<0>(mergedLists)).size());
}

HWTEST_F(NetConnServiceTest, NetConnService_CopyCloudPushRegexFile_SourceMissing, TestSize.Level1)
{
    RemoveTestRegexFiles();
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    EXPECT_FALSE(service->CopyCloudPushRegexFile());
    EXPECT_FALSE(FileExists(TEST_CLOUD_PUSH_COPY_PATH));
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_CopyCloudPushRegexFile_LandContentIdentical, TestSize.Level1)
{
    std::string cloudContent;
    for (int32_t i = 0; i < 200; ++i) {
        cloudContent += "^copytest[0-9]+\\.example\\.com$\n";
    }
    ASSERT_TRUE(cloudContent.size() > 4096);
    if (!PrepareCloudRegexFileOrSkip(cloudContent)) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    EXPECT_TRUE(service->CopyCloudPushRegexFile());
    ASSERT_TRUE(FileExists(TEST_CLOUD_PUSH_COPY_PATH));
    std::ifstream copyFile(TEST_CLOUD_PUSH_COPY_PATH);
    std::string copied;
    std::string line;
    while (std::getline(copyFile, line)) {
        copied += line + "\n";
    }
    EXPECT_EQ(copied, cloudContent);
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_MergePreferredRegex_SourceMissingKeepsLastCopy, TestSize.Level1)
{
    const std::string cloudContent = "^retaincopy[0-9]+\\.example\\.com$\n";
    if (!PrepareCloudRegexFileOrSkip(cloudContent)) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    std::tuple<std::vector<std::string>, std::vector<std::string>> withSource;
    EXPECT_TRUE(service->MergePreferredRegex(withSource));
    EXPECT_TRUE(HasEntry(std::get<0>(withSource), "^retaincopy[0-9]+\\.example\\.com$"));
    ASSERT_TRUE(FileExists(TEST_CLOUD_PUSH_COPY_PATH));
    (void)unlink(TEST_CLOUD_PUSH_REGEX_PATH);
    std::tuple<std::vector<std::string>, std::vector<std::string>> afterSourceGone;
    EXPECT_TRUE(service->MergePreferredRegex(afterSourceGone));
    EXPECT_TRUE(HasEntry(std::get<0>(afterSourceGone), "^retaincopy[0-9]+\\.example\\.com$"));
    (void)unlink(TEST_CLOUD_PUSH_COPY_PATH);
    std::tuple<std::vector<std::string>, std::vector<std::string>> localOnly;
    EXPECT_TRUE(service->MergePreferredRegex(localOnly));
    EXPECT_FALSE(HasEntry(std::get<0>(localOnly), "^retaincopy[0-9]+\\.example\\.com$"));
    std::tuple<std::vector<std::string>, std::vector<std::string>> local;
    EXPECT_TRUE(service->GetPreferredRegex(local, TEST_LOCAL_REGEX_PATH));
    EXPECT_EQ(std::get<0>(localOnly), MergeUniqueKeepOrder(std::get<0>(local), {}));
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_SubscribePreferCellularCfgUpdate_RealSubscribeRoundTrip, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    service->SubscribePreferCellularCfgUpdate();
    auto firstHandle = service->preferCellularSubscriberPtr_;
    service->SubscribePreferCellularCfgUpdate();
    auto secondHandle = service->preferCellularSubscriberPtr_;
    EXPECT_TRUE(firstHandle == nullptr || secondHandle == firstHandle);
    if (secondHandle != nullptr) {
        EventFwk::CommonEventManager::UnSubscribeCommonEvent(secondHandle);
    }
}

HWTEST_F(NetConnServiceTest, NetConnService_CloudPushSubscribeRetry_PostFailWithNullRunner, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    service->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(nullptr);
    service->SchedulePreferCellularSubscribeRetry();
    EXPECT_EQ(service->preferCellularSubscribeRetryCount_, 0);
    EXPECT_EQ(service->preferCellularSubscriberPtr_, nullptr);
}

HWTEST_F(NetConnServiceTest, NetConnService_CloudPushSubscribeRetry_DelayedFireAliveAndDead, TestSize.Level1)
{
    auto aliveService = std::make_shared<NetConnService>();
    aliveService->netConnEventRunner_ = AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
    ASSERT_NE(aliveService->netConnEventRunner_, nullptr);
    aliveService->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(aliveService->netConnEventRunner_);
    aliveService->SchedulePreferCellularSubscribeRetry();

    std::shared_ptr<NetConnEventHandler> deadHandler;
    {
        auto deadService = std::make_shared<NetConnService>();
        deadService->netConnEventRunner_ = AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
        ASSERT_NE(deadService->netConnEventRunner_, nullptr);
        deadHandler = std::make_shared<NetConnEventHandler>(deadService->netConnEventRunner_);
        deadService->netConnEventHandler_ = deadHandler;
        deadService->SchedulePreferCellularSubscribeRetry();
        deadService.reset();
    }

    ASSERT_TRUE(WaitUntil([&aliveService]() { return aliveService->preferCellularSubscribeRetryCount_ >= 1; },
        15000));
    EXPECT_EQ(aliveService->preferCellularSubscribeRetryCount_, 1);
    EXPECT_NE(deadHandler, nullptr);

    aliveService->netConnEventHandler_->RemoveAsyncTask("prefer_cellular_subscribe_retry");
    deadHandler->RemoveAsyncTask("prefer_cellular_subscribe_retry");
    if (aliveService->preferCellularSubscriberPtr_ != nullptr) {
        EventFwk::CommonEventManager::UnSubscribeCommonEvent(aliveService->preferCellularSubscriberPtr_);
    }
}

HWTEST_F(NetConnServiceTest, NetConnService_OnRemoveSystemAbility_CesDeathAsyncRearm, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    service->netConnEventRunner_ = AppExecFwk::EventRunner::Create(NET_CONN_MANAGER_WORK_THREAD);
    ASSERT_NE(service->netConnEventRunner_, nullptr);
    service->netConnEventHandler_ = std::make_shared<NetConnEventHandler>(service->netConnEventRunner_);
    BuildTestPreferSubscriber(service);
    ASSERT_NE(service->preferCellularSubscriberPtr_, nullptr);
    service->preferCellularSubscribeRetryCount_ = 5;
    service->OnRemoveSystemAbility(COMMON_EVENT_SERVICE_ID, "");
    ASSERT_TRUE(WaitUntil([&service]() {
        return service->preferCellularSubscriberPtr_ == nullptr && service->preferCellularSubscribeRetryCount_ == 0;
    }, 5000));
    EXPECT_EQ(service->preferCellularSubscriberPtr_, nullptr);
    EXPECT_EQ(service->preferCellularSubscribeRetryCount_, 0);
    service->netConnEventHandler_->RemoveAsyncTask("prefer_cellular_subscribe_retry");
}

HWTEST_F(NetConnServiceTest, NetConnService_CopyCloudPushRegexFile_CopyDirMissingFails, TestSize.Level1)
{
    if (!PrepareCloudRegexFileOrSkip("^diropenfail[0-9]+\\.example\\.com$\n")) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    if (rmdir(TEST_CLOUD_PUSH_COPY_DIR) != 0 && errno != ENOENT) {
        GTEST_SKIP() << "test copy dir not empty, skip DT_CASE_CopyDirMissingFails";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    EXPECT_FALSE(service->CopyCloudPushRegexFile());
    EXPECT_FALSE(FileExists(TEST_CLOUD_PUSH_COPY_PATH));
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_CopyCloudPushRegexFile_LandingBlockedFails, TestSize.Level1)
{
    if (!PrepareCloudRegexFileOrSkip("^landingblocked[0-9]+\\.example\\.com$\n")) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    ASSERT_EQ(mkdir(TEST_CLOUD_PUSH_COPY_PATH, S_IRWXU | S_IRWXG | S_IROTH | S_IXOTH), 0);
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    EXPECT_FALSE(service->CopyCloudPushRegexFile());
    struct stat landingStat = {};
    ASSERT_EQ(stat(TEST_CLOUD_PUSH_COPY_PATH, &landingStat), 0);
    EXPECT_TRUE(S_ISDIR(landingStat.st_mode));
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_CopyCloudPushRegexFile_LandingSymlinkBlocked, TestSize.Level1)
{
    if (!PrepareCloudRegexFileOrSkip("^symlinkblocked[0-9]+\\.example\\.com$\n")) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    std::string canaryPath = std::string(TEST_CLOUD_PUSH_COPY_DIR) + "/prefer_cellular_canary.txt";
    ASSERT_TRUE(WriteFileToString(canaryPath, "canary"));
    ASSERT_EQ(symlink(canaryPath.c_str(), TEST_CLOUD_PUSH_COPY_PATH), 0);
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    EXPECT_FALSE(service->CopyCloudPushRegexFile());
    std::ifstream canaryFile(canaryPath);
    std::string canaryLine;
    ASSERT_TRUE(std::getline(canaryFile, canaryLine));
    EXPECT_EQ(canaryLine, "canary");
    (void)unlink(TEST_CLOUD_PUSH_COPY_PATH);
    (void)unlink(canaryPath.c_str());
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_CopyCloudPushRegexFile_FailureKeepsOldLandingCopy, TestSize.Level1)
{
    const std::string oldContent = "^oldlanding[0-9]+\\.example\\.com$\n";
    const std::string newContent = "^newlanding[0-9]+\\.example\\.com$\n";
    if (!PrepareCloudRegexFileOrSkip(oldContent)) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    ASSERT_TRUE(service->CopyCloudPushRegexFile());
    ASSERT_TRUE(WriteFileToString(TEST_CLOUD_PUSH_REGEX_PATH, newContent));
    ASSERT_EQ(mkdir(TEST_CLOUD_PUSH_COPY_TMP_PATH, S_IRWXU | S_IRWXG | S_IROTH | S_IXOTH), 0);
    EXPECT_FALSE(service->CopyCloudPushRegexFile());
    struct stat tmpStat = {};
    ASSERT_EQ(stat(TEST_CLOUD_PUSH_COPY_TMP_PATH, &tmpStat), 0);
    EXPECT_TRUE(S_ISDIR(tmpStat.st_mode));
    std::ifstream copyFile(TEST_CLOUD_PUSH_COPY_PATH);
    std::string copyLine;
    ASSERT_TRUE(std::getline(copyFile, copyLine));
    EXPECT_EQ(copyLine, "^oldlanding[0-9]+\\.example\\.com$");
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_CopyCloudPushRegexFile_SourceSymlinkBlocked, TestSize.Level1)
{
    if (!EnsureCloudRegexTestEnvOrSkip()) {
        GTEST_SKIP() << "regex test dirs under /data/local/tmp unavailable";
    }
    std::string canaryPath = std::string(TEST_CLOUD_PUSH_DIR) + "/prefer_cellular_src_canary.txt";
    ASSERT_TRUE(WriteFileToString(canaryPath, "^srcsymlink[0-9]+\\.example\\.com$\n"));
    ASSERT_EQ(symlink(canaryPath.c_str(), TEST_CLOUD_PUSH_REGEX_PATH), 0);
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    EXPECT_FALSE(service->CopyCloudPushRegexFile());
    std::ifstream canaryFile(canaryPath);
    std::string canaryLine;
    ASSERT_TRUE(std::getline(canaryFile, canaryLine));
    EXPECT_EQ(canaryLine, "^srcsymlink[0-9]+\\.example\\.com$");
    (void)unlink(TEST_CLOUD_PUSH_REGEX_PATH);
    (void)unlink(canaryPath.c_str());
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_CopyCloudPushRegexFile_SourceTooLargeFails, TestSize.Level1)
{
    if (!PrepareCloudRegexFileOrSkip(std::string(TEST_CLOUD_PUSH_OVERSIZE_FILE_SIZE, 'x'))) {
        GTEST_SKIP() << "regex test env unavailable";
    }
    auto service = std::make_shared<NetConnService>();
    PointRegexPathsToTest(service);
    EXPECT_FALSE(service->CopyCloudPushRegexFile());
    EXPECT_FALSE(FileExists(TEST_CLOUD_PUSH_COPY_PATH));
    EXPECT_FALSE(FileExists(TEST_CLOUD_PUSH_COPY_TMP_PATH));
    RemoveTestRegexFiles();
}

HWTEST_F(NetConnServiceTest, NetConnService_NotifyNetworkSelectionChanged_HttpProxyConditional, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    sptr<IRemoteObject> remote = new MockNetIRemoteObject();
    sptr<HttpProxyCallbackForTest> stub = new HttpProxyCallbackForTest(remote);
    int notifications = 0;
    stub->SetCallback([&notifications]() { ++notifications; });
    EXPECT_EQ(service->RegisterHttpProxyCallback(sptr<IHttpProxyCallback>(stub)), NETMANAGER_SUCCESS);
    service->NotifyNetworkSelectionChanged(false);
    EXPECT_EQ(notifications, 0);
    service->NotifyNetworkSelectionChanged(true);
    EXPECT_EQ(notifications, 1);
    EXPECT_EQ(service->UnregisterHttpProxyCallback(sptr<IHttpProxyCallback>(stub)), NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NetConnService_UnregisterNetSupplier_NotifiesHttpProxy, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    sptr<IRemoteObject> remote = new MockNetIRemoteObject();
    sptr<HttpProxyCallbackForTest> stub = new HttpProxyCallbackForTest(remote);
    int notifications = 0;
    stub->SetCallback([&notifications]() { ++notifications; });
    EXPECT_EQ(service->RegisterHttpProxyCallback(sptr<IHttpProxyCallback>(stub)), NETMANAGER_SUCCESS);

    std::set<NetCap> netCaps;
    netCaps.insert(NetCap::NET_CAPABILITY_INTERNET);
    uint32_t supplierId = 0;
    ASSERT_EQ(service->RegisterNetSupplierAsync(NetBearType::BEARER_WIFI, "httpProxyNotifySupplierTest",
        netCaps, supplierId, IPCSkeleton::GetCallingUid()), NETMANAGER_SUCCESS);
    ASSERT_EQ(service->UnregisterNetSupplierAsync(supplierId, false, IPCSkeleton::GetCallingUid()),
        NETMANAGER_SUCCESS);
    EXPECT_EQ(notifications, 1);
    EXPECT_EQ(service->UnregisterHttpProxyCallback(sptr<IHttpProxyCallback>(stub)), NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NetConnService_SendHttpProxyChangeBroadcast_NotifiesRegistered, TestSize.Level1)
{
    auto service = std::make_shared<NetConnService>();
    sptr<IRemoteObject> remote = new MockNetIRemoteObject();
    sptr<HttpProxyCallbackForTest> stub = new HttpProxyCallbackForTest(remote);
    int notifications = 0;
    stub->SetCallback([&notifications]() { ++notifications; });
    EXPECT_EQ(service->RegisterHttpProxyCallback(sptr<IHttpProxyCallback>(stub)), NETMANAGER_SUCCESS);
    HttpProxy httpProxy;
    service->SendHttpProxyChangeBroadcast(httpProxy);
    EXPECT_EQ(notifications, 1);
    EXPECT_EQ(service->UnregisterHttpProxyCallback(sptr<IHttpProxyCallback>(stub)), NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnServiceTest, NetConnServiceDestructor_RemovesHttpProxyCallbacks, TestSize.Level1)
{
    sptr<IRemoteObject> remote = new MockNetIRemoteObject();
    sptr<HttpProxyCallbackForTest> stub = new HttpProxyCallbackForTest(remote);
    int notifications = 0;
    stub->SetCallback([&notifications]() { ++notifications; });
    {
        auto service = std::make_shared<NetConnService>();
        EXPECT_EQ(service->RegisterHttpProxyCallback(sptr<IHttpProxyCallback>(stub)), NETMANAGER_SUCCESS);
    }
    auto fresh = std::make_shared<NetConnService>();
    EXPECT_EQ(fresh->RegisterHttpProxyCallback(sptr<IHttpProxyCallback>(stub)), NETMANAGER_SUCCESS);
    fresh->NotifyHttpProxyChanged();
    EXPECT_EQ(notifications, 1);
    EXPECT_EQ(fresh->UnregisterHttpProxyCallback(sptr<IHttpProxyCallback>(stub)), NETMANAGER_SUCCESS);
}
} // namespace NetManagerStandard
} // namespace OHOS
