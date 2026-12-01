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

#include <atomic>
#include <chrono>
#include <functional>
#include <gtest/gtest.h>
#include <thread>

#include "message_parcel.h"
#ifdef GTEST_API_
#define private public
#define protected public
#endif
#include "common_net_conn_callback_test.h"
#include "i_net_conn_callback.h"
#include "net_conn_client.h"
#include "net_conn_constants.h"
#include "net_conn_types.h"
#include "net_factoryreset_callback_stub.h"
#include "net_interface_callback_stub.h"
#include "net_interface_config.h"
#include "net_manager_constants.h"
#include "netmanager_base_test_security.h"
#include "network.h"
#include "network_security_config.h"
#include "refresh_http_proxy_callback_stub.h"
#include "common_mock_net_conn_service.h"
#include "ffrt.h"

namespace OHOS {
namespace NetManagerStandard {
namespace {
using namespace testing;
using namespace testing::ext;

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
    "0123456789qwertyuiopasdfghjklzxcvbnm[]:;<>?!@#$%^&*()qwdqwrtfasfj4897qwe465791qwr87tq4fq7t8qt4654qwr";
constexpr const char *TEST_LONG_EXCLUSION_LIST =
    "www.test0.com,www.test1.com,www.test2.com,www.test3.com,www.test4.com,www.test5.com,www.test6.com,www.test7.com,"
    "www.test8.com,www.test9.com,www.test10.com,www.test11.com,www.test12.com,www.test12.com,www.test12.com,www.test13."
    "com,www.test14.com,www.test15.com,www.test16.com,www.test17.com,www.test18.com,www.test19.com,www.test20.com";
constexpr const char *TEST_IFACE = "eth0";
constexpr const char *PROXY_NAME = "123456789";
constexpr const int32_t PROXY_NAME_SIZE = 9;
constexpr size_t TEST_STATUS_LIST_SIZE = 1;
constexpr const int32_t INVALID_VALUE = 100;
constexpr uint16_t TEST_HTTP_PROXY_PORT = 8080;
constexpr uint16_t TEST_APP_HTTP_PROXY_PORT = 9090;
constexpr uint16_t TEST_UPDATED_HTTP_PROXY_PORT = 8081;
constexpr int32_t NOTIFIED_TWICE = 2;
constexpr int32_t NOTIFIED_THREE_TIMES = 3;
constexpr int32_t NOTIFIED_FOUR_TIMES = 4;
constexpr int32_t NOTIFIED_FIVE_TIMES = 5;
constexpr char TEST_PROXY_CREDENTIAL[] = "secret";
constexpr int32_t TEST_QUIESCE_TIMEOUT_MS = 3000; // keep in sync with NET_CONN_CALLBACK_QUIESCE_TIMEOUT_MS
                                                   // in frameworks/native/netconnclient/src/net_conn_client.cpp
constexpr int32_t TEST_QUIESCE_BLOCK_MS = 500;
constexpr int32_t TEST_QUIESCE_LEAST_MS = 400;
constexpr int32_t TEST_QUIESCE_SPIN_ROUND = 200;
constexpr int32_t TEST_QUIESCE_SPIN_INTERVAL_MS = 10;
constexpr int32_t TEST_PEER_REMOVE_WAIT_ROUND =
    (TEST_QUIESCE_TIMEOUT_MS + TEST_QUIESCE_BLOCK_MS + 1000) / TEST_QUIESCE_SPIN_INTERVAL_MS;
constexpr int32_t TEST_RACE_ROUNDS = 20;
constexpr int32_t TEST_RACE_TIME_LIMIT_MS = 20000;

class ProgrammableNetConnCallbackTest : public IRemoteStub<INetConnCallback> {
public:
    ProgrammableNetConnCallbackTest() = default;
    ~ProgrammableNetConnCallbackTest()
    {
        if (dtorHook_ != nullptr) {
            dtorHook_();
        }
    }

    int32_t NetAvailable(sptr<NetHandle> &netHandle) override
    {
        ++netAvailableCount_;
        if (hook_ != nullptr) {
            hook_();
        }
        return NETMANAGER_SUCCESS;
    }

    int32_t NetCapabilitiesChange(sptr<NetHandle> &netHandle, const sptr<NetAllCapabilities> &netAllCap) override
    {
        return NETMANAGER_SUCCESS;
    }

    int32_t NetConnectionPropertiesChange(sptr<NetHandle> &netHandle, const sptr<NetLinkInfo> &info) override
    {
        return NETMANAGER_SUCCESS;
    }

    int32_t NetLost(sptr<NetHandle> &netHandle) override
    {
        return NETMANAGER_SUCCESS;
    }

    int32_t NetUnavailable() override
    {
        return NETMANAGER_SUCCESS;
    }

    int32_t NetBlockStatusChange(sptr<NetHandle> &netHandle, bool blocked) override
    {
        return NETMANAGER_SUCCESS;
    }

    std::atomic<int32_t> netAvailableCount_{0};
    std::function<void()> hook_;
    std::function<void()> dtorHook_;
};
} // namespace

class NetConnClientTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();

    sptr<MockINetConnService> mockNetConnService = sptr<MockINetConnService>::MakeSptr();
};

void NetConnClientTest::SetUpTestCase() {}

void NetConnClientTest::TearDownTestCase() {}

void NetConnClientTest::SetUp() {}

void NetConnClientTest::TearDown() {}

class INetFactoryResetCallbackTest : public IRemoteStub<INetFactoryResetCallback> {
public:
    INetFactoryResetCallbackTest() = default;

