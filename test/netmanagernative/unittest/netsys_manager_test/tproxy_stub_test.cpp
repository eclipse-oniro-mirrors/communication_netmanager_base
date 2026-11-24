/*
 * Copyright (c) 2026 Huawei Device Co., Ltd.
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

/**
 * @file tproxy_stub_test.cpp
 * @brief UDP TPROXY stub 层 CmdTproxySocketOpen / CmdTproxySocketClose 单元测试
 *
 * 覆盖范围（netsys_native_service_stub.cpp 增量行）：
 *   CmdTproxySocketOpen  ~14 个分支：Read 参数校验、三段 Reply 写入各段的
 *     返回路径（含 fd 泄漏防护与 TproxySocketClose 回滚）、Invalid fd 路径；
 *   CmdTproxySocketClose  4 个分支：Read 校验、WriteInt32 失败、成功路径；
 *   InitTproxyInterfaceMap 注册路径。
 *
 * 说明：此文件放在 netsys_native_manager_netsys_native_service_test target 中，
 * 确保 CI 增量覆盖率 LCOV diff 报告能命中 Tproxy Cmd 函数体。
 */

#include <cerrno>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/socket.h>
#include <unistd.h>

#ifdef GTEST_API_
#define private public
#define protected public
#endif

#include "common_mock_netmanager_permission.h"
#include "i_netsys_service.h"
#include "net_manager_constants.h"
#include "netsys_native_service_stub.h"
#include "mock_netsys_native_service_stub.h"

namespace OHOS {
namespace NetsysNative {
namespace {
using namespace testing::ext;

constexpr uint16_t TPROXY_STUB_PORT = 60123;
constexpr int32_t TPROXY_STUB_ID = 9;

/* All reply writes fail — DnsFamilyFailingAllocator 语义。 */
class ReplyFailingAllocator : public Allocator {
public:
    void *Alloc(size_t size) override
    {
        (void)size;
        return nullptr;
    }
    void *Realloc(void *data, size_t size) override
    {
        (void)data;
        (void)size;
        return nullptr;
    }
    void Dealloc(void *data) override
    {
        (void)data;
    }
};

/* Records TPROXY calls and lets each case drive the success/failure branches of the cmd. */
class TproxyRecordingStub : public TestNetsysNativeServiceStub {
public:
    int32_t TproxySocketOpen(uint16_t port, uint8_t family, int32_t &tproxyId, int32_t &fd) override
    {
        ++openCalls;
        lastPort = port;
        lastFamily = family;
        tproxyId = openTproxyId;
        fd = openFd;
        return openRet;
    }

    int32_t TproxySocketClose(int32_t tproxyId) override
    {
        ++closeCalls;
        lastCloseId = tproxyId;
        return closeRet;
    }

    int32_t TproxySocketCloseAll() override
    {
        ++closeAllCalls;
        return closeAllRet;
    }

    uint32_t openCalls = 0;
    uint32_t closeCalls = 0;
    uint32_t closeAllCalls = 0;
    uint16_t lastPort = 0;
    uint8_t lastFamily = 0;
    int32_t openTproxyId = TPROXY_STUB_ID;
    int32_t openFd = -1;
    int32_t openRet = NetManagerStandard::NETMANAGER_SUCCESS;
    int32_t closeRet = NetManagerStandard::NETMANAGER_SUCCESS;
    int32_t closeAllRet = NetManagerStandard::NETMANAGER_SUCCESS;
    int32_t lastCloseId = 0;
};
} // namespace

class NetsysTproxyStubTest : public testing::Test {
public:
    void SetUp() override
    {
        NetManagerStandard::SetMockNetSysInternalPermissionResult(true);
    }

    void TearDown() override
    {
        NetManagerStandard::SetMockNetSysInternalPermissionResult(true);
    }

