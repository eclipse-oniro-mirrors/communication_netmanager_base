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
 * @file tproxy_socket_manager_test.cpp
 * @brief UDP TPROXY 透明监听 socket 资源管理单元测试（udp.md §7.1 系统侧用例）
 *
 * 覆盖范围：
 *   - 参数校验：非法 address family、port==0 的拒绝分支；
 *   - 资源表：RegisterSocketLocked 的 id 自增与表项内容、Close 幂等；
 *   - bind：v4/v6 成功、EADDRINUSE→TPROXY_PORT_BIND、非法 fd→SOCKET_CREATE；
 *   - socket 创建：非法 family 失败、有/无 CAP_NET_ADMIN 两种环境的返回值；
 *   - Open/Close 全链路：成功时 fd/id/表项一致，Close 后表项释放。
 *
 * 说明：创建透明 socket 的 TRANSPARENT/ORIGDSTADDR 选项需 CAP_NET_ADMIN，
 * 普通单测进程可能不具备，故对成功路径做「有权限则校验完整语义、无权限则
 * 校验失败码」的分支容忍断言；不依赖权限的分支（参数校验、资源表、bind
 * 冲突、幂等关闭）为强断言，保证覆盖率稳定。
 */

#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

// 白盒测试：tproxy_socket_manager.h 中 TproxySocketManager 已声明
// friend class TproxySocketManagerTest;，fixture 经 GetTproxyTable() helper 访问
// 私有资源表 tproxyTable_，TEST_F 派生用例类走 fixture 的公共 helper 间接访问。
#include "tproxy_socket_manager.h"

#include "ipc_skeleton.h"
#include "net_manager_constants.h"

namespace OHOS {
namespace NetManagerStandard {
using namespace testing::ext;

namespace {
constexpr uint16_t TEST_PORT = 39000;
constexpr uint16_t TEST_PORT_V6 = 39001;
constexpr int32_t INVALID_TPROXY_ID = 999999;
constexpr int32_t INVALID_FD = -1;
constexpr uint8_t INVALID_FAMILY = 99;

/* 当前线程的调用方 uid（非 binder 线程返回进程 uid），与生产 Close 归属校验口径一致 */
uid_t CallingUid()
{
    return IPCSkeleton::GetCallingUid();
}

/* 取内核实际分配的端口（bind 0 后），失败返回 0 */
uint16_t GetBoundPort(int32_t fd, bool isV6)
{
    if (isV6) {
        struct sockaddr_in6 addr6 = {};
        socklen_t len = sizeof(addr6);
        if (getsockname(fd, reinterpret_cast<struct sockaddr *>(&addr6), &len) != 0) {
            return 0;
        }
        return ntohs(addr6.sin6_port);
    }
    struct sockaddr_in addr = {};
    socklen_t len = sizeof(addr);
    if (getsockname(fd, reinterpret_cast<struct sockaddr *>(&addr), &len) != 0) {
        return 0;
    }
    return ntohs(addr.sin_port);
}

bool IsTproxySupportDenied(int32_t ret)
{
    return ret == NETMANAGER_ERR_TPROXY_SOCKET_CREATE;
}

/* 用例内 fd 的 RAII 守卫：ASSERT 提前返回时同样会释放，避免失败路径泄漏 fd */
class ScopedFd {
public:
    explicit ScopedFd(int32_t fd = -1) : fd_(fd) {}

    ~ScopedFd()
    {
        if (fd_ >= 0) {
            close(fd_);
        }
    }

    ScopedFd(const ScopedFd &) = delete;
    ScopedFd &operator=(const ScopedFd &) = delete;

    int32_t Get() const
    {
        return fd_;
    }

    /* 交出所有权（如登记到资源表），守卫不再负责关闭 */
    int32_t Release()
    {
        int32_t fd = fd_;
        fd_ = -1;
        return fd;
    }

private:
    int32_t fd_;
};
} // namespace

class TproxySocketManagerTest : public testing::Test {
public:
    static void SetUpTestCase() {}

    static void TearDownTestCase() {}