    int32_t OnNetFactoryReset()
    {
        return 0;
    }
};

/**
 * @tc.name: GetDefaultNetTest001
 * @tc.desc: Test NetConnClient::GetDefaultNet, not applying for
 * permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetDefaultNetTest001, TestSize.Level1)
{
    std::cout << "GetDefaultNetTest001 In" << std::endl;
    NetHandle handle;
    auto ret = NetConnClient::GetInstance().GetDefaultNet(handle);
    ASSERT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: GetDefaultNetTest002
 * @tc.desc: Test NetConnClient::GetDefaultNet, not applying for
 * permission,return NETMANAGER_SUCCESS
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetDefaultNetTest002, TestSize.Level1)
{
    std::cout << "GetDefaultNetTest002 In" << std::endl;
    NetManagerBaseAccessToken token;
    NetHandle handle;
    int32_t netId = 0;
    auto ret = NetConnClient::GetInstance().GetDefaultNet(handle);
    netId = handle.GetNetId();
    if (netId == 0) {
        std::cout << "No network" << std::endl;
        ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
    } else if (netId >= 100 && netId <= MAX_NET_ID) {
        std::cout << "Get default network id:" << netId << std::endl;
        ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
    } else {
        ASSERT_FALSE(ret == NETMANAGER_SUCCESS);
    }
}

/**
 * @tc.name: HasDefaultNetTest001
 * @tc.desc: Test NetConnClient::HasDefaultNet,not applying for
 * permission, return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, HasDefaultNetTest001, TestSize.Level1)
{
    bool bFlag = false;
    auto ret = NetConnClient::GetInstance().HasDefaultNet(bFlag);
    ASSERT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: HasDefaultNetTest002
 * @tc.desc: Test NetConnClient::HasDefaultNet, applying for
 * permission, return NETMANAGER_SUCCESS
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, HasDefaultNetTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    bool bFlag = false;
    auto ret = NetConnClient::GetInstance().HasDefaultNet(bFlag);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

/**
 * @tc.name: GetNetCapabilitiesTest001
 * @tc.desc: Test NetConnClient::GetNetCapabilities, In the absence of
 * permission, GetDefaultNet return NETMANAGER_ERR_PERMISSION_DENIED and
 * GetNetCapabilities return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetNetCapabilitiesTest001, TestSize.Level1)
{
    NetHandle handle;
    int32_t ret = NetConnClient::GetInstance().GetDefaultNet(handle);
    ASSERT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);

    NetAllCapabilities netAllCap;
    ret = NetConnClient::GetInstance().GetNetCapabilities(handle, netAllCap);
    ASSERT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: GetNetCapabilitiesTest002
 * @tc.desc: Test NetConnClient::GetNetCapabilities:In the absence of
 * permission, GetDefaultNet return NETMANAGER_ERR_PERMISSION_DENIED, and
 * after add permission GetNetCapabilities return NET_CONN_ERR_INVALID_NETWORK
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetNetCapabilitiesTest002, TestSize.Level1)
{
    NetHandle handle;
    int32_t ret = NetConnClient::GetInstance().GetDefaultNet(handle);
    ASSERT_TRUE(ret == NETMANAGER_ERR_PERMISSION_DENIED);

    NetManagerBaseAccessToken token;
    NetAllCapabilities netAllCap;
    ret = NetConnClient::GetInstance().GetNetCapabilities(handle, netAllCap);
    ASSERT_TRUE(ret == NET_CONN_ERR_INVALID_NETWORK);
}

/**
 * @tc.name: GetNetCapabilitiesTest003
 * @tc.desc: Test NetConnClient::GetNetCapabilities:Apply for permission at
 * first, when net is connected,return NET_CONN_SUCCESS, or net is not connected,return
 * NET_CONN_ERR_INVALID_NETWORK
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetNetCapabilitiesTest003, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    NetHandle handle;
    int32_t ret = NetConnClient::GetInstance().GetDefaultNet(handle);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);

    NetAllCapabilities netAllCap;
    ret = NetConnClient::GetInstance().GetNetCapabilities(handle, netAllCap);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS || ret == NET_CONN_ERR_INVALID_NETWORK);
}

/**
 * @tc.name: SetAirplaneModeTest001
 * @tc.desc: Test NetConnClient::SetAirplaneMode
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetAirplaneModeTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    auto ret = NetConnClient::GetInstance().SetAirplaneMode(true);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: SetAirplaneModeTest002
 * @tc.desc: Test NetConnClient::SetAirplaneMode
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetAirplaneModeTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    auto ret = NetConnClient::GetInstance().SetAirplaneMode(false);
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: IsDefaultNetMeteredTest001
 * @tc.desc: if no permission,NetConnClient::IsDefaultNetMetered return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, IsDefaultNetMeteredTest001, TestSize.Level1)
{
    bool bRes = false;
    auto ret = NetConnClient::GetInstance().IsDefaultNetMetered(bRes);
    ASSERT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
    ASSERT_TRUE(bRes == false);
}

/**
 * @tc.name: IsDefaultNetMeteredTest002
 * @tc.desc: Test NetConnClient::IsDefaultNetMetered
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, IsDefaultNetMeteredTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    bool bRes = false;
    auto ret = NetConnClient::GetInstance().IsDefaultNetMetered(bRes);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest001
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {"testHttpProxy", 0, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest002
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN1, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest003
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest003, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN2, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest004
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest004, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN3, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest005
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest005, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN4, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest006
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest006, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN5, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest007
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest007, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN6, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest008
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest008, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN7, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest09
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest09, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN8, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest10
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest10, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN9, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest11
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest11, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN10, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest012
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest012, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_IPV4_ADDR, 8080, {}};
    SecureData name;
    name.append(PROXY_NAME, PROXY_NAME_SIZE);
    SecureData pwd;
    pwd.append(PROXY_NAME, PROXY_NAME_SIZE);
    httpProxy.SetUserName(name);
    httpProxy.SetPassword(pwd);
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest013
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest013, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_IPV6_ADDR, 8080, {}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest14
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest14, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_LONG_HOST, 8080, {TEST_LONG_EXCLUSION_LIST}};
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest015
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest015, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy;
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: SetGlobalHttpProxyTest016
 * @tc.desc: Test NetConnClient::SetGlobalHttpProxy.not applying for permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetGlobalHttpProxyTest016, TestSize.Level1)
{
    HttpProxy httpProxy = {TEST_IPV4_ADDR, 8080, {}};
    SecureData name;
    SecureData pwd;
    name.append(PROXY_NAME, PROXY_NAME_SIZE);
    pwd.append(PROXY_NAME, PROXY_NAME_SIZE);
    httpProxy.SetUserName(name);
    httpProxy.SetPassword(pwd);
    auto ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: GetGlobalHttpProxyTest001
 * @tc.desc: Test NetConnClient::GetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetGlobalHttpProxyTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_IPV4_ADDR, 8080, {}};
    int32_t ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);

    HttpProxy getGlobalHttpProxy;
    ret = NetConnClient::GetInstance().GetGlobalHttpProxy(getGlobalHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
    ASSERT_TRUE(getGlobalHttpProxy.GetHost() == TEST_IPV4_ADDR);
}

/**
 * @tc.name: GetGlobalHttpProxyTest002
 * @tc.desc: Test NetConnClient::GetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetGlobalHttpProxyTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_IPV6_ADDR, 8080, {}};
    int32_t ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);

    HttpProxy getGlobalHttpProxy;
    ret = NetConnClient::GetInstance().GetGlobalHttpProxy(getGlobalHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
    ASSERT_TRUE(getGlobalHttpProxy.GetHost() == TEST_IPV6_ADDR);
}

/**
 * @tc.name: GetGlobalHttpProxyTest003
 * @tc.desc: Test NetConnClient::GetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetGlobalHttpProxyTest003, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy = {TEST_DOMAIN2, 8080, {}};
    int32_t ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);

    HttpProxy getGlobalHttpProxy;
    ret = NetConnClient::GetInstance().GetGlobalHttpProxy(getGlobalHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
    ASSERT_TRUE(getGlobalHttpProxy.GetHost() == TEST_DOMAIN2);
}

/**
 * @tc.name: GetGlobalHttpProxyTest004
 * @tc.desc: Test NetConnClient::GetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetGlobalHttpProxyTest004, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy validHttpProxy = {TEST_IPV4_ADDR, 8080, {}};
    int32_t ret = NetConnClient::GetInstance().SetGlobalHttpProxy(validHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);

    HttpProxy getGlobalHttpProxy;
    ret = NetConnClient::GetInstance().GetGlobalHttpProxy(getGlobalHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
    ASSERT_TRUE(getGlobalHttpProxy.GetHost() == TEST_IPV4_ADDR);
}

/**
 * @tc.name: GetGlobalHttpProxyTest005
 * @tc.desc: Test NetConnClient::GetGlobalHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetGlobalHttpProxyTest005, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy httpProxy;
    int32_t ret = NetConnClient::GetInstance().SetGlobalHttpProxy(httpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);

    HttpProxy getGlobalHttpProxy;
    ret = NetConnClient::GetInstance().GetGlobalHttpProxy(getGlobalHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
    ASSERT_TRUE(getGlobalHttpProxy.GetHost().empty());
}

/**
 * @tc.name: GetDefaultHttpProxyTest001
 * @tc.desc: Test NetConnClient::GetDefaultHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetDefaultHttpProxyTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy validHttpProxy = {TEST_IPV4_ADDR, 8080, {}};
    int32_t ret = NetConnClient::GetInstance().SetGlobalHttpProxy(validHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);

    HttpProxy defaultHttpProxy;
    ret = NetConnClient::GetInstance().GetDefaultHttpProxy(defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
    ASSERT_TRUE(defaultHttpProxy.GetHost() == TEST_IPV4_ADDR);
}

/**
 * @tc.name: GetDefaultHttpProxyTest002
 * @tc.desc: Test NetConnClient::GetDefaultHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetDefaultHttpProxyTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    HttpProxy globalHttpProxy;
    int32_t ret = NetConnClient::GetInstance().SetGlobalHttpProxy(globalHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);

    HttpProxy defaultHttpProxy;
    ret = NetConnClient::GetInstance().GetDefaultHttpProxy(defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: GetDefaultHttpProxyTest003
 * @tc.desc: Test NetConnClient::SetAppNet and NetConnClient::GetDefaultHttpProxy
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetDefaultHttpProxyTest003, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    int32_t netId = 102;
    int32_t ret = NetConnClient::GetInstance().SetAppNet(netId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    HttpProxy defaultHttpProxy;
    ret = NetConnClient::GetInstance().GetDefaultHttpProxy(defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);

    int32_t cancelNetId = 0;
    ret = NetConnClient::GetInstance().SetAppNet(cancelNetId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = NetConnClient::GetInstance().GetDefaultHttpProxy(defaultHttpProxy);
    ASSERT_TRUE(ret == NET_CONN_SUCCESS);
}

/**
 * @tc.name: RegisterNetSupplier001
 * @tc.desc: Test NetConnClient::RegisterNetSupplier
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetSupplier001, TestSize.Level1)
{
    uint32_t supplierId = 100;
    NetBearType netBearType = BEARER_WIFI;
    const std::string ident = "";
    std::set<NetCap> netCaps = {NET_CAPABILITY_INTERNET};
    auto ret = NetConnClient::GetInstance().RegisterNetSupplier(netBearType, ident, netCaps, supplierId);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: RegisterNetSupplier002
 * @tc.desc: Test NetConnClient::RegisterNetSupplier
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetSupplier002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    uint32_t supplierId = 100;
    NetBearType netBearType = BEARER_WIFI;
    const std::string ident = "";
    std::set<NetCap> netCaps = {NET_CAPABILITY_INTERNET};
    auto ret = NetConnClient::GetInstance().RegisterNetSupplier(netBearType, ident, netCaps, supplierId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: UnregisterNetSupplier001
 * @tc.desc: Test NetConnClient::UnregisterNetSupplier
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, UnregisterNetSupplier001, TestSize.Level1)
{
    uint32_t supplierId = 100;
    auto ret = NetConnClient::GetInstance().UnregisterNetSupplier(supplierId);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: UnregisterNetSupplier002
 * @tc.desc: Test NetConnClient::UnregisterNetSupplier
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, UnregisterNetSupplier002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    uint32_t supplierId = 100;
    auto ret = NetConnClient::GetInstance().UnregisterNetSupplier(supplierId);
    EXPECT_EQ(ret, NET_CONN_ERR_NO_SUPPLIER);
}

/**
 * @tc.name: RegisterNetSupplierCallbackTest001
 * @tc.desc: Test NetConnClient::RegisterNetSupplierCallback
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetSupplierCallbackTest001, TestSize.Level1)
{
    uint32_t supplierId = 100;
    sptr<NetSupplierCallbackBase> callback = new (std::nothrow) NetSupplierCallbackBase();
    ASSERT_NE(callback, nullptr);
    auto ret = NetConnClient::GetInstance().RegisterNetSupplierCallback(supplierId, callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: RegisterNetSupplierCallbackTest002
 * @tc.desc: Test NetConnClient::RegisterNetSupplierCallback
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetSupplierCallbackTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    uint32_t supplierId = 100;
    sptr<NetSupplierCallbackBase> callback = new (std::nothrow) NetSupplierCallbackBase();
    ASSERT_NE(callback, nullptr);
    auto ret = NetConnClient::GetInstance().RegisterNetSupplierCallback(supplierId, callback);
    EXPECT_EQ(ret, NET_CONN_ERR_NO_SUPPLIER);
}

/**
 * @tc.name: RegisterNetSupplierCallbackTest003
 * @tc.desc: Test NetConnClient::RegisterNetSupplierCallback
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetSupplierCallbackTest003, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    NetBearType bearerType = BEARER_CELLULAR;
    std::set<NetCap> netCaps{NET_CAPABILITY_INTERNET};
    std::string ident = "ident";
    uint32_t supplierId = 0;
    int32_t result = NetConnClient::GetInstance().RegisterNetSupplier(bearerType, ident, netCaps, supplierId);
    ASSERT_TRUE(result == NETMANAGER_SUCCESS);
    sptr<NetSupplierCallbackBase> callback = new (std::nothrow) NetSupplierCallbackBase();
    ASSERT_NE(callback, nullptr);
    auto ret = NetConnClient::GetInstance().RegisterNetSupplierCallback(supplierId, callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: RegisterNetSupplierCallbackTest004
 * @tc.desc: Test NetConnClient::RegisterNetSupplierCallback
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetSupplierCallbackTest004, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    uint32_t supplierId = 0;
    sptr<NetSupplierCallbackBase> callback;
    auto ret = NetConnClient::GetInstance().RegisterNetSupplierCallback(supplierId, callback);
    EXPECT_EQ(ret, NET_CONN_ERR_NO_SUPPLIER);
}

/**
 * @tc.name: SetAppNetTest001
 * @tc.desc: Test NetConnClient::SetAppNet, if param is invalid, SetAppNet return NET_CONN_ERR_INVALID_NETWORK
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetAppNetTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    int32_t netId = 99;
    auto ret = NetConnClient::GetInstance().SetAppNet(netId);
    EXPECT_EQ(ret, NET_CONN_ERR_INVALID_NETWORK);
}

/**
 * @tc.name: SetAppNetTest002
 * @tc.desc: Test NetConnClient::SetAppNet, if param is valid, SetAppNet return NETMANAGER_SUCCESS
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SetAppNetTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    int32_t netId = 102;
    auto ret = NetConnClient::GetInstance().SetAppNet(netId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    int32_t cancelNetId = 0;
    ret = NetConnClient::GetInstance().SetAppNet(cancelNetId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: GetAppNetTest001
 * @tc.desc: Test NetConnClient::GetAppNet, return NetId set by SetAppNet
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetAppNetTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    int32_t netId = 102;
    auto ret = NetConnClient::GetInstance().SetAppNet(netId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    int32_t getNetId = 0;
    NetConnClient::GetInstance().GetAppNet(getNetId);
    EXPECT_EQ(getNetId, netId);

    int32_t cancelNetId = 0;
    ret = NetConnClient::GetInstance().SetAppNet(cancelNetId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: ProtectProcessNet001
 * @tc.desc: Test NetConnClient::ProtectProcessNet, return NETMANAGER_SUCCESS
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, ProtectProcessNet001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    auto ret = NetConnClient::GetInstance().ProtectProcessNet();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: RegisterNetConnCallback001
 * @tc.desc: Test NetConnClient::RegisterNetConnCallback, not applying for
 * permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetConnCallback001, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, RegisterNetConnCallback(_, _, _)).WillRepeatedly(Return(0));
    EXPECT_CALL(*mockNetConnService, UnregisterNetConnCallback(_)).WillRepeatedly(Return(0));
    NetManagerBaseAccessToken token;
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    int32_t ret = netConnClient->RegisterNetConnCallback(callback);
    ret = netConnClient->UnregisterNetConnCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: RegisterNetConnCallback002
 * @tc.desc: Test NetConnClient::RegisterNetConnCallback, not applying for
 * permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetConnCallback002, TestSize.Level1)
{
    sptr<NetSpecifier> netSpecifier = nullptr;
    sptr<INetConnCallbackTest> callback = new (std::nothrow) INetConnCallbackTest();
    uint32_t timesOut = 1;
    auto ret = NetConnClient::GetInstance().RegisterNetConnCallback(netSpecifier, callback, timesOut);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
}

/**
 * @tc.name: RegisterNetConnCallback002
 * @tc.desc: Test NetConnClient::RegisterNetConnCallback, not applying for
 * permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetConnCallback003, TestSize.Level1)
{
    sptr<NetSpecifier> netSpecifier = new (std::nothrow) NetSpecifier();
    sptr<INetConnCallbackTest> callback = new (std::nothrow) INetConnCallbackTest();
    uint32_t timesOut = 1;
    auto ret = NetConnClient::GetInstance().RegisterNetConnCallback(netSpecifier, callback, timesOut);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
}

/**
 * @tc.name: RegisterNetConnCallback004
 * @tc.desc: Test NetConnClient::RegisterNetConnCallback, not applying for
 * permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetConnCallback004, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, RegisterNetConnCallback(_, _, _)).WillRepeatedly(Return(0));
    EXPECT_CALL(*mockNetConnService, UnregisterNetConnCallback(_)).WillRepeatedly(Return(0));
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapabilities({NET_CAPABILITY_INTERNET, NET_CAPABILITY_NOT_VPN});
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    uint32_t timesOut = 1;
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    auto ret = netConnClient->RegisterNetConnCallback(netSpecifier, callback, timesOut);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = netConnClient->RegisterNetConnCallback(netSpecifier, callback, timesOut);
    EXPECT_GE(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: RegisterNetConnCallback001
 * @tc.desc: Test NetConnClient::RegisterNetConnCallback, not applying for
 * permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, UnRegisterNetConnCallback001, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, RegisterNetConnCallback(_, _, _)).WillRepeatedly(Return(0));
    EXPECT_CALL(*mockNetConnService, UnregisterNetConnCallback(_)).WillRepeatedly(Return(0));
    sptr<INetConnCallbackTest> callback1 = sptr<INetConnCallbackTest>::MakeSptr();
    sptr<INetConnCallbackTest> callback2 = sptr<INetConnCallbackTest>::MakeSptr();
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    int32_t ret = netConnClient->UnregisterNetConnCallback(callback1);
    ret = netConnClient->RegisterNetConnCallback(callback1);
    ret = netConnClient->RegisterNetConnCallback(callback2);
    ret = netConnClient->UnregisterNetConnCallback(callback1);
    ret = netConnClient->UnregisterNetConnCallback(callback2);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: RequestNetConnection001
 * @tc.desc: Test NetConnClient::RequestNetConnection, not applying for
 * permission,return NETMANAGER_SUCCESS
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RequestNetConnection001, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, RequestNetConnection(_, _, _)).WillRepeatedly(Return(0));
    EXPECT_CALL(*mockNetConnService, UnregisterNetConnCallback(_)).WillRepeatedly(Return(0));
    NetManagerBaseAccessToken token;
    sptr<NetSpecifier> netSpecifier = new (std::nothrow) NetSpecifier();
    netSpecifier->netCapabilities_.bearerTypes_.emplace(NetManagerStandard::BEARER_CELLULAR);
    netSpecifier->netCapabilities_.netCaps_.emplace(NetManagerStandard::NET_CAPABILITY_INTERNAL_DEFAULT);
    sptr<INetConnCallbackTest> callback = new (std::nothrow) INetConnCallbackTest();
    uint32_t timesOut = 0;
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    auto ret = netConnClient->RequestNetConnection(netSpecifier, callback, timesOut);
    ret = netConnClient->UnregisterNetConnCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: RequestNetConnection002
 * @tc.desc: Test NetConnClient::RequestNetConnection, not applying for
 * permission,return NETMANAGER_ERR_PARAMETER_ERROR
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RequestNetConnection002, TestSize.Level1)
{
    sptr<NetSpecifier> netSpecifier = nullptr;
    sptr<INetConnCallbackTest> callback = new (std::nothrow) INetConnCallbackTest();
    uint32_t timesOut = 1;
    auto ret = NetConnClient::GetInstance().RequestNetConnection(netSpecifier, callback, timesOut);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
}

/**
 * @tc.name: RequestNetConnection003
 * @tc.desc: Test NetConnClient::RequestNetConnection, not applying for
 * permission,return NETMANAGER_ERR_PARAMETER_ERROR
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RequestNetConnection003, TestSize.Level1)
{
    sptr<NetSpecifier> netSpecifier = new (std::nothrow) NetSpecifier();
    sptr<INetConnCallbackTest> callback = new (std::nothrow) INetConnCallbackTest();
    uint32_t timesOut = 1;
    auto ret = NetConnClient::GetInstance().RequestNetConnection(netSpecifier, callback, timesOut);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
}

/**
 * @tc.name: RequestNetConnection004
 * @tc.desc: Test NetConnClient::RequestNetConnection, not applying for
 * permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RequestNetConnection004, TestSize.Level1)
{
    sptr<NetSpecifier> netSpecifier = new (std::nothrow) NetSpecifier();
    netSpecifier->netCapabilities_.bearerTypes_.emplace(NetManagerStandard::BEARER_CELLULAR);
    netSpecifier->netCapabilities_.netCaps_.emplace(NetManagerStandard::NET_CAPABILITY_INTERNAL_DEFAULT);
    sptr<INetConnCallbackTest> callback = new (std::nothrow) INetConnCallbackTest();
    uint32_t timesOut = 0;
    auto ret = NetConnClient::GetInstance().RequestNetConnection(netSpecifier, callback, timesOut);
    ret = NetConnClient::GetInstance().UnregisterNetConnCallback(callback);
    EXPECT_GE(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: RequestNetConnection005
 * @tc.desc: Test NetConnClient::RequestNetConnection, not applying for
 * permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RequestNetConnection005, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, RequestNetConnection(_, _, _)).WillRepeatedly(Return(0));
    EXPECT_CALL(*mockNetConnService, UnregisterNetConnCallback(_)).WillRepeatedly(Return(0));
    auto netSpecifier = sptr<NetSpecifier>::MakeSptr();
    netSpecifier->SetCapabilities({NET_CAPABILITY_INTERNET, NET_CAPABILITY_NOT_VPN});
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    uint32_t timesOut = 1;
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    auto ret = netConnClient->RequestNetConnection(netSpecifier, callback, timesOut);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = netConnClient->RequestNetConnection(netSpecifier, callback, timesOut);
    EXPECT_GE(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: UpdateNetSupplierInfo001
 * @tc.desc: Test NetConnClient::UpdateNetSupplierInfo, not applying for
 * permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, UpdateNetSupplierInfo001, TestSize.Level1)
{
    auto &client = NetConnClient::GetInstance();
    uint32_t supplierId = 1;
    sptr<NetSupplierInfo> netSupplierInfo = new (std::nothrow) NetSupplierInfo;
    int32_t ret = client.UpdateNetSupplierInfo(supplierId, netSupplierInfo);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: UpdateNetSupplierInfo002
 * @tc.desc: Test NetConnClient::UpdateNetSupplierInfo, not applying for
 * permission,return NETMANAGER_ERR_PERMISSION_DENIED
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, UpdateNetSupplierInfo002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    auto &client = NetConnClient::GetInstance();
    uint32_t supplierId = 1;
    sptr<NetSupplierInfo> netSupplierInfo = new NetSupplierInfo;
    netSupplierInfo->isAvailable_ = true;
    netSupplierInfo->isRoaming_ = true;
    netSupplierInfo->strength_ = 0x64;
    netSupplierInfo->frequency_ = 0x10;
    int32_t ret = client.UpdateNetSupplierInfo(supplierId, netSupplierInfo);
    EXPECT_EQ(ret, NET_CONN_ERR_NO_SUPPLIER);
}

/**
 * @tc.name: UpdateNetSupplierInfo003
 * @tc.desc: Test NetConnClient::UpdateNetSupplierInfo,return NETMANAGER_SUCCESS
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, UpdateNetSupplierInfo003, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    NetBearType netBearType = BEARER_CELLULAR;
    std::set<NetCap> netCaps{NET_CAPABILITY_INTERNET};
    std::string ident = "ident";
    uint32_t supplierId = 0;
    auto &client = NetConnClient::GetInstance();
    client.RegisterNetSupplier(netBearType, ident, netCaps, supplierId);

    sptr<NetSupplierInfo> netSupplierInfo = new NetSupplierInfo;
    netSupplierInfo->isAvailable_ = true;
    netSupplierInfo->isRoaming_ = true;
    netSupplierInfo->strength_ = 0x64;
    netSupplierInfo->frequency_ = 0x10;
    netSupplierInfo->score_ = 55;
    int32_t ret = client.UpdateNetSupplierInfo(supplierId, netSupplierInfo);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: GetNetInterfaceConfigurationTest001
 * @tc.desc: Test NetConnClient::GetNetInterfaceConfiguration
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetNetInterfaceConfigurationTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    NetInterfaceConfiguration config;
    auto ret = NetConnClient::GetInstance().GetNetInterfaceConfiguration(TEST_IFACE, config);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: GetNetInterfaceConfigurationTest001
 * @tc.desc: Test NetConnClient::GetNetInterfaceConfiguration
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetNetInterfaceConfigurationTest002, TestSize.Level1)
{
    NetInterfaceConfiguration config;
    auto ret = NetConnClient::GetInstance().GetNetInterfaceConfiguration(TEST_IFACE, config);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: RegisterNetInterfaceCallbackTest001
 * @tc.desc: Test NetConnClient::RegisterNetInterfaceCallback
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetInterfaceCallbackTest001, TestSize.Level1)
{
    sptr<INetInterfaceStateCallback> callback = new (std::nothrow) NetInterfaceStateCallbackStub();
    int32_t ret = NetConnClient::GetInstance().RegisterNetInterfaceCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
    ret = NetConnClient::GetInstance().UnregisterNetInterfaceCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: RegisterNetInterfaceCallbackTest002
 * @tc.desc: Test NetConnClient::RegisterNetInterfaceCallback
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetInterfaceCallbackTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    sptr<INetInterfaceStateCallback> callback = new (std::nothrow) NetInterfaceStateCallbackStub();
    int32_t ret = NetConnClient::GetInstance().RegisterNetInterfaceCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = NetConnClient::GetInstance().UnregisterNetInterfaceCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: SystemReadyTest002
 * @tc.desc: Test NetConnClient::SystemReady
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, SystemReadyTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->SystemReady();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: UpdateNetLinkInfoTest002
 * @tc.desc: Test NetConnClient::UpdateNetLinkInfo
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, UpdateNetLinkInfoTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    uint32_t supplierId = 1;
    sptr<NetLinkInfo> netLinkInfo = std::make_unique<NetLinkInfo>().release();
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->UpdateNetLinkInfo(supplierId, netLinkInfo);
    EXPECT_EQ(ret, NET_CONN_ERR_NO_SUPPLIER);
}

/**
 * @tc.name: GetAllNetsTest002
 * @tc.desc: Test NetConnClient::GetAllNets
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetAllNetsTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    std::list<sptr<NetHandle>> netList;
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->GetAllNets(netList);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: GetConnectionPropertiesTest002
 * @tc.desc: Test NetConnClient::GetConnectionProperties
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetConnectionPropertiesTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    NetHandle netHandle;
    NetLinkInfo info;
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->GetConnectionProperties(netHandle, info);
    EXPECT_EQ(ret, NET_CONN_ERR_INVALID_NETWORK);
}

/**
 * @tc.name: GetIfaceNameIdentMapsTest001
 * @tc.desc: Test NetConnClient::GetIfaceNameIdentMaps
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, GetIfaceNameIdentMapsTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    SafeMap<std::string, std::string> data;
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->GetIfaceNameIdentMaps(NetBearType::BEARER_CELLULAR,
                                                                                        data);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: BindSocketTest002
 * @tc.desc: Test NetConnClient::BindSocket
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, BindSocketTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    NetConnClient::NetConnDeathRecipient deathRecipient(*DelayedSingleton<NetConnClient>::GetInstance());
    sptr<IRemoteObject> remote = nullptr;
    deathRecipient.OnRemoteDied(remote);
    int32_t socketFd = 0;
    int32_t netId = 99;
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->BindSocket(socketFd, netId);
    EXPECT_EQ(ret, NET_CONN_ERR_INVALID_NETWORK);
    netId = 101;
    ret = DelayedSingleton<NetConnClient>::GetInstance()->BindSocket(socketFd, netId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: NetDetectionTest002
 * @tc.desc: Test NetConnClient::NetDetection
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, NetDetectionTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    NetHandle netHandle;
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->NetDetection(netHandle);
    EXPECT_GE(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: NetDetectionTest003
 * @tc.desc: Test NetConnClient::NetDetection
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, NetDetectionTest003, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    std::string rawUrl = "http://www.baidu.com";
    PortalResponse resp;
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->NetDetection(rawUrl, resp);
    EXPECT_GE(ret, 0);
}

HWTEST_F(NetConnClientTest, NetworkRouteTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    int32_t netId = 10;
    std::string ifName = "wlan0";
    std::string destination = "0.0.0.0/0";
    std::string nextHop = "0.0.0.1234";

    int32_t ret = NetConnClient::GetInstance().AddNetworkRoute(netId, ifName, destination, nextHop);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
    ret = NetConnClient::GetInstance().RemoveNetworkRoute(netId, ifName, destination, nextHop);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetConnClientTest, InterfaceAddressTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    std::string ifName = "wlan0";
    std::string ipAddr = "0.0.0.1";
    int32_t prefixLength = 23;

    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->AddInterfaceAddress(ifName, ipAddr, prefixLength);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = DelayedSingleton<NetConnClient>::GetInstance()->DelInterfaceAddress(ifName, ipAddr, prefixLength);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, SetNetInterfaceIpAddressTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    std::string ifName = "wlan0";
    std::string ipAddr = "0.0.0.1";

    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->SetNetInterfaceIpAddress(ifName, ipAddr);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, StaticArpTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    std::string ifName = "wlan0";
    std::string ipAddr = "123.12.12.123";
    std::string macAddr = "12:23:34:12:12:11";
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->AddStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ipAddr = "1234";
    macAddr = "12:23:34:12:12:11";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->AddStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);

    ipAddr = "123.12.12.123";
    macAddr = "12:234:34";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->AddStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
}

HWTEST_F(NetConnClientTest, StaticArpTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    std::string ipAddr = "123.12.12.123";
    std::string macAddr = "12:23:34:12:12:11";
    std::string ifName = "wlan0";
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->DelStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ipAddr = "123.12.12.123";
    macAddr = "12:23:34:12:12:11";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->DelStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_ERR_OPERATION_FAILED);

    ipAddr = "123.12.12.1235678";
    macAddr = "12:23:34:12:12:11";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->DelStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);

    ipAddr = "123.12.12.123";
    macAddr = "12:23:34:12:12";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->DelStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);

    ipAddr = "123.12.12.123";
    macAddr = "12:23:34:12:12:11";
    ifName = "";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->DelStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_ERR_OPERATION_FAILED);
}

HWTEST_F(NetConnClientTest, StaticIpv6AddrTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    std::string ifName = "chba0";
    std::string ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    std::string macAddr = "12:23:34:12:12:11";
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->AddStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_TRUE(ret == NETMANAGER_ERR_PERMISSION_DENIED || ret == NETMANAGER_SUCCESS);

    ipAddr = "1234";
    macAddr = "12:23:34:12:12:11";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->AddStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);

    ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    macAddr = "12:234:34";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->AddStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
}

HWTEST_F(NetConnClientTest, StaticIpv6AddrTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    std::string ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    std::string macAddr = "12:23:34:12:12:11";
    std::string ifName = "chba0";
    int32_t ret = DelayedSingleton<NetConnClient>::GetInstance()->DelStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_TRUE(ret == NETMANAGER_ERR_PERMISSION_DENIED || ret == NETMANAGER_SUCCESS);

    ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    macAddr = "12:23:34:12:12:11";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->DelStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_NE(ret, NETMANAGER_ERR_OPERATION_FAILED);

    ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334677";
    macAddr = "12:23:34:12:12:11";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->DelStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);

    ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    macAddr = "12:23:34:12:12";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->DelStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_NE(ret, NETMANAGER_ERR_PARAMETER_ERROR);

    ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    macAddr = "12:23:34:12:12:11";
    ifName = "";
    ret = DelayedSingleton<NetConnClient>::GetInstance()->DelStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_ERR_OPERATION_FAILED);
}

HWTEST_F(NetConnClientTest, NetConnClientBranchTest001, TestSize.Level1)
{
    int32_t uid = 0;
    uint8_t allow = 0;
    auto ret = DelayedSingleton<NetConnClient>::GetInstance()->SetInternetPermission(uid, allow);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);

    uint32_t supplierId = 0;
    sptr<NetSupplierInfo> netSupplierInfo = nullptr;
    ret = DelayedSingleton<NetConnClient>::GetInstance()->UpdateNetSupplierInfo(supplierId, netSupplierInfo);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    sptr<NetLinkInfo> netLinkInfo = nullptr;
    ret = DelayedSingleton<NetConnClient>::GetInstance()->UpdateNetLinkInfo(supplierId, netLinkInfo);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetConnClientTest, SetInternetPermissionTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    int32_t uid = 0;
    uint8_t allow = 0;
    NetConnClient::GetInstance().netPermissionMap_.EnsureInsert(0, 0);
    auto ret = NetConnClient::GetInstance().SetInternetPermission(uid, allow);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_EQ(NetConnClient::GetInstance().netPermissionMap_.Size(), 1);

    NetManagerBaseAccessToken access;
    ret = NetConnClient::GetInstance().SetInternetPermission(uid, allow);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_EQ(NetConnClient::GetInstance().netPermissionMap_.Size(), 1);
}

HWTEST_F(NetConnClientTest, RegisterSlotTypeTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    uint32_t supplierId = 100;
    int32_t tech = 2;
    int32_t ret = NetConnClient::GetInstance().RegisterSlotType(supplierId, tech);
    EXPECT_EQ(ret, NETMANAGER_ERR_INVALID_PARAMETER);

    std::string type = "";
    ret = NetConnClient::GetInstance().GetSlotType(type);
    EXPECT_TRUE(ret == 0 || ret == NETMANAGER_ERR_LOCAL_PTR_NULL);
    EXPECT_TRUE(type.empty());
}

HWTEST_F(NetConnClientTest, RegisterSlotTypeTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    NetBearType netBearType = BEARER_CELLULAR;
    std::set<NetCap> netCaps{NET_CAPABILITY_INTERNET};
    std::string ident = "ident";
    uint32_t supplierId = 0;
    auto ret = NetConnClient::GetInstance().RegisterNetSupplier(netBearType, ident, netCaps, supplierId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    int32_t tech = 2;
    ret = NetConnClient::GetInstance().RegisterSlotType(supplierId, tech);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: FactoryResetNetworkTest001
 * @tc.desc: Test NetConnClient::FactoryResetNetwork
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, FactoryResetNetworkTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    int32_t ret = NetConnClient::GetInstance().FactoryResetNetwork();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: RegisterNetFactoryResetCallbackTest001
 * @tc.desc: Test NetConnClient::RegisterNetFactoryResetCallback
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetFactoryResetCallbackTest001, TestSize.Level1)
{
    sptr<INetFactoryResetCallbackTest> callback = new (std::nothrow) INetFactoryResetCallbackTest();
    int32_t ret = NetConnClient::GetInstance().RegisterNetFactoryResetCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

/**
 * @tc.name: RegisterNetFactoryResetCallbackTest002
 * @tc.desc: Test NetConnClient::RegisterNetFactoryResetCallback
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterNetFactoryResetCallbackTest002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;

    sptr<INetFactoryResetCallback> callback = nullptr;
    int32_t ret = NetConnClient::GetInstance().RegisterNetFactoryResetCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);

    callback = new (std::nothrow) INetFactoryResetCallbackTest();
    ASSERT_NE(callback, nullptr);
    ret = NetConnClient::GetInstance().RegisterNetFactoryResetCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

/**
 * @tc.name: RegisterAppHttpProxyCallbackCompatibility
 * @tc.desc: Test empty proxy replay for legacy and proxy change notification callers.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RegisterAppHttpProxyCallbackCompatibility, TestSize.Level1)
{
    NetConnClient client;
    int notifications = 0;
    uint32_t callbackId = 0;
    client.RegisterAppHttpProxyCallback({}, callbackId);
    client.UnregisterAppHttpProxyCallback(callbackId);
    auto callback = [&notifications](const HttpProxy &) { ++notifications; };
    client.RegisterAppHttpProxyCallback(callback, callbackId);
    EXPECT_EQ(notifications, 0);
    client.UnregisterAppHttpProxyCallback(callbackId);
    HttpProxy configured;
    configured.SetHost("proxy.example");
    client.SetAppHttpProxy(configured);
    client.RegisterAppHttpProxyCallback(callback, callbackId);
    EXPECT_EQ(notifications, 1);
    client.UnregisterAppHttpProxyCallback(callbackId);
    client.SetAppHttpProxy(HttpProxy());
    client.RegisterAppHttpProxyCallback(callback, callbackId, true);
    EXPECT_EQ(notifications, NOTIFIED_TWICE);
    client.UnregisterAppHttpProxyCallback(callbackId);
}

/**
 * @tc.name: AppHttpProxyChangeBranches
 * @tc.desc: Test application HTTP proxy replay, deduplication, callback ID collision, and unregistration branches.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, AppHttpProxyChangeBranches, TestSize.Level1)
{
    NetConnClient client;
    HttpProxy empty;
    int first = 0;
    int second = 0;
    uint32_t firstId = 0;
    uint32_t secondId = 0;
    client.RegisterAppHttpProxyCallback([&first](const HttpProxy &) { ++first; }, firstId, true);
    EXPECT_EQ(first, 1); // Empty proxy is replayed.
    client.currentCallbackId_ = firstId; // Exercise callback ID collision handling.
    EXPECT_EQ(client.SetAppHttpProxy(empty), NETMANAGER_SUCCESS);
    EXPECT_EQ(first, 1);
    HttpProxy configured;
    configured.SetHost("proxy.example");
    configured.SetPort(TEST_HTTP_PROXY_PORT);
    EXPECT_EQ(client.SetAppHttpProxy(configured), NETMANAGER_SUCCESS);
    EXPECT_EQ(first, NOTIFIED_TWICE);
    client.RegisterAppHttpProxyCallback([&second](const HttpProxy &) { ++second; }, secondId, true);
    EXPECT_NE(secondId, firstId);
    EXPECT_EQ(second, 1); // Existing native replay is retained.
    configured.SetExclusionList({"example.com"});
    client.SetAppHttpProxy(configured);
    EXPECT_EQ(first, NOTIFIED_THREE_TIMES);
    EXPECT_EQ(second, NOTIFIED_TWICE);
    client.UnregisterAppHttpProxyCallback(firstId);
    client.SetAppHttpProxy(empty);
    EXPECT_EQ(first, NOTIFIED_THREE_TIMES);
    EXPECT_EQ(second, NOTIFIED_THREE_TIMES);
    client.UnregisterAppHttpProxyCallback(secondId);
}

/**
 * @tc.name: AppHttpProxyReentrantChangeOrder
 * @tc.desc: Test application HTTP proxy notification order when a callback changes the proxy again.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, AppHttpProxyReentrantChangeOrder, TestSize.Level1)
{
    NetConnClient client;
    HttpProxy firstProxy;
    firstProxy.SetHost("first.example");
    HttpProxy latestProxy;
    latestProxy.SetHost("latest.example");
    bool changedAgain = false;
    std::vector<std::string> secondCallbackHosts;
    uint32_t firstId = 0;
    uint32_t secondId = 0;
    client.RegisterAppHttpProxyCallback([&](const HttpProxy &proxy) {
        if (!changedAgain && proxy.GetHost() == firstProxy.GetHost()) {
            changedAgain = true;
            client.SetAppHttpProxy(latestProxy);
        }
    }, firstId, true);
    client.RegisterAppHttpProxyCallback([&](const HttpProxy &proxy) {
        secondCallbackHosts.emplace_back(proxy.GetHost());
    }, secondId, true);
    secondCallbackHosts.clear();

    EXPECT_EQ(client.SetAppHttpProxy(firstProxy), NETMANAGER_SUCCESS);
    ASSERT_EQ(secondCallbackHosts.size(), 1);
    EXPECT_EQ(secondCallbackHosts.front(), latestProxy.GetHost());
    client.UnregisterAppHttpProxyCallback(firstId);
    client.UnregisterAppHttpProxyCallback(secondId);
}

/**
 * @tc.name: AppHttpProxyUnregisterDuringNotification
 * @tc.desc: Test that self-unregistration does not suppress the remaining proxy callbacks.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, AppHttpProxyUnregisterDuringNotification, TestSize.Level1)
{
    NetConnClient client;
    uint32_t firstId = 0;
    uint32_t secondId = 0;
    int first = 0;
    int second = 0;
    bool unregisterFirst = false;
    client.RegisterAppHttpProxyCallback([&](const HttpProxy &) {
        ++first;
        if (unregisterFirst) {
            client.UnregisterAppHttpProxyCallback(firstId);
        }
    }, firstId, true);
    client.RegisterAppHttpProxyCallback([&second](const HttpProxy &) { ++second; }, secondId, true);
    unregisterFirst = true;
    HttpProxy proxy;
    proxy.SetHost("proxy.example");
    client.SetAppHttpProxy(proxy);
    EXPECT_EQ(first, NOTIFIED_TWICE);
    EXPECT_EQ(second, NOTIFIED_TWICE);
    client.UnregisterAppHttpProxyCallback(secondId);
}

namespace {
struct DefaultHttpProxyTestContext {
    std::shared_ptr<NetConnClient> client = std::make_shared<NetConnClient>();
    HttpProxy effective;
    uint32_t firstId = 0;
    uint32_t secondId = 0;
    int first = 0;
    int second = 0;
    bool publicDataOnly = false;
};

void PrepareDefaultHttpProxyCallbacks(DefaultHttpProxyTestContext &context,
    const sptr<MockINetConnService> &mockService)
{
    context.client->NetConnService_ = mockService;
    EXPECT_CALL(*mockService, RegisterHttpProxyCallback(_)).Times(1).WillOnce(Return(NETMANAGER_SUCCESS));
    EXPECT_CALL(*mockService, UnregisterHttpProxyCallback(_)).Times(1).WillOnce(Return(NETMANAGER_SUCCESS));
    EXPECT_CALL(*mockService, GetDefaultHttpProxy(_, _)).WillRepeatedly(
        Invoke([&context](int32_t, HttpProxy &out) {
            out = context.effective;
            return NETMANAGER_SUCCESS;
        }));
    auto firstCallback = [&context](const HttpProxy &) { ++context.first; };
    EXPECT_EQ(context.client->RegisterDefaultHttpProxyCallback(firstCallback, context.firstId), NETMANAGER_SUCCESS);
    EXPECT_EQ(context.first, 1); // Empty proxy is replayed.
    context.client->currentDefaultCallbackId_ = context.firstId; // Exercise callback ID collision handling.
    context.effective.SetHost("registration-race.example");
    SecureData credential;
    credential.append(TEST_PROXY_CREDENTIAL, sizeof(TEST_PROXY_CREDENTIAL) - 1);
    context.effective.SetUserName(credential);
    context.effective.SetPassword(credential);
    auto secondCallback = [&context](const HttpProxy &proxy) {
        ++context.second;
        context.publicDataOnly = proxy.GetUsername().empty() && proxy.GetPassword().empty();
    };
    EXPECT_EQ(context.client->RegisterDefaultHttpProxyCallback(secondCallback, context.secondId), NETMANAGER_SUCCESS);
    EXPECT_NE(context.secondId, context.firstId);
    EXPECT_EQ(context.first, NOTIFIED_TWICE); // Deliver a change that raced with the second registration.
    EXPECT_EQ(context.second, 1);
    EXPECT_TRUE(context.publicDataOnly);
    EXPECT_TRUE(context.client->lastDefaultHttpProxy_.GetUsername().empty());
    EXPECT_TRUE(context.client->lastDefaultHttpProxy_.GetPassword().empty());
}

void VerifyDefaultHttpProxyNotifications(DefaultHttpProxyTestContext &context)
{
    context.client->defaultHttpProxyCallbackStub_->OnHttpProxyChange();
    EXPECT_EQ(context.first, NOTIFIED_TWICE); // Unchanged value is suppressed.
    context.effective.SetHost("proxy.example");
    context.effective.SetPort(TEST_HTTP_PROXY_PORT);
    context.client->defaultHttpProxyCallbackStub_->OnHttpProxyChange();
    EXPECT_EQ(context.first, NOTIFIED_THREE_TIMES);
    EXPECT_EQ(context.second, NOTIFIED_TWICE);
    context.client->UnregisterDefaultHttpProxyCallback(context.firstId);
    context.effective.SetExclusionList({"example.com"});
    context.client->defaultHttpProxyCallbackStub_->OnHttpProxyChange();
    EXPECT_EQ(context.first, NOTIFIED_THREE_TIMES);
    EXPECT_EQ(context.second, NOTIFIED_THREE_TIMES);
}

void VerifyAppHttpProxyOverride(DefaultHttpProxyTestContext &context)
{
    HttpProxy appProxy;
    appProxy.SetHost("app.proxy.example");
    appProxy.SetPort(TEST_APP_HTTP_PROXY_PORT);
    context.client->SetAppHttpProxy(appProxy);
    EXPECT_EQ(context.second, NOTIFIED_FOUR_TIMES); // The effective default proxy now comes from the app override.
    context.effective.SetPort(TEST_UPDATED_HTTP_PROXY_PORT);
    context.client->defaultHttpProxyCallbackStub_->OnHttpProxyChange();
    EXPECT_EQ(context.second, NOTIFIED_FOUR_TIMES); // A hidden system proxy change is suppressed.
    context.client->SetAppHttpProxy(HttpProxy());
    EXPECT_EQ(context.second, NOTIFIED_FIVE_TIMES); // Removing the app override exposes the latest system proxy.
}
} // namespace

/**
 * @tc.name: DefaultHttpProxyChangeBranches
 * @tc.desc: Test default HTTP proxy replay, deduplication, public fields, and unregistration branches.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, DefaultHttpProxyChangeBranches, TestSize.Level1)
{
    DefaultHttpProxyTestContext context;
    PrepareDefaultHttpProxyCallbacks(context, mockNetConnService);
    VerifyDefaultHttpProxyNotifications(context);
    VerifyAppHttpProxyOverride(context);
    context.client->UnregisterDefaultHttpProxyCallback(context.secondId);
    EXPECT_EQ(context.client->defaultHttpProxyCallbackStub_, nullptr);
}

/**
 * @tc.name: DefaultHttpProxyReentrantChangeOrder
 * @tc.desc: Test default HTTP proxy notification order when the effective proxy changes during a callback.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, DefaultHttpProxyReentrantChangeOrder, TestSize.Level1)
{
    auto client = std::make_shared<NetConnClient>();
    client->NetConnService_ = mockNetConnService;
    HttpProxy effective;
    effective.SetHost("initial.example");
    EXPECT_CALL(*mockNetConnService, RegisterHttpProxyCallback(_)).WillOnce(Return(NETMANAGER_SUCCESS));
    EXPECT_CALL(*mockNetConnService, UnregisterHttpProxyCallback(_)).WillOnce(Return(NETMANAGER_SUCCESS));
    EXPECT_CALL(*mockNetConnService, GetDefaultHttpProxy(_, _)).WillRepeatedly(
        Invoke([&effective](int32_t, HttpProxy &out) {
            out = effective;
            return NETMANAGER_SUCCESS;
        }));
    HttpProxy latestProxy;
    latestProxy.SetHost("latest.example");
    bool changedAgain = false;
    std::vector<std::string> secondCallbackHosts;
    uint32_t firstId = 0;
    uint32_t secondId = 0;
    EXPECT_EQ(client->RegisterDefaultHttpProxyCallback([&](const HttpProxy &proxy) {
        if (!changedAgain && proxy.GetHost() == "intermediate.example") {
            changedAgain = true;
            client->SetAppHttpProxy(latestProxy);
        }
    }, firstId), NETMANAGER_SUCCESS);
    EXPECT_EQ(client->RegisterDefaultHttpProxyCallback([&](const HttpProxy &proxy) {
        secondCallbackHosts.emplace_back(proxy.GetHost());
    }, secondId), NETMANAGER_SUCCESS);
    secondCallbackHosts.clear();

    effective.SetHost("intermediate.example");
    client->defaultHttpProxyCallbackStub_->OnHttpProxyChange();
    ASSERT_EQ(secondCallbackHosts.size(), 1);
    EXPECT_EQ(secondCallbackHosts.front(), latestProxy.GetHost());
    client->UnregisterDefaultHttpProxyCallback(firstId);
    client->UnregisterDefaultHttpProxyCallback(secondId);
    client->SetAppHttpProxy(HttpProxy());
}

/**
 * @tc.name: DefaultHttpProxyUnregisterDuringNotification
 * @tc.desc: Test that self-unregistration does not suppress the remaining default proxy callbacks.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, DefaultHttpProxyUnregisterDuringNotification, TestSize.Level1)
{
    auto client = std::make_shared<NetConnClient>();
    client->NetConnService_ = mockNetConnService;
    HttpProxy effective;
    EXPECT_CALL(*mockNetConnService, RegisterHttpProxyCallback(_)).WillOnce(Return(NETMANAGER_SUCCESS));
    EXPECT_CALL(*mockNetConnService, UnregisterHttpProxyCallback(_)).WillOnce(Return(NETMANAGER_SUCCESS));
    EXPECT_CALL(*mockNetConnService, GetDefaultHttpProxy(_, _)).WillRepeatedly(
        Invoke([&effective](int32_t, HttpProxy &out) {
            out = effective;
            return NETMANAGER_SUCCESS;
        }));
    uint32_t firstId = 0;
    uint32_t secondId = 0;
    int first = 0;
    int second = 0;
    bool unregisterFirst = false;
    client->RegisterDefaultHttpProxyCallback([&](const HttpProxy &) {
        ++first;
        if (unregisterFirst) {
            client->UnregisterDefaultHttpProxyCallback(firstId);
        }
    }, firstId);
    client->RegisterDefaultHttpProxyCallback([&second](const HttpProxy &) { ++second; }, secondId);
    unregisterFirst = true;
    effective.SetHost("proxy.example");
    client->defaultHttpProxyCallbackStub_->OnHttpProxyChange();
    EXPECT_EQ(first, NOTIFIED_TWICE);
    EXPECT_EQ(second, NOTIFIED_TWICE);
    client->UnregisterDefaultHttpProxyCallback(secondId);
}

/**
 * @tc.name: DefaultHttpProxyRegistrationFailure
 * @tc.desc: Test null callback and remote registration failure branches for default HTTP proxy callbacks.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, DefaultHttpProxyRegistrationFailure, TestSize.Level1)
{
    auto client = std::make_shared<NetConnClient>();
    uint32_t callbackId = 0;
    EXPECT_EQ(client->RegisterDefaultHttpProxyCallback({}, callbackId), NETMANAGER_ERR_LOCAL_PTR_NULL);
    client->NetConnService_ = mockNetConnService;
    EXPECT_CALL(*mockNetConnService, RegisterHttpProxyCallback(_)).WillOnce(Return(NETMANAGER_ERR_INTERNAL));
    EXPECT_EQ(client->RegisterDefaultHttpProxyCallback([](const HttpProxy &) {}, callbackId),
        NETMANAGER_ERR_INTERNAL);
    EXPECT_TRUE(client->defaultHttpProxyCbMap_.empty());
    client->UnregisterDefaultHttpProxyCallback(callbackId);
}

/**
 * @tc.name: DefaultHttpProxyQueryFailure
 * @tc.desc: Test current proxy query failure during default HTTP proxy registration and notification.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, DefaultHttpProxyQueryFailure, TestSize.Level1)
{
    auto client = std::make_shared<NetConnClient>();
    client->NetConnService_ = mockNetConnService;
    EXPECT_CALL(*mockNetConnService, RegisterHttpProxyCallback(_)).WillOnce(Return(NETMANAGER_SUCCESS));
    EXPECT_CALL(*mockNetConnService, GetDefaultHttpProxy(_, _)).WillRepeatedly(Return(NETMANAGER_ERR_INTERNAL));
    EXPECT_CALL(*mockNetConnService, UnregisterHttpProxyCallback(_)).WillOnce(Return(NETMANAGER_SUCCESS));
    uint32_t callbackId = 0;
    int notifications = 0;
    EXPECT_EQ(client->RegisterDefaultHttpProxyCallback(
        [&notifications](const HttpProxy &) { ++notifications; }, callbackId), NETMANAGER_SUCCESS);
    EXPECT_EQ(notifications, 0);
    client->defaultHttpProxyCallbackStub_->OnHttpProxyChange();
    EXPECT_EQ(notifications, 0);
    client->UnregisterDefaultHttpProxyCallback(callbackId);
}

HWTEST_F(NetConnClientTest, SetAppHttpProxy001, TestSize.Level1)
{
    HttpProxy httpProxy;
    auto ret = NetConnClient::GetInstance().SetAppHttpProxy(httpProxy);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, IsPreferCellularUrl, TestSize.Level1)
{
    std::string url = "www.testPreferCellularUrl.com";
    PreferCellularType preferCellular = PreferCellularType::NOT_PREFER;
    NetConnClient::GetInstance().IsPreferCellularUrl(url, preferCellular);
    EXPECT_TRUE(preferCellular == PreferCellularType::NOT_PREFER);
}

HWTEST_F(NetConnClientTest, RegisterPreAirplaneCallback, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    sptr<PreAirplaneCallbackTest> callback = new (std::nothrow) PreAirplaneCallbackTest();
    int32_t ret = NetConnClient::GetInstance().RegisterPreAirplaneCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, RegisterPreAirplaneCallback2, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    sptr<PreAirplaneCallbackTest> callback = nullptr;
    int32_t ret = NetConnClient::GetInstance().RegisterPreAirplaneCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetConnClientTest, UnregisterPreAirplaneCallback, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    sptr<PreAirplaneCallbackTest> callback = new (std::nothrow) PreAirplaneCallbackTest();
    int32_t ret = NetConnClient::GetInstance().UnregisterPreAirplaneCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, UpdateSupplierScore001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    uint32_t supplierId = 100;
    int32_t ret = NetConnClient::GetInstance().UpdateSupplierScore(supplierId,
        QUALITY_POOR_STATE);
    EXPECT_EQ(ret, NETMANAGER_ERR_INVALID_PARAMETER);
}

HWTEST_F(NetConnClientTest, UpdateSupplierScore002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    uint32_t supplierId = 100;
    int32_t ret = NetConnClient::GetInstance().UpdateSupplierScore(supplierId,
        QUALITY_GOOD_STATE);
    EXPECT_EQ(ret, NETMANAGER_ERR_INVALID_PARAMETER);
}

HWTEST_F(NetConnClientTest, GetDefaultSupplierId001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    uint32_t supplierId = 100;
    int32_t ret = NetConnClient::GetInstance().GetDefaultSupplierId(NetBearType::BEARER_WIFI, "test",
        supplierId);
    EXPECT_EQ(ret, NETMANAGER_ERR_INVALID_PARAMETER);
}

HWTEST_F(NetConnClientTest, GetIfaceNameIdentMaps001, TestSize.Level1)
{
    uint32_t invalidValue = INVALID_VALUE;
    NetBearType bearerType = static_cast<NetBearType>(invalidValue);
    SafeMap<std::string, std::string> ifaceNameIdentMaps;
    int32_t ret = NetConnClient::GetInstance().GetIfaceNameIdentMaps(bearerType, ifaceNameIdentMaps);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);

    bearerType = NetBearType::BEARER_BLUETOOTH;
    ret = NetConnClient::GetInstance().GetIfaceNameIdentMaps(bearerType, ifaceNameIdentMaps);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, IsAPIVersionSupported001, TestSize.Level1)
{
    int targetApiVersion = 1;
    EXPECT_TRUE(NetConnClient::IsAPIVersionSupported(targetApiVersion));
}

HWTEST_F(NetConnClientTest, ObtainBundleNameForSelf001, TestSize.Level1)
{
    auto result = NetConnClient::ObtainBundleNameForSelf();
    EXPECT_EQ(result, std::nullopt);
}

HWTEST_F(NetConnClientTest, CloseSocketsUid001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    int32_t netId = 100;
    uint32_t uid = 20020157;
    int32_t ret = NetConnClient::GetInstance().CloseSocketsUid(netId, uid);
    EXPECT_GE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, CloseSocketsUid002, TestSize.Level1)
{
    int32_t netId = 100;
    uint32_t uid = 20020157;
    int32_t ret = NetConnClient::GetInstance().CloseSocketsUid(netId, uid);
    NetConnClient::GetInstance().DlCloseRemoveDeathRecipient();
    EXPECT_NE(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, SetInterfaceTest001, TestSize.Level1)
{
    NetManagerBaseAccessToken token;

    std::string ifName = "wlan0";
    auto ret = DelayedSingleton<NetConnClient>::GetInstance()->SetInterfaceDown(ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = DelayedSingleton<NetConnClient>::GetInstance()->SetInterfaceUp(ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, GetAllInterfaceStatusTest001, TestSize.Level1)
{
    auto client = std::make_shared<NetConnClient>();
    client->NetConnService_ = mockNetConnService;

    std::vector<InterfaceAdminStatus> statusList;
    EXPECT_CALL(*mockNetConnService, GetAllInterfaceStatus(_))
        .WillOnce(Invoke([](std::vector<InterfaceAdminStatus> &list) {
            InterfaceAdminStatus status;
            status.ifName = TEST_IFACE;
            status.linkUp = false;
            status.adminDown = true;
            list.emplace_back(status);
            return NETMANAGER_SUCCESS;
        }));
    EXPECT_EQ(client->GetAllInterfaceStatus(statusList), NETMANAGER_SUCCESS);
    ASSERT_EQ(statusList.size(), TEST_STATUS_LIST_SIZE);
    EXPECT_EQ(statusList[0].ifName, TEST_IFACE);
    EXPECT_FALSE(statusList[0].linkUp);
    EXPECT_TRUE(statusList[0].adminDown);
}

HWTEST_F(NetConnClientTest, UpdateNetCaps001, TestSize.Level1)
{
    std::set<NetCap> netCaps = {NET_CAPABILITY_INTERNET};
    uint32_t supplierId = 0;
    int32_t ret = NetConnClient::GetInstance().UpdateNetCaps(netCaps, supplierId);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, UpdateNetCaps002, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    std::set<NetCap> netCaps = {NET_CAPABILITY_INTERNET};
    uint32_t supplierId = 0;
    int32_t ret = NetConnClient::GetInstance().UpdateNetCaps(netCaps, supplierId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, SetPacUrl001, TestSize.Level1)
{
    // NetManagerBaseAccessToken token;
    std::string pacUrl = "";
    auto ret = NetConnClient::GetInstance().SetPacUrl(pacUrl);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, SetPacUrl002, TestSize.Level1)
{
    // NetManagerBaseAccessToken token;
    std::string pacUrl = TEST_DOMAIN1;
    auto ret = NetConnClient::GetInstance().SetPacUrl(pacUrl);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, SetPacUrl003, TestSize.Level1)
{
    // NetManagerBaseAccessToken token;
    std::string pacUrl = TEST_DOMAIN6;
    auto ret = NetConnClient::GetInstance().SetPacUrl(pacUrl);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, SetPacUrl004, TestSize.Level1)
{
    // NetManagerBaseAccessToken token;
    std::string pacUrl = TEST_DOMAIN10;
    auto ret = NetConnClient::GetInstance().SetPacUrl(pacUrl);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, SetPacUrl005, TestSize.Level1)
{
    // NetManagerBaseAccessToken token;
    std::string pacUrl = TEST_LONG_HOST;
    auto ret = NetConnClient::GetInstance().SetPacUrl(pacUrl);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, SetPacUrl006, TestSize.Level1)
{
    // NetManagerBaseAccessToken token;
    std::string pacUrl;
    auto ret = NetConnClient::GetInstance().SetPacUrl(pacUrl);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, SetPacUrl007, TestSize.Level1)
{
    std::string pacUrl;
    auto ret = NetConnClient::GetInstance().SetPacUrl(pacUrl);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, GetPacUrl001, TestSize.Level1)
{
    // NetManagerBaseAccessToken token;
    auto ret0 = NetConnClient::GetInstance().SetPacUrl(TEST_DOMAIN6);
    EXPECT_EQ(ret0, NETMANAGER_ERR_PERMISSION_DENIED);
    std::string pacUrl;
    auto ret1 = NetConnClient::GetInstance().GetPacUrl(pacUrl);
    EXPECT_EQ(ret1, NETMANAGER_ERR_INTERNAL);
    EXPECT_EQ(pacUrl, "");
}

HWTEST_F(NetConnClientTest, GetPacUrl002, TestSize.Level1)
{
    // NetManagerBaseAccessToken token;
    auto ret0 = NetConnClient::GetInstance().SetPacUrl(TEST_DOMAIN10);
    EXPECT_EQ(ret0, NETMANAGER_ERR_PERMISSION_DENIED);
    std::string pacUrl;
    auto ret1 = NetConnClient::GetInstance().GetPacUrl(pacUrl);
    EXPECT_EQ(ret1, NETMANAGER_ERR_INTERNAL);
    EXPECT_EQ(pacUrl, "");
}

HWTEST_F(NetConnClientTest, GetPacUrl003, TestSize.Level1)
{
    auto ret0 = NetConnClient::GetInstance().SetPacUrl(TEST_DOMAIN1);
    EXPECT_NE(ret0, NETMANAGER_SUCCESS);
    std::string pacUrl;
    auto ret1 = NetConnClient::GetInstance().GetPacUrl(pacUrl);
    EXPECT_EQ(ret1, NETMANAGER_ERR_INTERNAL);
    EXPECT_NE(pacUrl, TEST_DOMAIN10);
}

HWTEST_F(NetConnClientTest, QueryTraceRoute001, TestSize.Level1)
{
    std::string url = "";
    int32_t maxJumpNumber = 1;
    int32_t packetsType = 1;
    std::string traceRouteInfo;
    auto ret0 = NetConnClient::GetInstance().QueryTraceRoute(url, maxJumpNumber, packetsType, traceRouteInfo);
    EXPECT_NE(ret0, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, QueryTraceRoute002, TestSize.Level1)
{
    std::string url = "";
    int32_t maxJumpNumber = 1;
    int32_t packetsType = 1;
    std::string traceRouteInfo;
    auto ret0 = NetConnClient::GetInstance().QueryTraceRoute(url, maxJumpNumber, packetsType, traceRouteInfo, false);
    EXPECT_EQ(ret0, NETMANAGER_ERR_INVALID_PARAMETER);
}

HWTEST_F(NetConnClientTest, QueryTraceRoute003, TestSize.Level1)
{
    std::string url = "www.baidu.com";
    int32_t maxJumpNumber = 31;
    int32_t packetsType = 1;
    std::string traceRouteInfo;
    auto ret0 = NetConnClient::GetInstance().QueryTraceRoute(url, maxJumpNumber, packetsType, traceRouteInfo, false);
    EXPECT_EQ(ret0, NETMANAGER_ERR_INVALID_PARAMETER);

    maxJumpNumber = -1;
    auto ret1 = NetConnClient::GetInstance().QueryTraceRoute(url, maxJumpNumber, packetsType, traceRouteInfo, false);
    EXPECT_EQ(ret1, NETMANAGER_ERR_INVALID_PARAMETER);
}

HWTEST_F(NetConnClientTest, QueryTraceRoute004, TestSize.Level1)
{
    std::string url = "www.baidu.com";
    int32_t maxJumpNumber = 10;
    int32_t packetsType = 3;
    std::string traceRouteInfo;
    auto ret0 = NetConnClient::GetInstance().QueryTraceRoute(url, maxJumpNumber, packetsType, traceRouteInfo, false);
    EXPECT_EQ(ret0, NETMANAGER_ERR_INVALID_PARAMETER);

    packetsType = 0;
    auto ret1 = NetConnClient::GetInstance().QueryTraceRoute(url, maxJumpNumber, packetsType, traceRouteInfo, false);
    EXPECT_NE(ret1, NETMANAGER_ERR_INVALID_PARAMETER);

    packetsType = 1;
    auto ret2 = NetConnClient::GetInstance().QueryTraceRoute(url, maxJumpNumber, packetsType, traceRouteInfo, false);
    EXPECT_NE(ret2, NETMANAGER_ERR_INVALID_PARAMETER);
}

HWTEST_F(NetConnClientTest, SetAppIsFrozenedTest001, TestSize.Level1)
{
    auto ret = NetConnClient::GetInstance().SetAppIsFrozened(20020177, true);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS || ret == NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, SetAppIsFrozenedTest002, TestSize.Level1)
{
    auto ret = NetConnClient::GetInstance().SetAppIsFrozened(20020177, false);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS || ret == NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, EnableAppFrozenedCallbackLimitationTest001, TestSize.Level1)
{
    auto ret = NetConnClient::GetInstance().EnableAppFrozenedCallbackLimitation(false);
    ASSERT_TRUE(ret == NETMANAGER_SUCCESS || ret == NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, IsDeadFlowResetTargetBundleTest001, TestSize.Level1)
{
    const std::string bundleName = "com.test.bundle";
    EXPECT_CALL(*mockNetConnService, IsDeadFlowResetTargetBundle(_, _))
        .WillOnce(DoAll(SetArgReferee<1>(true), Return(NETMANAGER_SUCCESS)));

    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    bool flag = false;
    int32_t ret = netConnClient->IsDeadFlowResetTargetBundle(bundleName, flag);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(flag);
}

HWTEST_F(NetConnClientTest, SetReuseSupplierId001, TestSize.Level1)
{
    uint32_t supplierId = 1004;
    uint32_t reuseSupplierId = 1008;
    bool add = false;
    int32_t ret = NetConnClient::GetInstance().SetReuseSupplierId(supplierId, reuseSupplierId, add);
    EXPECT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, GetSpecificNetTest001, TestSize.Level1)
{
    NetBearType bearerType = BEARER_CELLULAR;
    std::list<int32_t> netIdList;
    auto ret = NetConnClient::GetInstance().GetSpecificNet(bearerType, netIdList);
    EXPECT_GE(ret, 0);
}

HWTEST_F(NetConnClientTest, NetExtAttributeTest001, TestSize.Level1)
{
    std::cout << "SetNetExtAttributeTest001 In" << std::endl;
    NetHandle handle;
    auto ret = NetConnClient::GetInstance().SetNetExtAttribute(handle, "test");
    ASSERT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
    std::string str;
    ret = NetConnClient::GetInstance().GetNetExtAttribute(handle, str);
    ASSERT_EQ(ret, NETMANAGER_ERR_PERMISSION_DENIED);
}

HWTEST_F(NetConnClientTest, RecoverCallbackAndGlobalProxy002, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->RecoverCallbackAndGlobalProxy();
    EXPECT_TRUE(netConnClient->globalHttpProxy_.GetHost().empty());
    EXPECT_EQ(netConnClient->preAirplaneCallback_, nullptr);
}
 
HWTEST_F(NetConnClientTest, RecoverCallbackAndGlobalProxy003, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    HttpProxy httpProxy;
    httpProxy.host_ = "127.0.0.1";
    netConnClient->SetGlobalHttpProxy(httpProxy);
    netConnClient->RecoverCallbackAndGlobalProxy();
    EXPECT_FALSE(netConnClient->globalHttpProxy_.GetHost().empty());
    EXPECT_EQ(netConnClient->preAirplaneCallback_, nullptr);
}
 
HWTEST_F(NetConnClientTest, RecoverCallbackAndGlobalProxy004, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    HttpProxy httpProxy;
    httpProxy.host_ = "127.0.0.1";
    netConnClient->SetGlobalHttpProxy(httpProxy);
    netConnClient->preAirplaneCallback_ = sptr<PreAirplaneCallbackTest>::MakeSptr();
    netConnClient->RecoverCallbackAndGlobalProxy();
    EXPECT_FALSE(netConnClient->globalHttpProxy_.GetHost().empty());
}
 
HWTEST_F(NetConnClientTest, RecoverCallbackAndGlobalProxy005, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->preAirplaneCallback_ = sptr<PreAirplaneCallbackTest>::MakeSptr();
    netConnClient->RecoverCallbackAndGlobalProxy();
    EXPECT_TRUE(netConnClient->globalHttpProxy_.GetHost().empty());
}
 
HWTEST_F(NetConnClientTest, RecoverCallbackAndGlobalProxy006, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    NetConnClient::NetConnCallbackManagerMap netConnCallbackManagerMap;
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto cb = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto specifier1 = sptr<NetSpecifier>::MakeSptr();
    specifier1->SetCapabilities({NET_CAPABILITY_INTERNET, NET_CAPABILITY_NOT_VPN});
    EXPECT_FALSE(specifier1->netCapabilities_.netCaps_.count(NetManagerStandard::NET_CAPABILITY_INTERNAL_DEFAULT) > 0);
    netConnCallbackManagerMap.emplace(specifier1, cb);
    auto specifier2 = sptr<NetSpecifier>::MakeSptr();
    specifier2->SetCapabilities({NET_CAPABILITY_INTERNAL_DEFAULT, NET_CAPABILITY_NOT_VPN});
    EXPECT_TRUE(specifier2->netCapabilities_.netCaps_.count(NetManagerStandard::NET_CAPABILITY_INTERNAL_DEFAULT) > 0);
    netConnCallbackManagerMap.emplace(specifier2, cb);
    netConnClient->RecoverCallbackAndGlobalProxy(netConnCallbackManagerMap);
    EXPECT_FALSE(netConnCallbackManagerMap.empty());
}
 
HWTEST_F(NetConnClientTest, NetAvailable001, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    netConnCallbackManager->NetAvailable(netHandle);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetAvailable002, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->AddNetConnCallback(callback);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    netConnCallbackManager->NetAvailable(netHandle);
    EXPECT_NE(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetCapabilitiesChange001, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    auto netAllCap = sptr<NetAllCapabilities>::MakeSptr();
    netConnCallbackManager->NetCapabilitiesChange(netHandle, netAllCap);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetCapabilitiesChange002, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    netConnCallbackManager->NetAvailable(netHandle);
    auto netAllCap = sptr<NetAllCapabilities>::MakeSptr();
    netConnCallbackManager->NetCapabilitiesChange(netHandle, netAllCap);
    EXPECT_EQ(netHandle->GetNetId(), netConnCallbackManager->netHandle_->GetNetId());
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetCapabilitiesChange003, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->AddNetConnCallback(callback);
    netConnCallbackManager->netHandle_ = sptr<NetHandle>::MakeSptr();
    netConnCallbackManager->netHandle_->SetNetId(101);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    auto netAllCap = sptr<NetAllCapabilities>::MakeSptr();
    netConnCallbackManager->NetCapabilitiesChange(netHandle, netAllCap);
    EXPECT_NE(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetConnectionPropertiesChange001, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    auto info = sptr<NetLinkInfo>::MakeSptr();
    netConnCallbackManager->NetConnectionPropertiesChange(netHandle, info);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetConnectionPropertiesChange002, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    netConnCallbackManager->NetAvailable(netHandle);
    auto info = sptr<NetLinkInfo>::MakeSptr();
    netConnCallbackManager->NetConnectionPropertiesChange(netHandle, info);
    EXPECT_EQ(netHandle->GetNetId(), netConnCallbackManager->netHandle_->GetNetId());
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetConnectionPropertiesChange003, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->netHandle_ = sptr<NetHandle>::MakeSptr();
    netConnCallbackManager->netHandle_->SetNetId(101);
    netConnCallbackManager->AddNetConnCallback(callback);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    auto info = sptr<NetLinkInfo>::MakeSptr();
    netConnCallbackManager->NetConnectionPropertiesChange(netHandle, info);
    EXPECT_NE(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetLost001, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    EXPECT_EQ(netConnCallbackManager->netHandle_, nullptr);
    netConnCallbackManager->NetLost(netHandle);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetLost002, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    netConnCallbackManager->NetAvailable(netHandle);
    EXPECT_NE(netConnCallbackManager->netHandle_, nullptr);
    netConnCallbackManager->NetLost(netHandle);
    EXPECT_EQ(netConnCallbackManager->netHandle_, nullptr);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetLost003, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->netHandle_ = sptr<NetHandle>::MakeSptr();
    netConnCallbackManager->netHandle_->SetNetId(101);
    netConnCallbackManager->AddNetConnCallback(callback);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    EXPECT_NE(netConnCallbackManager->netHandle_, nullptr);
    netConnCallbackManager->NetLost(netHandle);
    EXPECT_NE(netConnCallbackManager->netHandle_, nullptr);
    EXPECT_NE(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetUnavailable001, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    netConnCallbackManager->NetUnavailable();
    EXPECT_EQ(netConnCallbackManager->netHandle_, nullptr);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetUnavailable002, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->AddNetConnCallback(callback);
    netConnCallbackManager->NetUnavailable();
    EXPECT_EQ(netConnCallbackManager->netHandle_, nullptr);
    EXPECT_NE(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetBlockStatusChange001, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    netConnCallbackManager->NetBlockStatusChange(netHandle, true);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, NetBlockStatusChange002, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->AddNetConnCallback(callback);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    netConnCallbackManager->NetBlockStatusChange(netHandle, true);
    EXPECT_NE(netConnCallbackManager->netConnCallbackList_.size(), 0);
}
 
HWTEST_F(NetConnClientTest, AddNetConnCallback001, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->AddNetConnCallback(callback);
    netConnCallbackManager->AddNetConnCallback(callback);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 1);
    EXPECT_EQ(netConnCallbackManager->netHandle_, nullptr);
}
 
HWTEST_F(NetConnClientTest, AddNetConnCallback002, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->AddNetConnCallback(callback);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 1);
    EXPECT_EQ(netConnCallbackManager->netHandle_, nullptr);
}
 
HWTEST_F(NetConnClientTest, AddNetConnCallback003, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    netConnCallbackManager->NetAvailable(netHandle);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->AddNetConnCallback(callback);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 1);
    EXPECT_NE(netConnCallbackManager->netHandle_, nullptr);
    EXPECT_EQ(netConnCallbackManager->netAllCap_, nullptr);
    EXPECT_EQ(netConnCallbackManager->netLinkInfo_, nullptr);
}
 
HWTEST_F(NetConnClientTest, AddNetConnCallback004, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    netConnCallbackManager->NetAvailable(netHandle);
    auto netAllCap = sptr<NetAllCapabilities>::MakeSptr();
    netConnCallbackManager->NetCapabilitiesChange(netHandle, netAllCap);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->AddNetConnCallback(callback);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 1);
    EXPECT_NE(netConnCallbackManager->netHandle_, nullptr);
    EXPECT_NE(netConnCallbackManager->netAllCap_, nullptr);
    EXPECT_EQ(netConnCallbackManager->netLinkInfo_, nullptr);
}
 
HWTEST_F(NetConnClientTest, AddNetConnCallback005, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto netHandle = sptr<NetHandle>::MakeSptr();
    netHandle->SetNetId(100);
    netConnCallbackManager->NetAvailable(netHandle);
    auto netAllCap = sptr<NetAllCapabilities>::MakeSptr();
    netConnCallbackManager->NetCapabilitiesChange(netHandle, netAllCap);
    auto info = sptr<NetLinkInfo>::MakeSptr();
    netConnCallbackManager->NetConnectionPropertiesChange(netHandle, info);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->AddNetConnCallback(callback);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 1);
    EXPECT_NE(netConnCallbackManager->netHandle_, nullptr);
    EXPECT_NE(netConnCallbackManager->netAllCap_, nullptr);
    EXPECT_NE(netConnCallbackManager->netLinkInfo_, nullptr);
}

HWTEST_F(NetConnClientTest, AddNetConnCallback006, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = nullptr;
    EXPECT_EQ(netConnCallbackManager->AddNetConnCallback(callback), 2100105);
}

HWTEST_F(NetConnClientTest, AddNetConnCallback007, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback1 = sptr<INetConnCallbackTest>::MakeSptr();
    sptr<INetConnCallbackTest> callback2 = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->isNetStateUpdated_ = false;
    netConnCallbackManager->AddNetConnCallback(callback1);
    netConnCallbackManager->isNetStateUpdated_ = true;
    netConnCallbackManager->AddNetConnCallback(callback2);
    EXPECT_TRUE(netConnCallbackManager->isNetStateUpdated_);
}
 
HWTEST_F(NetConnClientTest, RemoveNetConnCallback001, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    netConnCallbackManager->AddNetConnCallback(callback);
    EXPECT_NE(netConnCallbackManager->netConnCallbackList_.size(), 0);
    netConnCallbackManager->RemoveNetConnCallback(callback);
    EXPECT_EQ(netConnCallbackManager->netConnCallbackList_.size(), 0);
}

HWTEST_F(NetConnClientTest, GetIpNeighTable001, TestSize.Level1)
{
    std::vector<NetIpMacInfo> ipMacInfo;
    auto ret = NetConnClient::GetInstance().GetIpNeighTable(ipMacInfo);
    EXPECT_NE(ret, 0);
}

HWTEST_F(NetConnClientTest, CreateVlanTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    auto ret = NetConnClient::GetInstance().CreateVlan(ifName, vlanId);
    EXPECT_NE(ret, 0);
}

HWTEST_F(NetConnClientTest, DestroyVlanTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    auto ret = NetConnClient::GetInstance().DestroyVlan(ifName, vlanId);
    EXPECT_NE(ret, 0);
}

HWTEST_F(NetConnClientTest, AddVlanIpTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    std::string ip = "192.148.1.1";
    uint32_t mask = 24;
    auto ret = NetConnClient::GetInstance().AddVlanIp(ifName, vlanId, ip, mask);
    EXPECT_NE(ret, 0);
}

HWTEST_F(NetConnClientTest, DeleteVlanIpTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    std::string ip = "192.148.1.1";
    uint32_t mask = 24;
    auto ret = NetConnClient::GetInstance().DeleteVlanIp(ifName, vlanId, ip, mask);
    EXPECT_NE(ret, 0);
}

/**
 * @tc.name: RemoveNetConnCallbackConcurrent001
 * @tc.desc: Unregister a callback while its dispatch is in flight. RemoveNetConnCallback must block
 *           until the in-flight dispatch finishes and return success within the quiesce timeout.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RemoveNetConnCallbackConcurrent001, TestSize.Level2)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto dispatchStarted = std::make_shared<std::atomic<bool>>(false);
    sptr<ProgrammableNetConnCallbackTest> callback = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    callback->hook_ = [dispatchStarted]() {
        dispatchStarted->store(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(TEST_QUIESCE_BLOCK_MS));
    };
    netConnCallbackManager->AddNetConnCallback(callback);
    sptr<NetHandle> netHandle = sptr<NetHandle>::MakeSptr(101);
    netConnCallbackManager->NetAvailable(netHandle);
    int32_t spinRound = 0;
    while (!dispatchStarted->load() && spinRound < TEST_QUIESCE_SPIN_ROUND) {
        ++spinRound;
        std::this_thread::sleep_for(std::chrono::milliseconds(TEST_QUIESCE_SPIN_INTERVAL_MS));
    }
    ASSERT_TRUE(dispatchStarted->load());
    auto startTime = std::chrono::steady_clock::now();
    int32_t ret = netConnCallbackManager->RemoveNetConnCallback(callback);
    auto endTime = std::chrono::steady_clock::now();
    int64_t elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_GE(elapsedMs, TEST_QUIESCE_LEAST_MS);
    EXPECT_LT(elapsedMs, TEST_QUIESCE_TIMEOUT_MS);
}

/**
 * @tc.name: RemoveNetConnCallbackConcurrent002
 * @tc.desc: A callback unregistering itself inside its own dispatch must return success immediately
 *           through the dispatch identity fast path instead of waiting for the quiesce timeout.
 *           The follow-up registration is issued only after the first dispatch has started, so the
 *           assertions do not depend on submit-to-worker timing.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RemoveNetConnCallbackConcurrent002, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto selfRemoveRet = std::make_shared<std::atomic<int32_t>>(-1);
    auto dispatchStarted = std::make_shared<std::atomic<bool>>(false);
    sptr<ProgrammableNetConnCallbackTest> callback = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    sptr<ProgrammableNetConnCallbackTest> probe = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    wptr<ProgrammableNetConnCallbackTest> weakCallback = callback;
    callback->hook_ = [netConnCallbackManager, weakCallback, selfRemoveRet, dispatchStarted]() {
        dispatchStarted->store(true);
        sptr<ProgrammableNetConnCallbackTest> self = weakCallback.promote();
        if (self == nullptr) {
            return;
        }
        selfRemoveRet->store(netConnCallbackManager->RemoveNetConnCallback(self));
    };
    netConnCallbackManager->AddNetConnCallback(callback);
    sptr<NetHandle> netHandle = sptr<NetHandle>::MakeSptr(102);
    netConnCallbackManager->NetAvailable(netHandle);
    int32_t spinRound = 0;
    while (!dispatchStarted->load() && spinRound < TEST_QUIESCE_SPIN_ROUND) {
        ++spinRound;
        std::this_thread::sleep_for(std::chrono::milliseconds(TEST_QUIESCE_SPIN_INTERVAL_MS));
    }
    ASSERT_TRUE(dispatchStarted->load());
    netConnCallbackManager->AddNetConnCallback(probe);
    netConnCallbackManager->NetAvailable(netHandle);
    int32_t removeAgainRet = netConnCallbackManager->RemoveNetConnCallback(callback);
    EXPECT_EQ(removeAgainRet, NETMANAGER_SUCCESS);
    int32_t ret = netConnCallbackManager->RemoveNetConnCallback(probe);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_EQ(selfRemoveRet->load(), NETMANAGER_SUCCESS);
    EXPECT_EQ(callback->netAvailableCount_.load(), 1);
}

/**
 * @tc.name: RemoveNetConnCallbackConcurrent003
 * @tc.desc: A callback unregistering a not-yet-executed peer of the same dispatch batch must
 *           return success immediately: the in-flight count covers only callbacks whose execution
 *           has actually started, so the removal never blocks the serial dispatch queue waiting
 *           for a peer that will in fact never run, and the unregistered peer must never be
 *           invoked afterwards.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RemoveNetConnCallbackConcurrent003, TestSize.Level2)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto peerRemoveRet = std::make_shared<std::atomic<int32_t>>(0);
    auto peerRemoveDone = std::make_shared<std::atomic<bool>>(false);
    auto hookFinished = std::make_shared<std::atomic<bool>>(false);
    sptr<ProgrammableNetConnCallbackTest> callbackA = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    sptr<ProgrammableNetConnCallbackTest> callbackB = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    sptr<ProgrammableNetConnCallbackTest> probe = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    callbackA->hook_ = [netConnCallbackManager, callbackB, peerRemoveRet, peerRemoveDone, hookFinished]() {
        if (peerRemoveDone->exchange(true)) {
            return;
        }
        peerRemoveRet->store(netConnCallbackManager->RemoveNetConnCallback(callbackB));
        hookFinished->store(true);
    };
    netConnCallbackManager->AddNetConnCallback(callbackA);
    netConnCallbackManager->AddNetConnCallback(callbackB);
    sptr<NetHandle> netHandle = sptr<NetHandle>::MakeSptr(103);
    netConnCallbackManager->NetAvailable(netHandle);
    auto startTime = std::chrono::steady_clock::now();
    netConnCallbackManager->AddNetConnCallback(probe);
    netConnCallbackManager->NetAvailable(netHandle);
    int32_t ret = netConnCallbackManager->RemoveNetConnCallback(probe);
    auto endTime = std::chrono::steady_clock::now();
    int64_t elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
    int32_t spinRound = 0;
    while (!hookFinished->load() && spinRound < TEST_PEER_REMOVE_WAIT_ROUND) {
        ++spinRound;
        std::this_thread::sleep_for(std::chrono::milliseconds(TEST_QUIESCE_SPIN_INTERVAL_MS));
    }
    EXPECT_TRUE(hookFinished->load());
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_EQ(peerRemoveRet->load(), NETMANAGER_SUCCESS);
    EXPECT_EQ(callbackB->netAvailableCount_.load(), 0);
    EXPECT_LT(elapsedMs, TEST_RACE_TIME_LIMIT_MS);
}

/**
 * @tc.name: RemoveNetConnCallbackConcurrent004
 * @tc.desc: Race registration, event dispatch and unregistration in a loop. Once RemoveNetConnCallback
 *           returns success the callback must never be invoked again, and no quiesce wait may leak.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RemoveNetConnCallbackConcurrent004, TestSize.Level1)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<ProgrammableNetConnCallbackTest> callback = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    sptr<ProgrammableNetConnCallbackTest> probe = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    sptr<NetHandle> netHandle = sptr<NetHandle>::MakeSptr(104);
    auto startTime = std::chrono::steady_clock::now();
    for (int32_t round = 0; round < TEST_RACE_ROUNDS; ++round) {
        ASSERT_EQ(netConnCallbackManager->AddNetConnCallback(callback), NETMANAGER_SUCCESS);
        ASSERT_EQ(netConnCallbackManager->NetAvailable(netHandle), NETMANAGER_SUCCESS);
        ASSERT_EQ(netConnCallbackManager->RemoveNetConnCallback(callback), NETMANAGER_SUCCESS);
        int32_t stableCount = callback->netAvailableCount_.load();
        ASSERT_EQ(netConnCallbackManager->AddNetConnCallback(probe), NETMANAGER_SUCCESS);
        ASSERT_EQ(netConnCallbackManager->NetAvailable(netHandle), NETMANAGER_SUCCESS);
        ASSERT_EQ(netConnCallbackManager->RemoveNetConnCallback(probe), NETMANAGER_SUCCESS);
        EXPECT_EQ(callback->netAvailableCount_.load(), stableCount);
    }
    auto endTime = std::chrono::steady_clock::now();
    int64_t elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
    EXPECT_LT(elapsedMs, TEST_RACE_TIME_LIMIT_MS);
}

/**
 * @tc.name: UnregisterNetConnCallbackRetryCleanup001
 * @tc.desc: After a successful unregister sweeps the empty manager (exactly one service
 *           unregister call), a retry walks the NOT_FOUND path, runs the empty-manager
 *           sweep again and must neither leak a stale manager nor issue extra calls.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, UnregisterNetConnCallbackRetryCleanup001, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, RegisterNetConnCallback(_, _, _)).WillRepeatedly(Return(0));
    EXPECT_CALL(*mockNetConnService, UnregisterNetConnCallback(_)).Times(1).WillOnce(Return(0));
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    int32_t ret = netConnClient->RegisterNetConnCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = netConnClient->UnregisterNetConnCallback(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    ret = netConnClient->UnregisterNetConnCallback(callback);
    EXPECT_EQ(ret, NET_CONN_ERR_CALLBACK_NOT_FOUND);
}

/**
 * @tc.name: CleanupEmptyManagersProxyFail001
 * @tc.desc: When the service proxy is unavailable, CleanupEmptyManagers must fail fast with
 *           NETMANAGER_ERR_GET_PROXY_FAIL and must not drop the stale empty manager entry.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, CleanupEmptyManagersProxyFail001, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto manager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    ASSERT_EQ(manager->AddNetConnCallback(callback), NETMANAGER_SUCCESS);
    ASSERT_EQ(manager->RemoveNetConnCallback(callback), NETMANAGER_SUCCESS);
    netConnClient->netConnCallbackManagerMap_[netConnClient->defaultNetSpecifier_] = manager;
    int32_t ret = netConnClient->CleanupEmptyManagers(netConnClient->netConnCallbackManagerMap_);
    EXPECT_EQ(ret, NETMANAGER_ERR_GET_PROXY_FAIL);
    EXPECT_EQ(netConnClient->netConnCallbackManagerMap_.size(), 1);
}

/**
 * @tc.name: CleanupEmptyManagersUnregFail001
 * @tc.desc: When the service-side unregister of an empty manager fails, CleanupEmptyManagers must
 *           propagate the failure and keep the manager entry in the map for the next retry.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, CleanupEmptyManagersUnregFail001, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, UnregisterNetConnCallback(_))
        .Times(1)
        .WillOnce(Return(NET_CONN_ERR_CALLBACK_NOT_FOUND));
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto manager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<INetConnCallbackTest> callback = sptr<INetConnCallbackTest>::MakeSptr();
    ASSERT_EQ(manager->AddNetConnCallback(callback), NETMANAGER_SUCCESS);
    ASSERT_EQ(manager->RemoveNetConnCallback(callback), NETMANAGER_SUCCESS);
    netConnClient->netConnCallbackManagerMap_[netConnClient->defaultNetSpecifier_] = manager;
    int32_t ret = netConnClient->CleanupEmptyManagers(netConnClient->netConnCallbackManagerMap_);
    EXPECT_EQ(ret, NET_CONN_ERR_CALLBACK_NOT_FOUND);
    EXPECT_EQ(netConnClient->netConnCallbackManagerMap_.size(), 1);
}

/**
 * @tc.name: QuiesceTimeoutKeepManager001
 * @tc.desc: When the quiesce wait of an unregister times out, the manager must stay registered in
 *           the map and no service unregister may be issued: the retry path (NOT_FOUND) can only
 *           reach managers still present in the map, so sweeping the entry would close the only
 *           path able to wait for quiescence while dispatches are still running. The caller gets
 *           NET_CONN_ERR_CALLBACK_QUIESCE_TIMEOUT and the in-flight dispatch keeps running.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, QuiesceTimeoutKeepManager001, TestSize.Level2)
{
    EXPECT_CALL(*mockNetConnService, RegisterNetConnCallback(_, _, _)).WillRepeatedly(Return(0));
    EXPECT_CALL(*mockNetConnService, UnregisterNetConnCallback(_)).Times(0);
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto manager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    sptr<ProgrammableNetConnCallbackTest> victim = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    auto dispatchStarted = std::make_shared<std::atomic<bool>>(false);
    victim->hook_ = [dispatchStarted]() {
        dispatchStarted->store(true);
        std::this_thread::sleep_for(std::chrono::milliseconds(TEST_QUIESCE_TIMEOUT_MS + 500));
    };
    ASSERT_EQ(manager->AddNetConnCallback(victim), NETMANAGER_SUCCESS);
    netConnClient->netConnCallbackManagerMap_[netConnClient->defaultNetSpecifier_] = manager;
    sptr<NetHandle> netHandle = sptr<NetHandle>::MakeSptr(105);
    ASSERT_EQ(manager->NetAvailable(netHandle), NETMANAGER_SUCCESS);
    int32_t spinRound = 0;
    while (!dispatchStarted->load() && spinRound < TEST_QUIESCE_SPIN_ROUND) {
        ++spinRound;
        std::this_thread::sleep_for(std::chrono::milliseconds(TEST_QUIESCE_SPIN_INTERVAL_MS));
    }
    ASSERT_TRUE(dispatchStarted->load());
    int32_t ret = netConnClient->UnregisterNetConnCallback(victim);
    EXPECT_EQ(ret, NET_CONN_ERR_CALLBACK_QUIESCE_TIMEOUT);
    EXPECT_EQ(netConnClient->netConnCallbackManagerMap_.size(), 1);
}

/**
 * @tc.name: RemoveNetConnCallbackDtorReentry001
 * @tc.desc: When the task-side guard releases the last strong reference, the user callback
 *           destructor runs on the shared serial queue worker. The re-entry contract requires the
 *           thread-local dispatch context to still point at this manager/callback pair inside the
 *           destructor, so an UnregisterNetConnCallback(this) re-entry from user teardown code
 *           hits the fast path and returns immediately instead of waiting for the quiesce timeout
 *           while the in-flight count is held by this very thread. Clearing the context before
 *           releasing the callback would break the destructor chain with a 3s block per manager.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, RemoveNetConnCallbackDtorReentry001, TestSize.Level2)
{
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto netConnCallbackManager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto selfRemoveRet = std::make_shared<std::atomic<int32_t>>(-1);
    auto ctxAlive = std::make_shared<std::atomic<bool>>(false);
    auto dtorStarted = std::make_shared<std::atomic<bool>>(false);
    auto dispatchStarted = std::make_shared<std::atomic<bool>>(false);
    auto releaseDone = std::make_shared<std::atomic<bool>>(false);
    sptr<ProgrammableNetConnCallbackTest> victim = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    wptr<ProgrammableNetConnCallbackTest> weakVictim = victim;
    const NetConnClient::NetConnCallbackManager *mgrRaw = netConnCallbackManager.GetRefPtr();
    const INetConnCallback *keyRaw = victim.GetRefPtr();
    victim->hook_ = [netConnCallbackManager, weakVictim, selfRemoveRet, dispatchStarted, releaseDone]() {
        dispatchStarted->store(true);
        sptr<ProgrammableNetConnCallbackTest> self = weakVictim.promote();
        if (self == nullptr) {
            return;
        }
        // Rendezvous with the main thread: it drops its strong reference first, so after this
        // hook returns the guard's cb_ is the sole remaining reference and the destructor is
        // guaranteed to run on this worker thread inside the guard teardown chain.
        int32_t spinRound = 0;
        while (!releaseDone->load() && spinRound < TEST_QUIESCE_SPIN_ROUND) {
            ++spinRound;
            std::this_thread::sleep_for(std::chrono::milliseconds(TEST_QUIESCE_SPIN_INTERVAL_MS));
        }
        selfRemoveRet->store(netConnCallbackManager->RemoveNetConnCallback(self));
    };
    victim->dtorHook_ = [mgrRaw, keyRaw, ctxAlive, dtorStarted]() {
        // Runs inside the Programmable destructor on the worker thread, i.e. exactly in the
        // window where a user-side UnregisterNetConnCallback(this) re-entry would land: the
        // fast path fires if and only if the context still matches here.
        auto &ctx = NetConnClient::NetConnCallbackManager::CurrentDispatchCtx();
        ctxAlive->store(ctx.manager == mgrRaw && ctx.callback == keyRaw);
        dtorStarted->store(true);
    };
    ASSERT_EQ(netConnCallbackManager->AddNetConnCallback(victim), NETMANAGER_SUCCESS);
    sptr<NetHandle> netHandle = sptr<NetHandle>::MakeSptr(106);
    ASSERT_EQ(netConnCallbackManager->NetAvailable(netHandle), NETMANAGER_SUCCESS);
    int32_t spinRound = 0;
    while (!dispatchStarted->load() && spinRound < TEST_QUIESCE_SPIN_ROUND) {
        ++spinRound;
        std::this_thread::sleep_for(std::chrono::milliseconds(TEST_QUIESCE_SPIN_INTERVAL_MS));
    }
    ASSERT_TRUE(dispatchStarted->load());
    victim = nullptr;
    releaseDone->store(true);
    spinRound = 0;
    while (!dtorStarted->load() && spinRound < TEST_QUIESCE_SPIN_ROUND) {
        ++spinRound;
        std::this_thread::sleep_for(std::chrono::milliseconds(TEST_QUIESCE_SPIN_INTERVAL_MS));
    }
    ASSERT_TRUE(dtorStarted->load());
    EXPECT_EQ(selfRemoveRet->load(), NETMANAGER_SUCCESS);
    EXPECT_TRUE(ctxAlive->load());
}

/**
 * @tc.name: UnregisterNetConnCallbackOnDispatchThread001
 * @tc.desc: Unregistering a callback from inside its own dispatch (worker thread) must not run
 *           the empty-manager sweep synchronously: the sweep's unregister/restore IPC would block
 *           the single shared dispatch lane. On the dispatch thread the cleanup is skipped, the
 *           emptied manager stays in the map, and the service unregister IPC is deferred to the
 *           next caller-side (main thread) path, which then collects the idle entry.
 * @tc.type: FUNC
 */
HWTEST_F(NetConnClientTest, UnregisterNetConnCallbackOnDispatchThread001, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, UnregisterNetConnCallback(_)).Times(1).WillOnce(Return(NETMANAGER_SUCCESS));
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    std::shared_ptr<ffrt::queue> ffrtQueue = std::make_shared<ffrt::queue>("NetConnClientTest");
    auto manager = sptr<NetConnClient::NetConnCallbackManager>::MakeSptr(ffrtQueue);
    auto selfRemoveRet = std::make_shared<std::atomic<int32_t>>(-1);
    auto hookFinished = std::make_shared<std::atomic<bool>>(false);
    wptr<ProgrammableNetConnCallbackTest> weakCallback;
    sptr<ProgrammableNetConnCallbackTest> victim;
    victim = sptr<ProgrammableNetConnCallbackTest>::MakeSptr();
    weakCallback = victim;
    victim->hook_ = [netConnClient, weakCallback, selfRemoveRet, hookFinished]() {
        sptr<ProgrammableNetConnCallbackTest> self = weakCallback.promote();
        if (self == nullptr) {
            hookFinished->store(true);
            return;
        }
        selfRemoveRet->store(netConnClient->UnregisterNetConnCallback(self));
        hookFinished->store(true);
    };
    ASSERT_EQ(manager->AddNetConnCallback(victim), NETMANAGER_SUCCESS);
    netConnClient->netConnCallbackManagerMap_[netConnClient->defaultNetSpecifier_] = manager;
    sptr<NetHandle> netHandle = sptr<NetHandle>::MakeSptr(107);
    ASSERT_EQ(manager->NetAvailable(netHandle), NETMANAGER_SUCCESS);
    int32_t spinRound = 0;
    while (!hookFinished->load() && spinRound < TEST_QUIESCE_SPIN_ROUND) {
        ++spinRound;
        std::this_thread::sleep_for(std::chrono::milliseconds(TEST_QUIESCE_SPIN_INTERVAL_MS));
    }
    ASSERT_TRUE(hookFinished->load());
    // The self-unregister succeeded through the fast path and the sweep was skipped on the worker:
    // the emptied manager is still in the map and no service unregister IPC was issued yet.
    EXPECT_EQ(selfRemoveRet->load(), NETMANAGER_SUCCESS);
    EXPECT_EQ(netConnClient->netConnCallbackManagerMap_.size(), 1);
    // The next caller-side NOT_FOUND retry runs the sweep on the main thread and collects the
    // idle manager entry (this is the single service unregister allowed by the mock above).
    int32_t retryRet = netConnClient->UnregisterNetConnCallback(victim);
    EXPECT_EQ(retryRet, NET_CONN_ERR_CALLBACK_NOT_FOUND);
    EXPECT_EQ(netConnClient->netConnCallbackManagerMap_.size(), 0);
}