    TproxyRecordingStub stub;
};

/**
 * @tc.name: CmdTproxySocketOpen001
 * @tc.desc: Missing port/family is rejected before the service is called.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketOpen001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    EXPECT_EQ(stub.CmdTproxySocketOpen(data, reply), ERR_FLATTEN_OBJECT);
    EXPECT_EQ(stub.openCalls, 0u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

/**
 * @tc.name: CmdTproxySocketOpen002
 * @tc.desc: Service failure is written back while the command itself succeeds.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketOpen002, TestSize.Level1)
{
    stub.openRet = NetManagerStandard::NETMANAGER_ERR_TPROXY_SOCKET_CREATE;
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteUint16(TPROXY_STUB_PORT));
    ASSERT_TRUE(data.WriteUint8(AF_INET));

    EXPECT_EQ(stub.CmdTproxySocketOpen(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(stub.openCalls, 1u);
    EXPECT_EQ(stub.lastPort, TPROXY_STUB_PORT);
    EXPECT_EQ(stub.lastFamily, AF_INET);
    int32_t ret = 0;
    ASSERT_TRUE(reply.ReadInt32(ret));
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_TPROXY_SOCKET_CREATE);
}

/**
 * @tc.name: CmdTproxySocketOpen003
 * @tc.desc: Success writes ret/id/fd back and hands the fd to the caller.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketOpen003, TestSize.Level1)
{
    stub.openFd = open("/dev/null", O_RDONLY);
    ASSERT_GE(stub.openFd, 0);
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteUint16(TPROXY_STUB_PORT));
    ASSERT_TRUE(data.WriteUint8(AF_INET6));

    EXPECT_EQ(stub.CmdTproxySocketOpen(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
    int32_t ret = 0;
    int32_t tproxyId = 0;
    ASSERT_TRUE(reply.ReadInt32(ret));
    ASSERT_TRUE(reply.ReadInt32(tproxyId));
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(tproxyId, TPROXY_STUB_ID);
    int32_t fd = reply.ReadFileDescriptor();
    ASSERT_GE(fd, 0);
    // CmdTproxySocketOpen 已关闭 stub.openFd，此处只关闭从 reply 读出的 fd 副本。
    EXPECT_EQ(close(fd), 0);
}

/**
 * @tc.name: CmdTproxySocketOpen004
 * @tc.desc: Reply write failure releases the fd and rolls back the created socket.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketOpen004, TestSize.Level1)
{
    stub.openFd = open("/dev/null", O_RDONLY);
    ASSERT_GE(stub.openFd, 0);
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteUint16(TPROXY_STUB_PORT));
    ASSERT_TRUE(data.WriteUint8(AF_INET));
    // Parcel takes ownership; reply writes fail deterministically on the very first WriteInt32(ret).
    ASSERT_TRUE(reply.SetAllocator(new ReplyFailingAllocator()));

    EXPECT_EQ(stub.CmdTproxySocketOpen(data, reply), ERR_FLATTEN_OBJECT);
    EXPECT_EQ(stub.openCalls, 1u);
    // fd >= 0 → close(fd) is called; ret == SUCCESS → TproxySocketClose rolls back.
    EXPECT_EQ(stub.closeCalls, 1u);
    EXPECT_EQ(stub.lastCloseId, TPROXY_STUB_ID);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

/**
 * @tc.name: CmdTproxySocketOpen005
 * @tc.desc: Invalid fd can not be transferred; the socket is rolled back and flatten error returned.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketOpen005, TestSize.Level1)
{
    stub.openFd = -1;
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteUint16(TPROXY_STUB_PORT));
    ASSERT_TRUE(data.WriteUint8(AF_INET));

    EXPECT_EQ(stub.CmdTproxySocketOpen(data, reply), ERR_FLATTEN_OBJECT);
    EXPECT_EQ(stub.openCalls, 1u);
    EXPECT_EQ(stub.closeCalls, 1u);
    EXPECT_EQ(stub.lastCloseId, TPROXY_STUB_ID);
}

/**
 * @tc.name: CmdTproxySocketOpen006
 * @tc.desc: WriteInt32(ret) fails when the socket fd is invalid and the service
 *           returned an error.  Covers the two sub-branches where fd<0 skips
 *           close(fd) and ret!=SUCCESS skips TproxySocketClose rollback.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketOpen006, TestSize.Level1)
{
    stub.openFd = -1;
    stub.openRet = NetManagerStandard::NETMANAGER_ERR_TPROXY_SOCKET_CREATE;
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteUint16(TPROXY_STUB_PORT));
    ASSERT_TRUE(data.WriteUint8(AF_INET));
    ASSERT_TRUE(reply.SetAllocator(new ReplyFailingAllocator()));

    EXPECT_EQ(stub.CmdTproxySocketOpen(data, reply), ERR_FLATTEN_OBJECT);
    EXPECT_EQ(stub.openCalls, 1u);
    // fd < 0 → close(fd) is skipped; ret != SUCCESS → TproxySocketClose is skipped.
    EXPECT_EQ(stub.closeCalls, 0u);
}

/**
 * @tc.name: CmdTproxySocketClose001
 * @tc.desc: Missing tproxyId is rejected before the service is called.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketClose001, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    EXPECT_EQ(stub.CmdTproxySocketClose(data, reply), ERR_FLATTEN_OBJECT);
    EXPECT_EQ(stub.closeCalls, 0u);
}

/**
 * @tc.name: CmdTproxySocketClose002
 * @tc.desc: Close result is written back to the caller.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketClose002, TestSize.Level1)
{
    stub.closeRet = -ENOENT;
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(TPROXY_STUB_ID));

    EXPECT_EQ(stub.CmdTproxySocketClose(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(stub.closeCalls, 1u);
    EXPECT_EQ(stub.lastCloseId, TPROXY_STUB_ID);
    int32_t ret = 0;
    ASSERT_TRUE(reply.ReadInt32(ret));
    EXPECT_EQ(ret, -ENOENT);
}

/**
 * @tc.name: CmdTproxySocketClose003
 * @tc.desc: Reply write failure is reported as a flatten failure.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketClose003, TestSize.Level1)
{
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(TPROXY_STUB_ID));
    ASSERT_TRUE(reply.SetAllocator(new ReplyFailingAllocator()));

    EXPECT_EQ(stub.CmdTproxySocketClose(data, reply), ERR_FLATTEN_OBJECT);
    EXPECT_EQ(stub.closeCalls, 1u);
}

HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketCloseAll001, TestSize.Level1)
{
    stub.closeAllRet = -ENOENT;
    MessageParcel data;
    MessageParcel reply;

    EXPECT_EQ(stub.CmdTproxySocketCloseAll(data, reply), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(stub.closeAllCalls, 1u);
    int32_t ret = 0;
    ASSERT_TRUE(reply.ReadInt32(ret));
    EXPECT_EQ(ret, -ENOENT);
}

HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketCloseAllPermissionDenied, TestSize.Level1)
{
    NetManagerStandard::SetMockNetSysInternalPermissionResult(false);
    MessageParcel data;
    MessageParcel reply;

    EXPECT_EQ(stub.CmdTproxySocketCloseAll(data, reply), NetManagerStandard::NETMANAGER_ERR_PERMISSION_DENIED);
    EXPECT_EQ(stub.closeAllCalls, 0u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

/**
 * @tc.name: CmdTproxySocketOpenPermissionDenied
 * @tc.desc: Caller without NETSYS_INTERNAL permission is rejected before the service is called.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketOpenPermissionDenied, TestSize.Level1)
{
    NetManagerStandard::SetMockNetSysInternalPermissionResult(false);
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteUint16(TPROXY_STUB_PORT));
    ASSERT_TRUE(data.WriteUint8(AF_INET));

    EXPECT_EQ(stub.CmdTproxySocketOpen(data, reply), NetManagerStandard::NETMANAGER_ERR_PERMISSION_DENIED);
    EXPECT_EQ(stub.openCalls, 0u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

/**
 * @tc.name: CmdTproxySocketClosePermissionDenied
 * @tc.desc: Caller without NETSYS_INTERNAL permission can not close others' listening socket.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysTproxyStubTest, CmdTproxySocketClosePermissionDenied, TestSize.Level1)
{
    NetManagerStandard::SetMockNetSysInternalPermissionResult(false);
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(TPROXY_STUB_ID));

    EXPECT_EQ(stub.CmdTproxySocketClose(data, reply), NetManagerStandard::NETMANAGER_ERR_PERMISSION_DENIED);
    EXPECT_EQ(stub.closeCalls, 0u);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}
} // namespace NetsysNative
} // namespace OHOS