    /* 白盒访问私有资源表：本类为 TproxySocketManager 的 friend，用例经此入口读取 */
    static std::map<int32_t, TproxySocketInfo> &GetTproxyTable()
    {
        return TproxySocketManager::GetInstance().tproxyTable_;
    }

    static int32_t GetNextTproxyId()
    {
        return TproxySocketManager::GetInstance().nextTproxyId_;
    }

    static size_t GetMaxTotal()
    {
        return TproxySocketManager::MAX_TPROXY_SOCKET_NUM;
    }

    static size_t GetMaxPerUid()
    {
        return TproxySocketManager::MAX_TPROXY_SOCKET_NUM_PER_UID;
    }

    static void SetNextTproxyId(int32_t id)
    {
        TproxySocketManager::GetInstance().nextTproxyId_ = id;
    }

    void SetUp() override
    {
        ResetTable();
    }

    void TearDown() override
    {
        ResetTable();
    }

    /* 清空单例资源表并关闭残留 fd，避免用例间互相污染与 fd 泄漏 */
    static void ResetTable()
    {
        for (auto &entry : GetTproxyTable()) {
            if (entry.second.fd >= 0) {
                close(entry.second.fd);
            }
        }
        GetTproxyTable().clear();
    }
};

/**
 * @tc.name: TproxySocketOpen001
 * @tc.desc: 非法 family（AF_UNSPEC）直接拒绝，不创建 socket、不写资源表
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketOpen001, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t tproxyId = -1;
    int32_t fd = -1;
    EXPECT_EQ(mgr.TproxySocketOpen(TEST_PORT, AF_UNSPEC, tproxyId, fd),
        NETMANAGER_ERR_INVALID_PARAMETER);
    EXPECT_EQ(tproxyId, -1);
    EXPECT_EQ(fd, -1);
    EXPECT_TRUE(GetTproxyTable().empty());
}

/**
 * @tc.name: TproxySocketOpen002
 * @tc.desc: 非法 family（越界值）直接拒绝
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketOpen002, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t tproxyId = -1;
    int32_t fd = -1;
    EXPECT_EQ(mgr.TproxySocketOpen(TEST_PORT, INVALID_FAMILY, tproxyId, fd),
        NETMANAGER_ERR_INVALID_PARAMETER);
    EXPECT_TRUE(GetTproxyTable().empty());
}

/**
 * @tc.name: TproxySocketOpen003
 * @tc.desc: port==0 拒绝（端口必须由 ext 分配器给出，不走内核自动分配）
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketOpen003, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t tproxyId = -1;
    int32_t fd = -1;
    EXPECT_EQ(mgr.TproxySocketOpen(0, AF_INET, tproxyId, fd),
        NETMANAGER_ERR_INVALID_PARAMETER);
    EXPECT_TRUE(GetTproxyTable().empty());
}

/**
 * @tc.name: TproxySocketOpen004
 * @tc.desc: family 与 port 同时非法时，族校验优先且不崩溃
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketOpen004, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t tproxyId = -1;
    int32_t fd = -1;
    EXPECT_EQ(mgr.TproxySocketOpen(0, AF_UNSPEC, tproxyId, fd),
        NETMANAGER_ERR_INVALID_PARAMETER);
    EXPECT_TRUE(GetTproxyTable().empty());
}

/**
 * @tc.name: TproxySocketOpen005
 * @tc.desc: v4 合法参数：有 CAP_NET_ADMIN 时 fd/id/表项一致，无权限时返回 SOCKET_CREATE
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketOpen005, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t tproxyId = -1;
    int32_t fd = -1;
    int32_t ret = mgr.TproxySocketOpen(TEST_PORT, AF_INET, tproxyId, fd);
    ScopedFd fdGuard(fd);
    if (IsTproxySupportDenied(ret)) {
        GTEST_SKIP() << "Tproxy not supported due to permission";
    }
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_GT(tproxyId, 0);
    EXPECT_GE(fd, 0);
    ASSERT_EQ(GetTproxyTable().count(tproxyId), 1UL);
    EXPECT_EQ(GetTproxyTable()[tproxyId].fd >= 0, true);
    EXPECT_EQ(GetTproxyTable()[tproxyId].port, TEST_PORT);
    EXPECT_EQ(GetTproxyTable()[tproxyId].family, AF_INET);
    EXPECT_EQ(GetTproxyTable()[tproxyId].uid, CallingUid());
    EXPECT_NE(fd, GetTproxyTable()[tproxyId].fd);  // 交给调用方的是 dup 副本

    EXPECT_EQ(mgr.TproxySocketClose(tproxyId), NETMANAGER_SUCCESS);
    EXPECT_TRUE(GetTproxyTable().empty());
}

/**
 * @tc.name: TproxySocketOpen006
 * @tc.desc: v6 合法参数：按族单建，family 记录为 AF_INET6
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketOpen006, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t tproxyId = -1;
    int32_t fd = -1;
    int32_t ret = mgr.TproxySocketOpen(TEST_PORT_V6, AF_INET6, tproxyId, fd);
    ScopedFd fdGuard(fd);
    if (IsTproxySupportDenied(ret)) {
        GTEST_SKIP() << "Tproxy not supported due to permission";
    }
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    EXPECT_GT(tproxyId, 0);
    EXPECT_GE(fd, 0);
    ASSERT_EQ(GetTproxyTable().count(tproxyId), 1UL);
    EXPECT_EQ(GetTproxyTable()[tproxyId].family, AF_INET6);
    EXPECT_EQ(GetTproxyTable()[tproxyId].port, TEST_PORT_V6);
    EXPECT_EQ(GetTproxyTable()[tproxyId].uid, CallingUid());

    EXPECT_EQ(mgr.TproxySocketClose(tproxyId), NETMANAGER_SUCCESS);
    EXPECT_TRUE(GetTproxyTable().empty());
}

/**
 * @tc.name: TproxySocketOpen007
 * @tc.desc: 目标端口已被占用时返回 TPROXY_PORT_BIND，且不留下 socket/表项
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketOpen007, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    ScopedFd holder(socket(AF_INET, SOCK_DGRAM, 0));
    ASSERT_GE(holder.Get(), 0);
    ASSERT_EQ(mgr.BindSpecific(holder.Get(), AF_INET, 0), NETMANAGER_SUCCESS);
    uint16_t occupiedPort = GetBoundPort(holder.Get(), false);
    ASSERT_GT(occupiedPort, 0);

    int32_t tproxyId = -1;
    int32_t fd = -1;
    int32_t ret = mgr.TproxySocketOpen(occupiedPort, AF_INET, tproxyId, fd);
    if (IsTproxySupportDenied(ret)) {
        GTEST_SKIP() << "Tproxy not supported due to permission";
    }
    EXPECT_EQ(ret, NETMANAGER_ERR_TPROXY_PORT_BIND);
    EXPECT_EQ(tproxyId, -1);  // 失败路径不修改出参
    EXPECT_EQ(fd, -1);
    EXPECT_TRUE(GetTproxyTable().empty());
}

/**
 * @tc.name: TproxySocketClose001
 * @tc.desc: 不存在的 tproxyId 幂等返回成功（Destroy + OnProcessDied 重复清理）
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketClose001, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    EXPECT_EQ(mgr.TproxySocketClose(INVALID_TPROXY_ID), NETMANAGER_SUCCESS);
    EXPECT_EQ(mgr.TproxySocketClose(INVALID_TPROXY_ID), NETMANAGER_SUCCESS);
}

/**
 * @tc.name: TproxySocketClose002
 * @tc.desc: 负数/零 id 同样幂等返回成功，不误伤复用 fd
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketClose002, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    EXPECT_EQ(mgr.TproxySocketClose(0), NETMANAGER_SUCCESS);
    EXPECT_EQ(mgr.TproxySocketClose(-1), NETMANAGER_SUCCESS);
}

/**
 * @tc.name: TproxySocketClose004
 * @tc.desc: 命中资源表时 Close 关闭原件并移除表项（不依赖 CAP_NET_ADMIN）
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketClose004, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t fd = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(fd, 0);
    ScopedFd fdGuard(fd);
    TproxySocketInfo info;
    int32_t tproxyId = mgr.RegisterSocketLocked(fd, TEST_PORT, AF_INET, CallingUid(), info);
    ASSERT_GT(tproxyId, 0);
    ASSERT_EQ(GetTproxyTable().count(tproxyId), 1UL);
    fdGuard.Release();  // fd 已移交资源表，由 Close/ResetTable 释放

    EXPECT_EQ(mgr.TproxySocketClose(tproxyId), NETMANAGER_SUCCESS);
    EXPECT_TRUE(GetTproxyTable().empty());
    EXPECT_EQ(fcntl(fd, F_GETFD), -1);  // 原件已被关闭
    EXPECT_EQ(mgr.TproxySocketClose(tproxyId), NETMANAGER_SUCCESS);  // 二次幂等
}

/**
 * @tc.name: TproxySocketClose003
 * @tc.desc: 并发 Close 同一有效 id：资源表互斥保护下全部返回成功且表项被清理
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketClose003, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t fd = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(fd, 0);
    ScopedFd fdGuard(fd);
    TproxySocketInfo info;
    int32_t tproxyId = mgr.RegisterSocketLocked(fd, TEST_PORT, AF_INET, CallingUid(), info);
    ASSERT_GT(tproxyId, 0);
    ASSERT_EQ(GetTproxyTable().count(tproxyId), 1UL);
    fdGuard.Release();  // fd 已移交资源表，由 Close/ResetTable 释放

    std::vector<std::thread> threads;
    std::vector<int32_t> results(4, -1);
    for (size_t i = 0; i < results.size(); i++) {
        threads.emplace_back([&mgr, &results, i, tproxyId]() {
            results[i] = mgr.TproxySocketClose(tproxyId);
        });
    }
    for (auto &th : threads) {
        th.join();
    }
    for (auto ret : results) {
        EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    }
    EXPECT_TRUE(GetTproxyTable().empty());
    EXPECT_EQ(fcntl(fd, F_GETFD), -1);  // 原件仅被关闭一次
}

/**
 * @tc.name: TproxySocketCloseAll001
 * @tc.desc: CloseAll 关闭全部原始 fd、清表且可重复调用，不重置 nextTproxyId_
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketCloseAll001, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    EXPECT_EQ(mgr.TproxySocketCloseAll(), NETMANAGER_SUCCESS);

    int32_t fd1 = socket(AF_INET, SOCK_DGRAM, 0);
    int32_t fd2 = socket(AF_INET, SOCK_DGRAM, 0);
    ScopedFd fdGuard1(fd1);
    ScopedFd fdGuard2(fd2);
    ASSERT_GE(fd1, 0);
    ASSERT_GE(fd2, 0);
    TproxySocketInfo info1;
    TproxySocketInfo info2;
    int32_t id1 = mgr.RegisterSocketLocked(fd1, TEST_PORT, AF_INET, CallingUid(), info1);
    int32_t id2 = mgr.RegisterSocketLocked(fd2, TEST_PORT_V6, AF_INET, CallingUid(), info2);
    fdGuard1.Release();
    fdGuard2.Release();
    ASSERT_EQ(GetTproxyTable().size(), 2UL);

    EXPECT_EQ(mgr.TproxySocketCloseAll(), NETMANAGER_SUCCESS);
    EXPECT_TRUE(GetTproxyTable().empty());
    EXPECT_EQ(fcntl(fd1, F_GETFD), -1);
    EXPECT_EQ(fcntl(fd2, F_GETFD), -1);
    EXPECT_EQ(GetNextTproxyId(), id2 + 1);
    EXPECT_NE(id2, id1);
    EXPECT_EQ(mgr.TproxySocketCloseAll(), NETMANAGER_SUCCESS);
    EXPECT_EQ(GetNextTproxyId(), id2 + 1);
}

/**
 * @tc.name: RegisterSocketLocked001
 * @tc.desc: 资源表登记：id 自增、fd/port/family 正确写入
 */
HWTEST_F(TproxySocketManagerTest, RegisterSocketLocked001, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    TproxySocketInfo info1;
    int32_t id1 = mgr.RegisterSocketLocked(10, 39000, AF_INET, CallingUid(), info1);
    EXPECT_GT(id1, 0);
    EXPECT_EQ(info1.tproxyId, id1);
    EXPECT_EQ(info1.fd, 10);
    EXPECT_EQ(info1.port, 39000);
    EXPECT_EQ(info1.family, AF_INET);
    EXPECT_EQ(info1.uid, CallingUid());

    TproxySocketInfo info2;
    int32_t id2 = mgr.RegisterSocketLocked(11, 39001, AF_INET6, CallingUid(), info2);
    EXPECT_EQ(id2, id1 + 1);
    EXPECT_EQ(GetTproxyTable().size(), 2UL);
    EXPECT_EQ(GetTproxyTable()[id2].family, AF_INET6);
}

/**
 * @tc.name: RegisterSocketLocked002
 * @tc.desc: 连续登记多个 socket，id 单调递增且互不覆盖
 */
HWTEST_F(TproxySocketManagerTest, RegisterSocketLocked002, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    std::vector<int32_t> ids;
    for (int32_t i = 0; i < 5; i++) {
        TproxySocketInfo info;
        ids.push_back(mgr.RegisterSocketLocked(20 + i, static_cast<uint16_t>(39100 + i), AF_INET,
                                               CallingUid(), info));
    }
    for (size_t i = 1; i < ids.size(); i++) {
        EXPECT_EQ(ids[i], ids[i - 1] + 1);
    }
    EXPECT_EQ(GetTproxyTable().size(), ids.size());
    EXPECT_EQ(GetTproxyTable()[ids.front()].fd, 20);
    EXPECT_EQ(GetTproxyTable()[ids.back()].fd, 24);
}

/**
 * @tc.name: RegisterSocketLocked003
 * @tc.desc: nextTproxyId_ 回绕与现存表项冲突时拒绝覆盖，返回 -1 且原表项保持不变
 */
HWTEST_F(TproxySocketManagerTest, RegisterSocketLocked003, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    SetNextTproxyId(5);
    TproxySocketInfo occupied;
    const int32_t occupiedId = mgr.RegisterSocketLocked(-1, TEST_PORT, AF_INET, CallingUid(), occupied);
    ASSERT_EQ(occupiedId, 5);
    ASSERT_EQ(GetTproxyTable().size(), 1UL);

    // 人为回绕 nextTproxyId_ 到已占用 id，触发冲突
    SetNextTproxyId(occupiedId);
    TproxySocketInfo conflict;
    EXPECT_EQ(mgr.RegisterSocketLocked(-1, TEST_PORT_V6, AF_INET6, CallingUid(), conflict), -1);
    EXPECT_EQ(GetTproxyTable().size(), 1UL);                     // 未新增、未覆盖
    EXPECT_EQ(GetTproxyTable()[occupiedId].port, TEST_PORT);     // 原表项保持
    EXPECT_EQ(GetTproxyTable()[occupiedId].family, AF_INET);     // 未被新族覆盖
}

/**
 * @tc.name: BindSpecific001
 * @tc.desc: v4 绑 0 端口成功（内核分配），端口回读有效
 */
HWTEST_F(TproxySocketManagerTest, BindSpecific001, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    ScopedFd fdGuard(socket(AF_INET, SOCK_DGRAM, 0));
    ASSERT_GE(fdGuard.Get(), 0);
    EXPECT_EQ(mgr.BindSpecific(fdGuard.Get(), AF_INET, 0), NETMANAGER_SUCCESS);
    EXPECT_GT(GetBoundPort(fdGuard.Get(), false), 0);
}

/**
 * @tc.name: BindSpecific002
 * @tc.desc: v4 端口冲突（EADDRINUSE）映射为 TPROXY_PORT_BIND，供 ext 换号重试
 */
HWTEST_F(TproxySocketManagerTest, BindSpecific002, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    ScopedFd fd1(socket(AF_INET, SOCK_DGRAM, 0));
    ASSERT_GE(fd1.Get(), 0);
    ASSERT_EQ(mgr.BindSpecific(fd1.Get(), AF_INET, 0), NETMANAGER_SUCCESS);
    uint16_t port = GetBoundPort(fd1.Get(), false);
    ASSERT_GT(port, 0);

    ScopedFd fd2(socket(AF_INET, SOCK_DGRAM, 0));
    ASSERT_GE(fd2.Get(), 0);
    EXPECT_EQ(mgr.BindSpecific(fd2.Get(), AF_INET, port), NETMANAGER_ERR_TPROXY_PORT_BIND);
}

/**
 * @tc.name: BindSpecific003
 * @tc.desc: v6 绑 0 端口成功，端口回读有效
 */
HWTEST_F(TproxySocketManagerTest, BindSpecific003, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    ScopedFd fdGuard(socket(AF_INET6, SOCK_DGRAM, 0));
    if (fdGuard.Get() < 0) {
        GTEST_SKIP() << "IPv6 not supported on this device";
    }
    EXPECT_EQ(mgr.BindSpecific(fdGuard.Get(), AF_INET6, 0), NETMANAGER_SUCCESS);
    EXPECT_GT(GetBoundPort(fdGuard.Get(), true), 0);
}

/**
 * @tc.name: BindSpecific004
 * @tc.desc: v6 端口冲突映射为 TPROXY_PORT_BIND
 */
HWTEST_F(TproxySocketManagerTest, BindSpecific004, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    ScopedFd fd1(socket(AF_INET6, SOCK_DGRAM, 0));
    if (fd1.Get() < 0) {
        GTEST_SKIP() << "IPv6 not supported on this device";
    }
    ASSERT_EQ(mgr.BindSpecific(fd1.Get(), AF_INET6, 0), NETMANAGER_SUCCESS);
    uint16_t port = GetBoundPort(fd1.Get(), true);
    ASSERT_GT(port, 0);

    ScopedFd fd2(socket(AF_INET6, SOCK_DGRAM, 0));
    ASSERT_GE(fd2.Get(), 0);
    EXPECT_EQ(mgr.BindSpecific(fd2.Get(), AF_INET6, port), NETMANAGER_ERR_TPROXY_PORT_BIND);
}

/**
 * @tc.name: BindSpecific005
 * @tc.desc: 非法 fd（EBADF）按 socket 创建失败处理，不误判为端口冲突
 */
HWTEST_F(TproxySocketManagerTest, BindSpecific005, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    EXPECT_EQ(mgr.BindSpecific(INVALID_FD, AF_INET, TEST_PORT),
        NETMANAGER_ERR_TPROXY_SOCKET_CREATE);
    EXPECT_EQ(mgr.BindSpecific(INVALID_FD, AF_INET6, TEST_PORT_V6),
        NETMANAGER_ERR_TPROXY_SOCKET_CREATE);
}

/**
 * @tc.name: CreateTransparentSocket001
 * @tc.desc: 非法 family 使 socket() 失败，返回 -1 且无 fd 泄漏
 */
HWTEST_F(TproxySocketManagerTest, CreateTransparentSocket001, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    EXPECT_EQ(mgr.CreateTransparentSocket(AF_UNSPEC), -1);
    EXPECT_TRUE(GetTproxyTable().empty());
}

/**
 * @tc.name: CreateTransparentSocket002
 * @tc.desc: v4/v6 创建：有 CAP_NET_ADMIN 返回有效 fd，无权限返回 -1
 */
HWTEST_F(TproxySocketManagerTest, CreateTransparentSocket002, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t fdV4 = mgr.CreateTransparentSocket(AF_INET);
    if (fdV4 >= 0) {
        close(fdV4);
    } else {
        EXPECT_EQ(fdV4, -1);
    }
    int32_t fdV6 = mgr.CreateTransparentSocket(AF_INET6);
    if (fdV6 >= 0) {
        close(fdV6);
    } else {
        EXPECT_EQ(fdV6, -1);
    }
}

/**
 * @tc.name: TproxySocketOpenClose001
 * @tc.desc: Open/Close 全链路：成功后资源表可查，Close 释放原件、重复 Close 幂等
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketOpenClose001, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t tproxyId = -1;
    int32_t fd = -1;
    int32_t ret = mgr.TproxySocketOpen(TEST_PORT, AF_INET, tproxyId, fd);
    ScopedFd fdGuard(fd);
    if (IsTproxySupportDenied(ret)) {
        GTEST_SKIP() << "Tproxy not supported due to permission";
    }
    ASSERT_EQ(ret, NETMANAGER_SUCCESS);
    int32_t innerFd = GetTproxyTable()[tproxyId].fd;

    EXPECT_EQ(mgr.TproxySocketClose(tproxyId), NETMANAGER_SUCCESS);
    EXPECT_TRUE(GetTproxyTable().empty());
    // 原件已关闭：对已关闭 fd 做 fcntl 应失败
    EXPECT_EQ(fcntl(innerFd, F_GETFD), -1);
    EXPECT_EQ(mgr.TproxySocketClose(tproxyId), NETMANAGER_SUCCESS);
}

/**
 * @tc.name: TproxySocketClose005
 * @tc.desc: 非创建者按可枚举 tproxyId 关闭他人 socket 被拒绝，表项与 fd 均保留
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketClose005, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    int32_t fd = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(fd, 0);
    ScopedFd fdGuard(fd);
    TproxySocketInfo info;
    // 归属记为他人 uid，模拟跨调用方关闭
    int32_t tproxyId = mgr.RegisterSocketLocked(fd, TEST_PORT, AF_INET,
                                                static_cast<uid_t>(CallingUid() + 1), info);
    ASSERT_GT(tproxyId, 0);
    fdGuard.Release();  // fd 已移交资源表

    EXPECT_EQ(mgr.TproxySocketClose(tproxyId), NETMANAGER_ERR_PERMISSION_DENIED);
    EXPECT_EQ(GetTproxyTable().count(tproxyId), 1UL);  // 表项未删除
    EXPECT_NE(fcntl(fd, F_GETFD), -1);                  // fd 未被关闭
}

/**
 * @tc.name: TproxySocketOpen008
 * @tc.desc: 单 uid 并发数达上限时 Open 返回资源耗尽，不创建 socket、不改出参
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketOpen008, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    for (size_t i = 0; i < GetMaxPerUid(); i++) {
        TproxySocketInfo info;
        mgr.RegisterSocketLocked(-1, TEST_PORT, AF_INET, CallingUid(), info);
    }
    int32_t tproxyId = -1;
    int32_t fd = -1;
    EXPECT_EQ(mgr.TproxySocketOpen(TEST_PORT, AF_INET, tproxyId, fd),
        NETMANAGER_ERR_TPROXY_RESOURCE_EXHAUSTED);
    EXPECT_EQ(tproxyId, -1);
    EXPECT_EQ(fd, -1);
    EXPECT_EQ(GetTproxyTable().size(), GetMaxPerUid());
}

/**
 * @tc.name: TproxySocketOpen009
 * @tc.desc: 全局并发数达上限时 Open 返回资源耗尽（配额由其他 uid 占满）
 */
HWTEST_F(TproxySocketManagerTest, TproxySocketOpen009, TestSize.Level1)
{
    auto &mgr = TproxySocketManager::GetInstance();
    const uid_t otherUid = static_cast<uid_t>(CallingUid() + 1);
    for (size_t i = 0; i < GetMaxTotal(); i++) {
        TproxySocketInfo info;
        mgr.RegisterSocketLocked(-1, TEST_PORT, AF_INET, otherUid, info);
    }
    int32_t tproxyId = -1;
    int32_t fd = -1;
    EXPECT_EQ(mgr.TproxySocketOpen(TEST_PORT, AF_INET, tproxyId, fd),
        NETMANAGER_ERR_TPROXY_RESOURCE_EXHAUSTED);
    EXPECT_EQ(tproxyId, -1);
    EXPECT_EQ(fd, -1);
    EXPECT_EQ(GetTproxyTable().size(), GetMaxTotal());
}

} // namespace NetManagerStandard
} // namespace OHOS