HWTEST_F(NetConnClientTest, GetSystemNetPortStatesTest001, TestSize.Level1)
{
    NetPortStatesInfo netPortStatesInfo;
    auto ret = NetConnClient::GetInstance().GetSystemNetPortStates(netPortStatesInfo);
    EXPECT_NE(ret, 0);
}

HWTEST_F(NetConnClientTest, RefreshGlobalHttpProxy001, TestSize.Level1)
{
    auto ret = NetConnClient::GetInstance().RefreshGlobalHttpProxy(nullptr);
    EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
}

HWTEST_F(NetConnClientTest, RefreshGlobalHttpProxy002, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, RefreshGlobalHttpProxy(_)).WillRepeatedly(Return(NETMANAGER_SUCCESS));
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    bool callbackInvoked = false;
    int32_t callbackResult = -1;
    HttpProxy callbackProxy;
    auto callback = [&callbackInvoked, &callbackResult, &callbackProxy](int32_t result, const HttpProxy &httpProxy) {
        callbackInvoked = true;
        callbackResult = result;
        callbackProxy = httpProxy;
    };
    auto ret = netConnClient->RefreshGlobalHttpProxy(callback);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(netConnClient->refreshInProgress_);
    EXPECT_NE(netConnClient->refreshCallbackStub_, nullptr);
    netConnClient->ResetRefreshState();
}

