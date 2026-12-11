/*
 * Copyright (c) 2023-2024 Huawei Device Co., Ltd.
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

#ifdef GTEST_API_
#define private public
#define protected public
#endif
#include "common_net_diag_callback_test.h"
#include "common_mock_netmanager_permission.h"
#include "net_manager_constants.h"
#include "common_notify_callback_test.h"
#include "common_test_env_check.h"
#include "i_netsys_service.h"
#include "net_dns_result_callback_stub.h"
#include "netnative_log_wrapper.h"
#include "netsys_ipc_interface_code.h"
#include "mock_netsys_native_service_stub.h"
#include "bpf_def.h"
#ifdef FEATURE_NET_FIREWALL_ENABLE
#include "netfirewall_parcel.h"
#endif

namespace OHOS {
namespace NetsysNative {
namespace {
using namespace testing::ext;
#define DTEST_LOG std::cout << __func__ << ":" << __LINE__ << ":"
} // namespace
static constexpr uint64_t TEST_COOKIE = 1;
static constexpr uint64_t TEST_UID = 1;
static constexpr uint32_t TEST_UID_U32 = 1;

class TestNetDnsResultCallback : public NetDnsResultCallbackStub {
public:
    TestNetDnsResultCallback() = default;
    ~TestNetDnsResultCallback() override{};

    int32_t OnDnsResultReport(uint32_t size, const std::list<NetDnsResultReport>) override
    {
        return 0;
    }
};
class NetsysNativeServiceStubTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();

    static inline std::shared_ptr<NetsysNativeServiceStub> notifyStub_ = nullptr;
    sptr<NetDiagCallbackStubTest> ptrCallback = new NetDiagCallbackStubTest();
};

void NetsysNativeServiceStubTest::SetUpTestCase()
{
    notifyStub_ = std::make_shared<TestNetsysNativeServiceStub>();
}

void NetsysNativeServiceStubTest::TearDownTestCase() {}

void NetsysNativeServiceStubTest::SetUp() {}

void NetsysNativeServiceStubTest::TearDown() {}

namespace {
class DnsFamilyRecordingStub : public TestNetsysNativeServiceStub {
public:
    int32_t SetNetworkDnsFamilyCapability(uint16_t netId, bool ipv4Enable, bool ipv6Enable) override
    {
        ++calls;
        lastNetId = netId;
        ipv4 = ipv4Enable;
        ipv6 = ipv6Enable;
        return result;
    }

    uint32_t calls = 0;
    uint16_t lastNetId = 0;
    bool ipv4 = false;
    bool ipv6 = false;
    int32_t result = NetManagerStandard::NETMANAGER_SUCCESS;
};

class DnsFamilyFailingAllocator : public Allocator {
public:
    void *Alloc(size_t size) override { return nullptr; }
    void *Realloc(void *data, size_t size) override { return nullptr; }
    void Dealloc(void *data) override {}
};
} // namespace

class NetsysDnsFamilyStubTest : public testing::Test {
public:
    void SetUp() override { NetManagerStandard::SetMockNetSysInternalPermissionResult(true); }
    void TearDown() override { NetManagerStandard::SetMockNetSysInternalPermissionResult(true); }

    DnsFamilyRecordingStub stub;
};

HWTEST_F(NetsysDnsFamilyStubTest, PermissionDenied, TestSize.Level1)
{
    NetManagerStandard::SetMockNetSysInternalPermissionResult(false);
    MessageParcel data;
    MessageParcel reply;
    EXPECT_EQ(stub.CmdSetNetworkDnsFamilyCapability(data, reply),
        NetManagerStandard::NETMANAGER_ERR_PERMISSION_DENIED);
    EXPECT_EQ(stub.calls, 0u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

HWTEST_F(NetsysDnsFamilyStubTest, TruncatedFields, TestSize.Level1)
{
    // Fail each Read independently, including both short-circuit continuation paths.
    for (uint32_t fields = 0; fields < 3; ++fields) {
        SCOPED_TRACE(fields);
        MessageParcel data;
        MessageParcel reply;
        if (fields >= 1) {
            ASSERT_TRUE(data.WriteUint16(60123));
        }
        if (fields >= 2) {
            ASSERT_TRUE(data.WriteBool(true));
        }
        EXPECT_EQ(stub.CmdSetNetworkDnsFamilyCapability(data, reply), ERR_FLATTEN_OBJECT);
        EXPECT_EQ(stub.calls, 0u);
        EXPECT_EQ(reply.GetDataSize(), 0u);
    }
}

HWTEST_F(NetsysDnsFamilyStubTest, BooleanCombinations, TestSize.Level1)
{
    for (bool ipv4 : {false, true}) {
        for (bool ipv6 : {false, true}) {
            MessageParcel data;
            MessageParcel reply;
            ASSERT_TRUE(data.WriteUint16(60123));
            ASSERT_TRUE(data.WriteBool(ipv4));
            ASSERT_TRUE(data.WriteBool(ipv6));
            EXPECT_EQ(stub.CmdSetNetworkDnsFamilyCapability(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
            int32_t result = ERR_INVALID_DATA;
            ASSERT_TRUE(reply.ReadInt32(result));
            EXPECT_EQ(result, NetManagerStandard::NETMANAGER_SUCCESS);
            EXPECT_EQ(stub.lastNetId, 60123);
            EXPECT_EQ(stub.ipv4, ipv4);
            EXPECT_EQ(stub.ipv6, ipv6);
        }
    }
    EXPECT_EQ(stub.calls, 4u);
}

HWTEST_F(NetsysDnsFamilyStubTest, ServiceErrorInReply, TestSize.Level1)
{
    stub.result = -ENOENT;
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteUint16(UINT16_MAX));
    ASSERT_TRUE(data.WriteBool(false));
    ASSERT_TRUE(data.WriteBool(true));
    EXPECT_EQ(stub.CmdSetNetworkDnsFamilyCapability(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
    int32_t result = 0;
    ASSERT_TRUE(reply.ReadInt32(result));
    EXPECT_EQ(result, -ENOENT);
    EXPECT_EQ(stub.calls, 1u);
    EXPECT_EQ(stub.lastNetId, UINT16_MAX);
}

HWTEST_F(NetsysDnsFamilyStubTest, ReplyAllocationFailure, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteUint16(60123));
    ASSERT_TRUE(data.WriteBool(true));
    ASSERT_TRUE(data.WriteBool(false));
    // Parcel takes ownership of this allocator; no process-wide allocation failure is injected.
    ASSERT_TRUE(reply.SetAllocator(new DnsFamilyFailingAllocator()));
    EXPECT_EQ(stub.CmdSetNetworkDnsFamilyCapability(data, reply), ERR_FLATTEN_OBJECT);
    EXPECT_EQ(stub.calls, 1u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

namespace {
class PresetDomainsRecordingStub : public TestNetsysNativeServiceStub {
public:
    int32_t SetPresetDomains(const std::map<uint32_t, std::vector<std::string>> &domains) override
    {
        ++calls;
        lastDomains = domains;
        return result;
    }

    uint32_t calls = 0;
    std::map<uint32_t, std::vector<std::string>> lastDomains;
    int32_t result = NetManagerStandard::NETMANAGER_SUCCESS;
};
} // namespace

class NetsysPresetDomainsStubTest : public testing::Test {
public:
    void SetUp() override { NetManagerStandard::SetMockNetSysInternalPermissionResult(true); }
    void TearDown() override { NetManagerStandard::SetMockNetSysInternalPermissionResult(true); }

    PresetDomainsRecordingStub stub;
};

HWTEST_F(NetsysPresetDomainsStubTest, PresetDomainsPermissionDenied, TestSize.Level1)
{
    NetManagerStandard::SetMockNetSysInternalPermissionResult(false);
    MessageParcel data;
    MessageParcel reply;
    EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), NetManagerStandard::NETMANAGER_ERR_PERMISSION_DENIED);
    EXPECT_EQ(stub.calls, 0u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

HWTEST_F(NetsysPresetDomainsStubTest, PresetDomainsParseFailures, TestSize.Level1)
{
    // Mirror the stub limits maxPresetUidNum / maxDomainNum (both 128)
    constexpr int32_t maxPresetUidNum = 128;
    constexpr int32_t maxDomainNum = 128;
    // Each block fails exactly one read or one range check in ReadPresetDomainsFromParcel
    {
        // Nothing written - read uid num failed
        MessageParcel data;
        MessageParcel reply;
        EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), ERR_FLATTEN_OBJECT);
    }
    {
        // Negative uid num
        MessageParcel data;
        MessageParcel reply;
        ASSERT_TRUE(data.WriteInt32(-1));
        EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), ERR_FLATTEN_OBJECT);
    }
    {
        // Uid num exceeds maxPresetUidNum
        MessageParcel data;
        MessageParcel reply;
        ASSERT_TRUE(data.WriteInt32(maxPresetUidNum + 1));
        EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), ERR_FLATTEN_OBJECT);
    }
    {
        // Uid num without uid - read uid failed
        MessageParcel data;
        MessageParcel reply;
        ASSERT_TRUE(data.WriteInt32(1));
        EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), ERR_FLATTEN_OBJECT);
    }
    {
        // Uid without domain num - read domain num failed
        MessageParcel data;
        MessageParcel reply;
        ASSERT_TRUE(data.WriteInt32(1));
        ASSERT_TRUE(data.WriteUint32(20000001));
        EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), ERR_FLATTEN_OBJECT);
    }
    {
        // Negative domain num
        MessageParcel data;
        MessageParcel reply;
        ASSERT_TRUE(data.WriteInt32(1));
        ASSERT_TRUE(data.WriteUint32(20000001));
        ASSERT_TRUE(data.WriteInt32(-1));
        EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), ERR_FLATTEN_OBJECT);
    }
    {
        // Domain num exceeds maxDomainNum
        MessageParcel data;
        MessageParcel reply;
        ASSERT_TRUE(data.WriteInt32(1));
        ASSERT_TRUE(data.WriteUint32(20000001));
        ASSERT_TRUE(data.WriteInt32(maxDomainNum + 1));
        EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), ERR_FLATTEN_OBJECT);
    }
    {
        // Empty domain string
        MessageParcel data;
        MessageParcel reply;
        ASSERT_TRUE(data.WriteInt32(1));
        ASSERT_TRUE(data.WriteUint32(20000001));
        ASSERT_TRUE(data.WriteInt32(1));
        ASSERT_TRUE(data.WriteString(""));
        EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), ERR_FLATTEN_OBJECT);
    }
    EXPECT_EQ(stub.calls, 0u);
}

HWTEST_F(NetsysPresetDomainsStubTest, PresetDomainsSkipInvalid, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(1));
    ASSERT_TRUE(data.WriteUint32(20000001));
    ASSERT_TRUE(data.WriteInt32(3));
    // Longer than DNS_DOMAIN_NAME_SIZE - skipped by the charset validation
    ASSERT_TRUE(data.WriteString(std::string(DNS_DOMAIN_NAME_SIZE + 1, 'a')));
    // Character outside letters/digits/'.'/'-' - skipped by the charset validation
    ASSERT_TRUE(data.WriteString("exam_ple.com"));
    // Valid domain - kept
    ASSERT_TRUE(data.WriteString("example.com"));
    EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(stub.calls, 1u);
    ASSERT_EQ(stub.lastDomains.size(), 1u);
    EXPECT_EQ(stub.lastDomains[20000001], std::vector<std::string>({"example.com"}));
    int32_t result = 0;
    ASSERT_TRUE(reply.ReadInt32(result));
    EXPECT_EQ(result, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysPresetDomainsStubTest, PresetDomainsMultipleUids, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(2));
    ASSERT_TRUE(data.WriteUint32(20000001));
    ASSERT_TRUE(data.WriteInt32(1));
    ASSERT_TRUE(data.WriteString("example.com"));
    ASSERT_TRUE(data.WriteUint32(20000002));
    ASSERT_TRUE(data.WriteInt32(2));
    ASSERT_TRUE(data.WriteString("a.example.com"));
    ASSERT_TRUE(data.WriteString("b.example.com"));
    EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(stub.calls, 1u);
    ASSERT_EQ(stub.lastDomains.size(), 2u);
    EXPECT_EQ(stub.lastDomains[20000001], std::vector<std::string>({"example.com"}));
    EXPECT_EQ(stub.lastDomains[20000002], std::vector<std::string>({"a.example.com", "b.example.com"}));
}

HWTEST_F(NetsysPresetDomainsStubTest, PresetDomainsEmptyMap, TestSize.Level1)
{
    // Uid num is 0 - the empty domains map clears all preset domains in SetPresetDomains
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(0));
    EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(stub.calls, 1u);
    EXPECT_TRUE(stub.lastDomains.empty());
}

HWTEST_F(NetsysPresetDomainsStubTest, PresetDomainsServiceErrorInReply, TestSize.Level1)
{
    stub.result = -ENOENT;
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(1));
    ASSERT_TRUE(data.WriteUint32(20000001));
    ASSERT_TRUE(data.WriteInt32(1));
    ASSERT_TRUE(data.WriteString("example.com"));
    // The service error code is written into the reply, the stub still returns success
    EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
    int32_t result = 0;
    ASSERT_TRUE(reply.ReadInt32(result));
    EXPECT_EQ(result, -ENOENT);
    EXPECT_EQ(stub.calls, 1u);
}

HWTEST_F(NetsysPresetDomainsStubTest, PresetDomainsReplyAllocationFailure, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(1));
    ASSERT_TRUE(data.WriteUint32(20000001));
    ASSERT_TRUE(data.WriteInt32(1));
    ASSERT_TRUE(data.WriteString("example.com"));
    // Parcel takes ownership of this allocator; no process-wide allocation failure is injected.
    ASSERT_TRUE(reply.SetAllocator(new DnsFamilyFailingAllocator()));
    EXPECT_EQ(stub.CmdSetPresetDomains(data, reply), ERR_FLATTEN_OBJECT);
    EXPECT_EQ(stub.calls, 1u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetResolverConfig001, TestSize.Level1)
{
    uint16_t netId = 1001;
    uint16_t baseTimeoutMsec = 0;
    uint8_t retryCount = 0;
    int32_t vServerSize = 2;
    std::string strServer = "TestServer";

    int32_t vDomainSize = 1;
    std::string strDomain = "TestDomain";

    MessageParcel data;
    EXPECT_TRUE(data.WriteUint16(netId));
    EXPECT_TRUE(data.WriteUint16(baseTimeoutMsec));
    EXPECT_TRUE(data.WriteUint16(retryCount));
    EXPECT_TRUE(data.WriteUint32(vServerSize));
    EXPECT_TRUE(data.WriteString(strServer));
    EXPECT_TRUE(data.WriteUint32(vDomainSize));
    EXPECT_TRUE(data.WriteString(strDomain));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetResolverConfig(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetResolverConfig002, TestSize.Level1)
{
    uint16_t netId = 1001;
    uint16_t baseTimeoutMsec = 0;
    uint8_t retryCount = 0;
    int32_t vServerSize = 0;
    int32_t vDomainSize = 0;
    MessageParcel data;
    EXPECT_TRUE(data.WriteUint16(netId));
    EXPECT_TRUE(data.WriteUint16(baseTimeoutMsec));
    EXPECT_TRUE(data.WriteUint8(retryCount));
    EXPECT_TRUE(data.WriteUint32(vServerSize));
    EXPECT_TRUE(data.WriteUint32(vDomainSize));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetResolverConfig(data, reply);
    DTEST_LOG << "CmdSetResolverConfig002" << ret << std::endl;
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetResolverConfig003, TestSize.Level1)
{
    uint16_t netId = 1001;
    uint16_t baseTimeoutMsec = 0;
    uint8_t retryCount = 0;
    int32_t vServerSize = 2;
    std::string server = "testserver";
    int32_t vDomainSize = 2;
    std::string domain = "testdomain";
    MessageParcel data;
    EXPECT_TRUE(data.WriteUint16(netId));
    EXPECT_TRUE(data.WriteUint16(baseTimeoutMsec));
    EXPECT_TRUE(data.WriteUint8(retryCount));
    EXPECT_TRUE(data.WriteUint32(vServerSize));
    for (int32_t i = 0; i < vServerSize; i++) {
        EXPECT_TRUE(data.WriteString(server));
    }

    EXPECT_TRUE(data.WriteUint32(vDomainSize));
    for (int32_t i = 0; i < vDomainSize; i++) {
        EXPECT_TRUE(data.WriteString(domain));
    }
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetResolverConfig(data, reply);
    DTEST_LOG << "CmdSetResolverConfig003" << ret << std::endl;
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetResolverConfig001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    uint16_t netId = 1001;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint16(netId));
    int32_t ret = notifyStub_->CmdGetResolverConfig(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdCreateNetworkCache001, TestSize.Level1)
{
    MessageParcel data;
    uint16_t netId = 1001;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint16(netId));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdCreateNetworkCache(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDestroyNetworkCache001, TestSize.Level1)
{
    MessageParcel data;
    uint16_t netId = 1001;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint16(netId));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdDestroyNetworkCache(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetAddrInfo001, TestSize.Level1)
{
    std::string hostName = "TestHostName";
    std::string serverName = "TestServerName";

    struct AddrInfo addrInfo;
    addrInfo.aiFlags = 0;
    addrInfo.aiFamily = AF_INET;

    uint16_t netId = 1001;

    MessageParcel data;
    EXPECT_TRUE(data.WriteString(hostName));
    EXPECT_TRUE(data.WriteString(serverName));
    EXPECT_TRUE(data.WriteRawData(&addrInfo, sizeof(AddrInfo)));
    EXPECT_TRUE(data.WriteUint16(netId));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetAddrInfo(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetAddrInfo002, TestSize.Level1)
{
    std::string hostName = "TestHostName";
    std::string serverName = "TestServerName";

    struct AddrInfo addrInfo;
    addrInfo.aiFlags = 0;
    addrInfo.aiFamily = 9999;
    uint16_t netId = 1001;

    MessageParcel data;
    EXPECT_TRUE(data.WriteString(hostName));
    EXPECT_TRUE(data.WriteString(serverName));
    EXPECT_TRUE(data.WriteRawData(&addrInfo, sizeof(AddrInfo)));
    EXPECT_TRUE(data.WriteUint16(netId));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetAddrInfo(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetInterfaceMtu001, TestSize.Level1)
{
    std::string ifName = "ifName";
    int32_t mtu = 0;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(ifName));
    EXPECT_TRUE(data.WriteUint32(mtu));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetInterfaceMtu(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetInterfaceMtu001, TestSize.Level1)
{
    std::string ifName = "ifName";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(ifName));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetInterfaceMtu(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdRegisterNotifyCallback001, TestSize.Level1)
{
    std::string ifName = "ifName";
    sptr<INotifyCallback> callback = new (std::nothrow) NotifyCallbackTest();
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteRemoteObject(callback->AsObject().GetRefPtr()));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdRegisterNotifyCallback(data, reply);
    EXPECT_EQ(ret, -1);
    MessageParcel data2;
    EXPECT_TRUE(data2.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data2.WriteRemoteObject(callback->AsObject().GetRefPtr()));
    ret = notifyStub_->CmdUnRegisterNotifyCallback(data2, reply);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdRegisterNotifyCallback002, TestSize.Level1)
{
    std::string ifName = "ifName";
    sptr<INotifyCallback> callback = new (std::nothrow) NotifyCallbackTest();
    MessageParcel data;
    EXPECT_TRUE(data.WriteRemoteObject(callback->AsObject().GetRefPtr()));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdRegisterNotifyCallback(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
    MessageParcel data2;
    EXPECT_TRUE(data2.WriteRemoteObject(callback->AsObject().GetRefPtr()));
    ret = notifyStub_->CmdUnRegisterNotifyCallback(data2, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetworkRouteParcel001, TestSize.Level1)
{
    uint16_t netId = 1001;
    std::string ifName = "ifName";
    std::string destination = "destination";
    std::string nextHop = "nextHop";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint16(netId));
    EXPECT_TRUE(data.WriteString(ifName));
    EXPECT_TRUE(data.WriteString(destination));
    EXPECT_TRUE(data.WriteString(nextHop));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNetworkAddRouteParcel(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdNetworkRemoveRouteParcel(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetworkDefault001, TestSize.Level1)
{
    uint16_t netId = 1001;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint16(netId));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNetworkSetDefault(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdNetworkGetDefault(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdNetworkClearDefault(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdProcSysNet001, TestSize.Level1)
{
    int32_t family = 0;
    int32_t which = 0;
    std::string ifName = "TestIfName";
    std::string parameter = "TestParameter";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(family));
    EXPECT_TRUE(data.WriteUint32(which));
    EXPECT_TRUE(data.WriteString(ifName));
    EXPECT_TRUE(data.WriteString(parameter));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetProcSysNet(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    std::string value = "TestValue";
    EXPECT_TRUE(data.WriteString(value));

    ret = notifyStub_->CmdSetProcSysNet(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetworkCreatePhysical001, TestSize.Level1)
{
    int32_t netId = 1001;
    int32_t permission = 0;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(netId));
    EXPECT_TRUE(data.WriteUint32(permission));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNetworkCreatePhysical(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdInterfaceAddress001, TestSize.Level1)
{
    std::string interfaceName = "testInterfaceName";
    std::string ipAddr = "testIpAddr";
    int32_t prefixLength = 10;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(interfaceName));
    EXPECT_TRUE(data.WriteString(ipAddr));
    EXPECT_TRUE(data.WriteUint32(prefixLength));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdAddInterfaceAddress(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdDelInterfaceAddress(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdInterfaceSetIpAddress001, TestSize.Level1)
{
    std::string interfaceName = "testInterfaceName";
    std::string ipAddress = "testIpAddr";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(interfaceName));
    EXPECT_TRUE(data.WriteString(ipAddress));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdInterfaceSetIpAddress(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdInterfaceSetIffUp001, TestSize.Level1)
{
    std::string interfaceName = "testInterfaceName";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(interfaceName));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdInterfaceSetIffUp(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetworkInterface001, TestSize.Level1)
{
    int32_t netId = 1001;
    std::string interfaceName = "testInterfaceName";
    NetBearType bearerType = BEARER_DEFAULT;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(interfaceName));
    EXPECT_TRUE(data.WriteUint32(netId));
    EXPECT_TRUE(data.WriteUint8(bearerType));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNetworkAddInterface(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    notifyStub_->CmdNetworkRemoveInterface(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetworkDestroy001, TestSize.Level1)
{
    int32_t netId = 1001;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(netId));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNetworkDestroy(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetFwmarkForNetwork001, TestSize.Level1)
{
    int32_t netId = 1001;
    int32_t mark = 0;
    int32_t mask = 0;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(netId));
    EXPECT_TRUE(data.WriteUint32(mark));
    EXPECT_TRUE(data.WriteUint32(mask));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetFwmarkForNetwork(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdInterfaceConfig001, TestSize.Level1)
{
    std::string ifName = "testIfName";
    std::string hwAddr = "testHwAddr";
    std::string ipv4Addr = "testIpv4Addr";
    uint32_t prefixLength = 0;
    uint32_t vServerSize = 1;
    std::string flag = "testFlag";

    MessageParcel data;
    EXPECT_TRUE(data.WriteString(ifName));
    EXPECT_TRUE(data.WriteString(hwAddr));
    EXPECT_TRUE(data.WriteString(ipv4Addr));
    EXPECT_TRUE(data.WriteUint32(prefixLength));
    EXPECT_TRUE(data.WriteUint32(vServerSize));
    EXPECT_TRUE(data.WriteString(flag));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetInterfaceConfig(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdGetInterfaceConfig(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdInterfaceGetList001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdInterfaceGetList(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDhcpClient001, TestSize.Level1)
{
    std::string iface = "testIface";
    bool bIpv6 = true;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(iface));
    EXPECT_TRUE(data.WriteBool(bIpv6));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdStartDhcpClient(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdStopDhcpClient(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdRenewDhcpClient001, TestSize.Level1)
{
    std::string iface = "testIface";
    bool bIpv6 = true;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(iface));
    EXPECT_TRUE(data.WriteBool(bIpv6));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdRenewDhcpClient(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
    EXPECT_TRUE(reply.ReadInt32(ret));
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdRenewDhcpClient002, TestSize.Level1)
{
    std::string iface = "testIface";
    bool bIpv6 = false;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(iface));
    EXPECT_TRUE(data.WriteBool(bIpv6));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdRenewDhcpClient(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
    EXPECT_TRUE(reply.ReadInt32(ret));
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDhcpService001, TestSize.Level1)
{
    std::string iface = "testIface";
    std::string ipv4addr = "testIpv4addr";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(iface));
    EXPECT_TRUE(data.WriteString(ipv4addr));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdStartDhcpService(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdStopDhcpService(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdIpForwarding001, TestSize.Level1)
{
    std::string requester = "testRequester";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(requester));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdIpEnableForwarding(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdIpDisableForwarding(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNat001, TestSize.Level1)
{
    std::string downstreamIface = "testDownstreamIface";
    std::string upstreamIface = "testUpstreamIface";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(downstreamIface));
    EXPECT_TRUE(data.WriteString(upstreamIface));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdEnableNat(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdDisableNat(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdIpfwdInterfaceForward001, TestSize.Level1)
{
    std::string fromIface = "testFromIface";
    std::string toIface = "testToIface";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(fromIface));
    EXPECT_TRUE(data.WriteString(toIface));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdIpfwdAddInterfaceForward(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdIpfwdRemoveInterfaceForward(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdBandwidthEnableDataSaver001, TestSize.Level1)
{
    bool enable = true;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteBool(enable));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdBandwidthEnableDataSaver(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdBandwidthIfaceQuota001, TestSize.Level1)
{
    std::string ifName = "testIfName";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(ifName));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdBandwidthSetIfaceQuota(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdBandwidthRemoveIfaceQuota(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdBandwidthList001, TestSize.Level1)
{
    uint32_t uid = 1001;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(uid));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdBandwidthAddDeniedList(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdBandwidthRemoveDeniedList(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdBandwidthAddAllowedList(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdBandwidthRemoveAllowedList(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdFirewallSetUidsListChain001, TestSize.Level1)
{
    uint32_t chain = 0;
    uint32_t uidSize = 1;
    uint32_t uid = 1001;

    MessageParcel data;
    EXPECT_TRUE(data.WriteUint32(chain));
    EXPECT_TRUE(data.WriteUint32(uidSize));
    EXPECT_TRUE(data.WriteUint32(uid));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdFirewallSetUidsAllowedListChain(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdFirewallSetUidsDeniedListChain(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdFirewallEnableChain001, TestSize.Level1)
{
    uint32_t chain = 0;
    bool enable = true;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(chain));
    EXPECT_TRUE(data.WriteBool(enable));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdFirewallEnableChain(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdFirewallSetUidRule001, TestSize.Level1)
{
    uint32_t chain = 0;
    uint32_t uid = 1001;
    uint32_t firewallRule = 1;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(chain));
    EXPECT_TRUE(data.WriteUint32(uid));
    EXPECT_TRUE(data.WriteUint32(firewallRule));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdFirewallSetUidRule(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdClearFirewallAllRules001, TestSize.Level1)
{
    uint32_t chain = 0;
    bool enable = true;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdClearFirewallAllRules(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdShareDnsSet001, TestSize.Level1)
{
    uint16_t netId = 0;

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint16(netId));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdShareDnsSet(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDnsProxyListen001, TestSize.Level1)
{
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdStartDnsProxyListen(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    ret = notifyStub_->CmdStopDnsProxyListen(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetNetworkSharingTraffic001, TestSize.Level1)
{
    std::string downIface = "testDownIface";
    std::string upIface = "testUpIface ";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteString(downIface));
    EXPECT_TRUE(data.WriteString(upIface));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetNetworkSharingTraffic(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetTotalStats001, TestSize.Level1)
{
    uint32_t type = 0;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteInt32(type));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetTotalStats(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetUidStats001, TestSize.Level1)
{
    uint32_t type = 0;
    uint32_t uId = 2020;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteInt32(type));
    EXPECT_TRUE(data.WriteInt32(uId));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetUidStats(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetIfaceStats001, TestSize.Level1)
{
    uint32_t type = 0;
    std::string Iface = "wlan0";

    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteInt32(type));
    EXPECT_TRUE(data.WriteString(Iface));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetIfaceStats(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetAllStatsInfo001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetAllStatsInfo(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDeleteStatsInfoTest001, TestSize.Level1)
{
    MessageParcel data;
    EXPECT_TRUE(data.WriteUint32(TEST_UID));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdDeleteStatsInfo(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetAllSimStatsInfoTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetAllSimStatsInfo(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDeleteSimStatsInfoTest001, TestSize.Level1)
{
    MessageParcel data;
    EXPECT_TRUE(data.WriteUint32(TEST_UID));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdDeleteSimStatsInfo(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, NetsysFreeAddrinfoTest001, TestSize.Level1)
{
    addrinfo *ai = nullptr;
    int32_t ret = notifyStub_->NetsysFreeAddrinfo(ai);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetInternetPermissionTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    uint32_t uid = 0;
    uint8_t allow = 1;
    ASSERT_TRUE(data.WriteUint32(uid));
    ASSERT_TRUE(data.WriteUint8(allow));
    int32_t ret = notifyStub_->CmdSetInternetPermission(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetworkCreateVirtualTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    data.WriteInt32(0);
    data.WriteBool(false);
    int32_t ret = notifyStub_->CmdNetworkCreateVirtual(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetworkAddUidsTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    data.WriteInt32(0);
    data.WriteInt32(0);
    int32_t ret = notifyStub_->CmdNetworkAddUids(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetworkDelUidsTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    data.WriteInt32(0);
    data.WriteInt32(0);
    int32_t ret = notifyStub_->CmdNetworkDelUids(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetIptablesCommandForResTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetIptablesCommandForRes(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetIpCommandForResTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    // A syntactically valid ip command passes CheckIpCommand. The command execution
    // result is written into the reply, and the stub returns NETMANAGER_SUCCESS
    // regardless of the command exit status, so this case is deterministic.
    EXPECT_TRUE(data.WriteString("ip route show table all"));
    int32_t ret = notifyStub_->CmdSetIpCommandForRes(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, OnRemoteRequestTest001, TestSize.Level1)
{
    uint32_t errcode = 9999;
    MessageParcel data;
    MessageParcel reply;
    MessageOption option;
    auto result = notifyStub_->OnRemoteRequest(errcode, data, reply, option);
    EXPECT_EQ(result, IPC_STUB_UNKNOW_TRANS_ERR);
    uint32_t code = 10;
    result = notifyStub_->OnRemoteRequest(code, data, reply, option);
    EXPECT_EQ(result, IPC_STUB_INVALID_DATA_ERR);
    auto descriptor = NetsysNativeServiceStub::GetDescriptor();
    data.WriteInterfaceToken(descriptor);
    code = 8;
    result = notifyStub_->OnRemoteRequest(code, data, reply, option);
    EXPECT_EQ(result, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetDiagPingHostCommandForResTest001, TestSize.Level1)
{
    NetDiagPingOption pingOption;
    MessageParcel data;

    pingOption.Marshalling(data);
    MessageParcel reply;

    int32_t ret = notifyStub_->CmdNetDiagPingHost(data, reply);
    EXPECT_EQ(ret, IPC_STUB_ERR);

    pingOption.Marshalling(data);
    data.WriteRemoteObject(ptrCallback->AsObject().GetRefPtr());
    ret = notifyStub_->CmdNetDiagPingHost(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetDiagGetRouteTableCommandForResTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;

    int32_t ret = notifyStub_->CmdNetDiagGetRouteTable(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetDiagGetSocketsInfoCommandForResTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    data.WriteUint8(NetDiagProtocolType::PROTOCOL_TYPE_ALL);
    int32_t ret = notifyStub_->CmdNetDiagGetSocketsInfo(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    data.WriteUint8(NetDiagProtocolType::PROTOCOL_TYPE_TCP);
    ret = notifyStub_->CmdNetDiagGetSocketsInfo(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    data.WriteUint8(NetDiagProtocolType::PROTOCOL_TYPE_UDP);
    ret = notifyStub_->CmdNetDiagGetSocketsInfo(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    data.WriteUint8(NetDiagProtocolType::PROTOCOL_TYPE_UNIX);
    ret = notifyStub_->CmdNetDiagGetSocketsInfo(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    data.WriteUint8(NetDiagProtocolType::PROTOCOL_TYPE_RAW);
    ret = notifyStub_->CmdNetDiagGetSocketsInfo(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetDiagSetInterfaceActiveStateCommandForResTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    data.WriteString("eth0");
    data.WriteBool(true);
    int32_t ret = notifyStub_->CmdNetDiagSetInterfaceActiveState(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    data.WriteString("eth0");
    data.WriteBool(false);
    ret = notifyStub_->CmdNetDiagSetInterfaceActiveState(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetDiagUpdateInterfaceConfigCommandForResTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;

    NetDiagIfaceConfig config;
    config.ifaceName_ = "eth0";
    const std::string ifaceName = "eth0";
    config.ipv4Addr_ = "192.168.222.234";
    config.mtu_ = 1000;
    config.ipv4Mask_ = "255.255.255.0";
    config.ipv4Bcast_ = "255.255.255.0";
    config.txQueueLen_ = 1000;
    config.Marshalling(data);
    data.WriteString("eth0");
    data.WriteBool(true);
    int32_t ret = notifyStub_->CmdNetDiagUpdateInterfaceConfig(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNetDiagGetInterfaceConfigCommandForResTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    data.WriteString("eth0");
    int32_t ret = notifyStub_->CmdNetDiagGetInterfaceConfig(data, reply);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    MessageParcel data1;
    MessageParcel reply1;
    data1.WriteString("eth1");
    int32_t ret1 = notifyStub_->CmdNetDiagGetInterfaceConfig(data1, reply1);
    EXPECT_EQ(ret1, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdAddStaticArp001, TestSize.Level1)
{
    std::string ipAddr = "192.168.1.100";
    std::string macAddr = "aa:bb:cc:dd:ee:ff";
    std::string ifName = "wlan0";

    MessageParcel data;
    EXPECT_TRUE(data.WriteString(ipAddr));
    EXPECT_TRUE(data.WriteString(macAddr));
    EXPECT_TRUE(data.WriteString(ifName));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdAddStaticArp(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDelStaticArp001, TestSize.Level1)
{
    std::string ipAddrTest = "192.168.1.100";
    std::string macAddrTest = "aa:bb:cc:dd:ee:ff";
    std::string ifNameTest = "wlan0";

    MessageParcel data;
    EXPECT_TRUE(data.WriteString(ipAddrTest));
    EXPECT_TRUE(data.WriteString(ifNameTest));
    EXPECT_TRUE(data.WriteString(ifNameTest));

    MessageParcel reply;
    auto ret = notifyStub_->CmdDelStaticArp(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdAddStaticIpv6Addr001, TestSize.Level1)
{
    std::string ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    std::string macAddr = "aa:bb:cc:dd:ee:ff";
    std::string ifName = "chba0";

    MessageParcel data;
    EXPECT_TRUE(data.WriteString(ipAddr));
    EXPECT_TRUE(data.WriteString(macAddr));
    EXPECT_TRUE(data.WriteString(ifName));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdAddStaticIpv6Addr(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDelStaticIpv6Addr001, TestSize.Level1)
{
    std::string ipAddrTest = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    std::string macAddrTest = "aa:bb:cc:dd:ee:ff";
    std::string ifNameTest = "chba0";

    MessageParcel data;
    EXPECT_TRUE(data.WriteString(ipAddrTest));
    EXPECT_TRUE(data.WriteString(ifNameTest));
    EXPECT_TRUE(data.WriteString(ifNameTest));

    MessageParcel reply;
    auto ret = notifyStub_->CmdDelStaticIpv6Addr(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetCookieStats001, TestSize.Level1)
{
    uint32_t type = 0;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(type));
    EXPECT_TRUE(data.WriteUint64(TEST_COOKIE));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetCookieStats(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdRegisterDnsResultListener001, TestSize.Level1)
{
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    sptr<INetDnsResultCallback> callback = new (std::nothrow) TestNetDnsResultCallback();
    EXPECT_TRUE(data.WriteRemoteObject(callback->AsObject().GetRefPtr()));
    uint32_t timeStep = 1;
    EXPECT_TRUE(data.WriteUint32(timeStep));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdRegisterDnsResultListener(data, reply);
    EXPECT_EQ(ret, IPC_STUB_ERR);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdUnregisterDnsResultListener001, TestSize.Level1)
{
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    sptr<INetDnsResultCallback> callback = new (std::nothrow) TestNetDnsResultCallback();
    EXPECT_TRUE(data.WriteRemoteObject(callback->AsObject().GetRefPtr()));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdUnregisterDnsResultListener(data, reply);
    EXPECT_EQ(ret, IPC_STUB_ERR);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetNetworkSharingType001, TestSize.Level1)
{
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetNetworkSharingType(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdUpdateNetworkSharingType001, TestSize.Level1)
{
    uint32_t type = 0;
    bool isOpen = true;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(type));
    EXPECT_TRUE(data.WriteBool(isOpen));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdUpdateNetworkSharingType(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetIpv6PrivacyExtensions001, TestSize.Level1)
{
    // The Cmd* handlers are invoked directly, so the parcel must NOT contain an
    // interface token: the first ReadString in the handler would otherwise read
    // the token and the iface name check would always fail.
    // 1. Parameter validation path, deterministic in any environment: an invalid
    //    (empty) interface name must be rejected with NETMANAGER_ERR_PARAMETER_ERROR.
    {
        MessageParcel data;
        MessageParcel reply;
        EXPECT_TRUE(data.WriteString(""));
        EXPECT_TRUE(data.WriteInt32(0));
        int32_t ret = notifyStub_->CmdSetIpv6PrivacyExtensions(data, reply);
        EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
    }
    {
        MessageParcel data;
        MessageParcel reply;
        EXPECT_TRUE(data.WriteString(""));
        EXPECT_TRUE(data.WriteInt32(0));
        EXPECT_TRUE(data.WriteBool(false));
        int32_t ret = notifyStub_->CmdSetIpv6Enable(data, reply);
        EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
    }
    {
        MessageParcel data;
        MessageParcel reply;
        EXPECT_TRUE(data.WriteString(""));
        EXPECT_TRUE(data.WriteInt32(0));
        int32_t ret = notifyStub_->CmdSetIpv6AutoConf(data, reply);
        EXPECT_EQ(ret, NETMANAGER_ERR_PARAMETER_ERROR);
    }

    // 2. Success path: writing /proc/sys/net/ipv6/conf/<iface>/ requires root and a
    //    real interface, so it can only run on a device environment.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::HasInterface("wlan0")) {
        GTEST_SKIP() << "CmdSetIpv6* success path requires root and iface wlan0";
    }
    {
        MessageParcel validData;
        MessageParcel validReply;
        EXPECT_TRUE(validData.WriteString("wlan0"));
        EXPECT_TRUE(validData.WriteInt32(0));
        int32_t ret = notifyStub_->CmdSetIpv6PrivacyExtensions(validData, validReply);
        EXPECT_EQ(ret, ERR_NONE);
    }
    {
        MessageParcel validData;
        MessageParcel validReply;
        EXPECT_TRUE(validData.WriteString("wlan0"));
        EXPECT_TRUE(validData.WriteInt32(0));
        EXPECT_TRUE(validData.WriteBool(false));
        int32_t ret = notifyStub_->CmdSetIpv6Enable(validData, validReply);
        EXPECT_EQ(ret, ERR_NONE);
    }
    {
        MessageParcel validData;
        MessageParcel validReply;
        EXPECT_TRUE(validData.WriteString("wlan0"));
        EXPECT_TRUE(validData.WriteInt32(0));
        int32_t ret = notifyStub_->CmdSetIpv6AutoConf(validData, validReply);
        EXPECT_EQ(ret, ERR_NONE);
    }
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetNetworkAccessPolicy001, TestSize.Level1)
{
    uint32_t uid = 0;
    NetworkAccessPolicy netAccessPolicy;
    netAccessPolicy.wifiAllow = false;
    netAccessPolicy.cellularAllow = false;
    bool reconfirmFlag = true;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(uid));
    EXPECT_TRUE(data.WriteUint8(netAccessPolicy.wifiAllow));
    EXPECT_TRUE(data.WriteUint8(netAccessPolicy.cellularAllow));
    EXPECT_TRUE(data.WriteBool(reconfirmFlag));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetNetworkAccessPolicy(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDeleteNetworkAccessPolicy001, TestSize.Level1)
{
    uint32_t uid = 0;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint32(uid));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdDelNetworkAccessPolicy(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNotifyNetBearerTypeChange001, TestSize.Level1)
{
    std::set<NetManagerStandard::NetBearType> bearerTypes;
    bearerTypes.clear();
    bearerTypes.insert(NetManagerStandard::NetBearType::BEARER_CELLULAR);
    MessageParcel data;

    uint32_t size = static_cast<uint32_t>(bearerTypes.size());
    EXPECT_TRUE(data.WriteUint32(size));

    for (auto bearerType : bearerTypes) {
        EXPECT_TRUE(data.WriteUint32(static_cast<uint32_t>(bearerType)));
    }

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNotifyNetBearerTypeChange(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdCreateVnic001, TestSize.Level1)
{
    MessageParcel data;
    uint16_t mtu = 1500;
    std::string tunAddr = "192.168.1.100";
    int32_t prefix = 24;
    std::set<int32_t> uids;

    EXPECT_TRUE(data.WriteUint16(mtu));
    EXPECT_TRUE(data.WriteString(tunAddr));
    EXPECT_TRUE(data.WriteInt32(prefix));
    EXPECT_TRUE(data.WriteInt32(uids.size()));

    for (const auto &uid: uids) {
        EXPECT_TRUE(data.WriteInt32(uid));
    }

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdCreateVnic(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDestroyVnic001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdDestroyVnic(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdCloseSocketsUid001, TestSize.Level1)
{
    MessageParcel data;
    std::string ipAddr = "192.168.1.100";
    uint32_t netId = 24;

    EXPECT_TRUE(data.WriteString(ipAddr));
    EXPECT_TRUE(data.WriteUint32(netId));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdCloseSocketsUid(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, SetBrokerUidAccessPolicyMapTest001, TestSize.Level1)
{
    MessageParcel data;
    std::unordered_map<uint32_t, uint32_t> params;
    params.emplace(TEST_UID_U32, TEST_UID_U32);

    uint32_t count = static_cast<uint32_t>(params.size());
    EXPECT_TRUE(data.WriteUint32(count));
    for (auto iter = params.begin(); iter != params.end(); iter++) {
        EXPECT_TRUE(data.WriteUint32(iter->first));
        EXPECT_TRUE(data.WriteUint32(iter->second));
    }

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetBrokerUidAccessPolicyMap(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, DelBrokerUidAccessPolicyMapTest001, TestSize.Level1)
{
    MessageParcel data;
    EXPECT_TRUE(data.WriteUint32(TEST_UID_U32));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdDelBrokerUidAccessPolicyMap(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

#ifdef FEATURE_WEARABLE_DISTRIBUTED_NET_ENABLE
HWTEST_F(NetsysNativeServiceStubTest, CmdEnableWearableDistributedNetForward, TestSize.Level1)
{
    uint32_t type = 0;
    uint32_t uId = 2020;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteInt32(type));
    EXPECT_TRUE(data.WriteInt32(uId));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdEnableWearableDistributedNetForward(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDisableWearableDistributedNetForward, TestSize.Level1)
{
    uint32_t type = 0;
    uint32_t uId = 2020;
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteInt32(type));
    EXPECT_TRUE(data.WriteInt32(uId));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdDisableWearableDistributedNetForward(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}
#endif

HWTEST_F(NetsysNativeServiceStubTest, CmdSetNetStatusMapTest001, TestSize.Level1)
{
    uint8_t type = 0;
    uint8_t value = 0;
    MessageParcel data1;
    if (!data1.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor())) {
        return;
    }
    if (!data1.WriteUint8(type)) {
        return;
    }
    if (!data1.WriteUint8(value)) {
        return;
    }

    MessageParcel reply1;
    int32_t ret1 = notifyStub_->CmdSetNetStatusMap(data1, reply1);
    EXPECT_EQ(ret1, ERR_NONE);

    MessageParcel data2;
    uint32_t type2 = 1028;
    if (!data2.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor())) {
        return;
    }
    if (!data2.WriteUint32(type2)) {
        return;
    }
    if (!data2.WriteUint8(value)) {
        return;
    }

    MessageParcel reply2;
    int32_t ret2 = notifyStub_->CmdSetNetStatusMap(data2, reply2);
    EXPECT_NE(ret2, ERR_FLATTEN_OBJECT);

    MessageParcel data3;
    uint32_t value2 = 1028;
    if (!data3.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor())) {
        return;
    }
    if (!data3.WriteUint32(type)) {
        return;
    }
    if (!data3.WriteUint8(value2)) {
        return;
    }

    MessageParcel reply3;
    int32_t ret3 = notifyStub_->CmdSetNetStatusMap(data3, reply3);
}

HWTEST_F(NetsysNativeServiceStubTest, FlushDnsCache001, TestSize.Level1)
{
    uint16_t netId = 1001;
    MessageParcel data;
    EXPECT_TRUE(data.WriteUint16(netId));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdFlushDnsCache(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDeleteIncreaseTrafficMap001, TestSize.Level1)
{
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint64(0));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdDeleteIncreaseTrafficMap(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    MessageParcel data2;
    EXPECT_TRUE(data2.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data2.WriteUint8(0));
    MessageParcel reply2;
    int32_t ret2 = notifyStub_->CmdDeleteIncreaseTrafficMap(data2, reply2);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdClearSimStatsBpfMap001, TestSize.Level1)
{
    MessageParcel data;
    EXPECT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    EXPECT_TRUE(data.WriteUint64(0));
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdClearSimStatsBpfMap(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, SetInternetAccessByIpForWifiShare001, TestSize.Level1)
{
    std::string iptest = "1.1.1.1";
    uint8_t family = 2;
    bool access = true;
    std::string ifname = "test";

    MessageParcel data;
    EXPECT_TRUE(data.WriteString(iptest));
    EXPECT_TRUE(data.WriteUint8(family));
    EXPECT_TRUE(data.WriteBool(access));
    EXPECT_TRUE(data.WriteString(ifname));

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetInternetAccessByIpForWifiShare(data, reply);
    EXPECT_EQ(ret, ERR_NONE);

    MessageParcel errData;
    ret = notifyStub_->CmdSetInternetAccessByIpForWifiShare(errData, reply);
    EXPECT_EQ(ret, 3);

    errData.WriteString(iptest);
    ret = notifyStub_->CmdSetInternetAccessByIpForWifiShare(errData, reply);
    EXPECT_EQ(ret, 3);

    errData.WriteUint8(family);
    ret = notifyStub_->CmdSetInternetAccessByIpForWifiShare(errData, reply);
    EXPECT_EQ(ret, 3);

    errData.WriteBool(access);
    ret = notifyStub_->CmdSetInternetAccessByIpForWifiShare(errData, reply);
    EXPECT_EQ(ret, 3);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetIpNeighTable001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetIpNeighTable(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdCreateVlan001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdCreateVlan(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdDestroyVlan001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdDestroyVlan(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdAddVlanIp001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdAddVlanIp(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetConnectOwnerUid001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetConnectOwnerUid(data, reply);
    EXPECT_EQ(ret, IPC_STUB_ERR);

    data.WriteInt32(IPPROTO_TCP);
    data.WriteUint32(static_cast<uint32_t>(NetConnInfo::Family::IPv4));
    data.WriteString("192.168.1.100");
    data.WriteUint16(1111);
    data.WriteString("192.168.1.200");
    data.WriteUint16(2222);
    ret = notifyStub_->CmdGetConnectOwnerUid(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdGetSystemNetPortStatesTest001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdGetSystemNetPortStates(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetIpv6UidBlackList001, TestSize.Level1)
{
    uint32_t uid = 20000138;
    std::vector<int32_t> netIds = {1, 2, 3};

    MessageParcel data;
    ASSERT_NE(data.WriteInt32(netIds.size()), false);

    for (const int32_t& iter : netIds) {
        if (!data.WriteInt32(iter)) {
            return;
        }
    }

    if (!data.WriteInt32(uid)) {
        return;
    }

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetIpv6UidBlackList(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetIpv6UidBlackList002, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetIpv6UidBlackList(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetIpv6UidBlackList003, TestSize.Level1)
{
    std::vector<int32_t> netIds = {1, 2, 3};

    MessageParcel data;
    ASSERT_NE(data.WriteInt32(netIds.size()), false);

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetIpv6UidBlackList(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetIpv6UidBlackList004, TestSize.Level1)
{
    uint32_t uid = 20000138;
    std::vector<int32_t> netIds = {0, 1, 2, 3};

    MessageParcel data;
    ASSERT_NE(data.WriteInt32(netIds.size()), false);

    for (const int32_t& iter : netIds) {
        if (!data.WriteInt32(iter)) {
            return;
        }
    }

    if (!data.WriteInt32(uid)) {
        return;
    }

    MessageParcel reply;
    int32_t ret = notifyStub_->CmdSetIpv6UidBlackList(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetDpaCellularSharingTraffic001, TestSize.Level1)
{
    uint32_t srcIndex = 1;
    uint32_t dstIndex = 2;
    uint32_t pkts = 1234;
    uint32_t bytes = 5678;

    MessageParcel data;
    MessageParcel reply;

    if (!data.WriteUint32(srcIndex)) {
        return;
    }
    if (!data.WriteUint32(dstIndex)) {
        return;
    }
    if (!data.WriteUint32(pkts)) {
        return;
    }
    if (!data.WriteUint32(bytes)) {
        return;
    }

    int32_t ret = notifyStub_->CmdSetDpaCellularSharingTraffic(data, reply);
    EXPECT_EQ(ret, ERR_NONE);
}

#ifdef FEATURE_NET_FIREWALL_ENABLE
HWTEST_F(NetsysNativeServiceStubTest, CmdNfqOpen001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNfqOpen(data, reply);
    DTEST_LOG << "CmdNfqOpen001" << ret << std::endl;
    EXPECT_TRUE(ret == ERR_FLATTEN_OBJECT || ret == ERR_NONE);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNfqCloseInvalid001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNfqClose(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNfqBindPfInvalid001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNfqBindPf(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNfqUnbindPfInvalid001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNfqUnbindPf(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNfqQueueCreateInvalid001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNfqQueueCreate(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNfqQueueDestroyInvalid001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNfqQueueDestroy(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNfqQueueSetModeInvalid001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNfqQueueSetMode(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNfqQueueSetMaxLenInvalid001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNfqQueueSetMaxLen(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNfqQueueSetFlagInvalid001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNfqQueueSetFlag(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdNfqPktVerdictMarkInvalid001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    int32_t ret = notifyStub_->CmdNfqPktVerdictMark(data, reply);
    EXPECT_EQ(ret, ERR_FLATTEN_OBJECT);
}
#endif

namespace {
class WaterMarkRecordingStub : public TestNetsysNativeServiceStub {
public:
    int32_t SetNetworkWaterMark(int32_t mark) override
    {
        ++calls;
        lastMark = mark;
        return result;
    }

    uint32_t calls = 0;
    int32_t lastMark = -1;
    int32_t result = NetManagerStandard::NETMANAGER_SUCCESS;
};

class PrivateDnsRecordingStub : public TestNetsysNativeServiceStub {
public:
    int32_t SetPrivateDnsConfig(int32_t mode, const std::string &hostName) override
    {
        ++calls;
        lastMode = mode;
        lastName = hostName;
        return result;
    }

    uint32_t calls = 0;
    int32_t lastMode = -1;
    std::string lastName;
    int32_t result = NetManagerStandard::NETMANAGER_SUCCESS;
};
} // namespace

class NetsysWaterMarkStubTest : public testing::Test {
public:
    void SetUp() override
    {
        NetManagerStandard::SetMockNetSysInternalPermissionResult(true);
    }

    void TearDown() override
    {
        NetManagerStandard::SetMockNetSysInternalPermissionResult(true);
    }

    WaterMarkRecordingStub stub;
};

HWTEST_F(NetsysWaterMarkStubTest, CmdReadMarkFailed, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    EXPECT_EQ(stub.CmdSetNetworkWaterMark(data, reply), NetManagerStandard::NETMANAGER_ERR_READ_DATA_FAIL);
    EXPECT_EQ(stub.calls, 0u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetPrivateDnsConfigTruncatedMode001, TestSize.Level1)
{
    PrivateDnsRecordingStub stub;
    MessageParcel data;
    MessageParcel reply;
    EXPECT_EQ(stub.CmdSetPrivateDnsConfig(data, reply), ERR_FLATTEN_OBJECT);
    EXPECT_EQ(stub.calls, 0u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

HWTEST_F(NetsysWaterMarkStubTest, CmdNetSysInternalPermissionDenied, TestSize.Level1)
{
    // The handler re-checks the netsys internal permission, so a caller that passed the uid gate
    // but lacks the permission must be rejected before the service is touched.
    NetManagerStandard::SetMockNetSysInternalPermissionResult(false);
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(3));
    EXPECT_EQ(stub.CmdSetNetworkWaterMark(data, reply), NetManagerStandard::NETMANAGER_ERR_PERMISSION_DENIED);
    EXPECT_EQ(stub.calls, 0u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetPrivateDnsConfigTruncatedHost001, TestSize.Level1)
{
    PrivateDnsRecordingStub stub;
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(NetManagerStandard::PRIVATE_DNS_MODE_STRICT));
    EXPECT_EQ(stub.CmdSetPrivateDnsConfig(data, reply), ERR_FLATTEN_OBJECT);
    EXPECT_EQ(stub.calls, 0u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

HWTEST_F(NetsysWaterMarkStubTest, CmdSuccess, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(3));
    EXPECT_EQ(stub.CmdSetNetworkWaterMark(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(stub.calls, 1u);
    EXPECT_EQ(stub.lastMark, 3);
    int32_t result = -1;
    ASSERT_TRUE(reply.ReadInt32(result));
    EXPECT_EQ(result, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysWaterMarkStubTest, CmdServiceErrorInReply, TestSize.Level1)
{
    stub.result = NetManagerStandard::NETMANAGER_ERR_INTERNAL;
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(8));
    EXPECT_EQ(stub.CmdSetNetworkWaterMark(data, reply), NetManagerStandard::NETMANAGER_ERR_INTERNAL);
    int32_t result = 0;
    ASSERT_TRUE(reply.ReadInt32(result));
    EXPECT_EQ(result, NetManagerStandard::NETMANAGER_ERR_INTERNAL);
    EXPECT_EQ(stub.lastMark, 8);
}

HWTEST_F(NetsysWaterMarkStubTest, CmdReplyAllocationFailure, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(0));
    ASSERT_TRUE(reply.SetAllocator(new DnsFamilyFailingAllocator()));
    EXPECT_EQ(stub.CmdSetNetworkWaterMark(data, reply), NetManagerStandard::NETMANAGER_ERR_WRITE_REPLY_FAIL);
    EXPECT_EQ(stub.calls, 1u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

HWTEST_F(NetsysWaterMarkStubTest, CmdPermissionDeniedByUid, TestSize.Level1)
{
    stub.uids_.clear();
    MessageParcel data;
    MessageParcel reply;
    MessageOption option;
    auto ret = stub.OnRemoteRequest(
        static_cast<uint32_t>(NetsysInterfaceCode::NETSYS_SET_NETWORK_WATER_MARK), data, reply, option);
    EXPECT_NE(ret, ERR_NONE);
    int32_t result = 0;
    ASSERT_TRUE(reply.ReadInt32(result));
    EXPECT_EQ(result, NetManagerStandard::NETMANAGER_ERR_PERMISSION_DENIED);
    EXPECT_EQ(stub.calls, 0u);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetNetworkWaterMarkDispatchTest001, TestSize.Level1)
{
    // Verifies the new command is registered in opToInterfaceMap_ and reaches the handler.
    MessageParcel data;
    MessageParcel reply;
    MessageOption option;
    ASSERT_TRUE(data.WriteInterfaceToken(NetsysNativeServiceStub::GetDescriptor()));
    ASSERT_TRUE(data.WriteInt32(3));
    auto ret = notifyStub_->OnRemoteRequest(
        static_cast<uint32_t>(NetsysInterfaceCode::NETSYS_SET_NETWORK_WATER_MARK), data, reply, option);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
    int32_t result = -1;
    ASSERT_TRUE(reply.ReadInt32(result));
    EXPECT_EQ(result, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceStubTest, CmdSetPrivateDnsConfigSuccess001, TestSize.Level1)
{
    PrivateDnsRecordingStub stub;
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(NetManagerStandard::PRIVATE_DNS_MODE_STRICT));
    ASSERT_TRUE(data.WriteString("dot.pub"));
    EXPECT_EQ(stub.CmdSetPrivateDnsConfig(data, reply), ERR_NONE);
    int32_t result = -1;
    ASSERT_TRUE(reply.ReadInt32(result));
    EXPECT_EQ(result, NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(stub.calls, 1u);
    EXPECT_EQ(stub.lastMode, NetManagerStandard::PRIVATE_DNS_MODE_STRICT);
    EXPECT_EQ(stub.lastName, "dot.pub");
}
} // namespace NetsysNative
} // namespace OHOS