HWTEST_F(NetConnClientTest, RefreshGlobalHttpProxy003, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = nullptr;
    auto callback = [](int32_t result, const HttpProxy &httpProxy) {};
    auto ret = netConnClient->RefreshGlobalHttpProxy(callback);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
    EXPECT_FALSE(netConnClient->refreshInProgress_);
}

HWTEST_F(NetConnClientTest, PrepareRefreshCallback001, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    bool needSendRequest = false;
    auto callback = [](int32_t result, const HttpProxy &httpProxy) {};
    auto ret = netConnClient->PrepareRefreshCallback(callback, needSendRequest);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(needSendRequest);
    EXPECT_TRUE(netConnClient->refreshInProgress_);
    EXPECT_NE(netConnClient->refreshCallbackStub_, nullptr);
    netConnClient->ResetRefreshState();
}

HWTEST_F(NetConnClientTest, PrepareRefreshCallback002, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->refreshInProgress_ = true;
    bool needSendRequest = false;
    auto callback = [](int32_t result, const HttpProxy &httpProxy) {};
    auto ret = netConnClient->PrepareRefreshCallback(callback, needSendRequest);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_FALSE(needSendRequest);
    EXPECT_EQ(netConnClient->pendingRefreshCallbacks_.size(), 1u);
    netConnClient->ResetRefreshState();
}

HWTEST_F(NetConnClientTest, PrepareRefreshCallback003, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    auto callback1 = [](int32_t result, const HttpProxy &httpProxy) {};
    auto callback2 = [](int32_t result, const HttpProxy &httpProxy) {};
    bool needSendRequest1 = false;
    auto ret = netConnClient->PrepareRefreshCallback(callback1, needSendRequest1);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_TRUE(needSendRequest1);
    bool needSendRequest2 = false;
    ret = netConnClient->PrepareRefreshCallback(callback2, needSendRequest2);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_FALSE(needSendRequest2);
    EXPECT_EQ(netConnClient->pendingRefreshCallbacks_.size(), 2u);
    netConnClient->ResetRefreshState();
}

HWTEST_F(NetConnClientTest, PrepareRefreshCallback004, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->refreshInProgress_ = true;
    netConnClient->pendingRefreshCallbacks_.push_back([](int32_t, const HttpProxy &) {});
    bool needSendRequest = false;
    auto callback = [](int32_t result, const HttpProxy &httpProxy) {};
    auto ret = netConnClient->PrepareRefreshCallback(callback, needSendRequest);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_FALSE(needSendRequest);
    EXPECT_EQ(netConnClient->pendingRefreshCallbacks_.size(), 2u);
    netConnClient->ResetRefreshState();
}

HWTEST_F(NetConnClientTest, SendRefreshHttpProxyRequest001, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, RefreshGlobalHttpProxy(_)).WillRepeatedly(Return(NETMANAGER_SUCCESS));
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    auto stub = new (std::nothrow) RefreshHttpProxyCallbackStub();
    auto ret = netConnClient->SendRefreshHttpProxyRequest(stub);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetConnClientTest, SendRefreshHttpProxyRequest002, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = nullptr;
    netConnClient->refreshInProgress_ = true;
    auto stub = new (std::nothrow) RefreshHttpProxyCallbackStub();
    auto ret = netConnClient->SendRefreshHttpProxyRequest(stub);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
    EXPECT_FALSE(netConnClient->refreshInProgress_);
}

HWTEST_F(NetConnClientTest, SendRefreshHttpProxyRequest003, TestSize.Level1)
{
    EXPECT_CALL(*mockNetConnService, RefreshGlobalHttpProxy(_)).WillRepeatedly(Return(NETMANAGER_ERR_INTERNAL));
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->NetConnService_ = mockNetConnService;
    netConnClient->refreshInProgress_ = true;
    auto stub = new (std::nothrow) RefreshHttpProxyCallbackStub();
    auto ret = netConnClient->SendRefreshHttpProxyRequest(stub);
    EXPECT_EQ(ret, NETMANAGER_ERR_INTERNAL);
    EXPECT_FALSE(netConnClient->refreshInProgress_);
}

HWTEST_F(NetConnClientTest, ResetRefreshState001, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->refreshInProgress_ = true;
    netConnClient->refreshCallbackStub_ = new (std::nothrow) RefreshHttpProxyCallbackStub();
    netConnClient->pendingRefreshCallbacks_.push_back([](int32_t, const HttpProxy &) {});
    netConnClient->pendingRefreshCallbacks_.push_back([](int32_t, const HttpProxy &) {});
    netConnClient->ResetRefreshState();
    EXPECT_FALSE(netConnClient->refreshInProgress_);
    EXPECT_EQ(netConnClient->refreshCallbackStub_, nullptr);
    EXPECT_TRUE(netConnClient->pendingRefreshCallbacks_.empty());
}

HWTEST_F(NetConnClientTest, ResetRefreshState002, TestSize.Level1)
{
    auto netConnClient = std::make_shared<NetConnClient>();
    netConnClient->ResetRefreshState();
    EXPECT_FALSE(netConnClient->refreshInProgress_);
    EXPECT_EQ(netConnClient->refreshCallbackStub_, nullptr);
    EXPECT_TRUE(netConnClient->pendingRefreshCallbacks_.empty());
}

} // namespace NetManagerStandard
} // namespace OHOS
