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
 * @file tproxy_socket_manager.h
 * @brief UDP TPROXY 透明监听 socket 创建与资源管理（base SA 1158 侧核心）
 *
 * 【真实落点】foundation/communication/netmanager_base/
 *             services/netmanagernative/include/netsys/tproxy_socket_manager.h（新增文件）
 *
 * 监听透明 socket 需 CAP_NET_ADMIN（HAP 建不了，由本进程代建）。
 * 按族单建（设计说明书 §2.5.4），family 由调用方按首条 UDP 规则的 dstIp 声明：
 *   v4 规则 → AF_INET socket（IP_TRANSPARENT + IP_ORIGDSTADDR +
 *             bind 0.0.0.0:port）；
 *   v6 规则 → AF_INET6 socket（IPV6_TRANSPARENT + IPV6_ORIGDSTADDR +
 *             IPV6_V6ONLY=1 + bind [::]:port）；
 * ORIGDSTADDR 经 cmsg 回传原始目的地；族非法（非 AF_INET/AF_INET6）直接
 * 拒绝（参数错误），一个监听 fd 只承载单族，分族管理另建 redirector。
 *
 * 端口来源（udp.md §4.3 / :417 / :491）：localPort 由 ext 侧
 * TproxyResourceAllocator 试探分配后经 IPC 传入，本类不再自作分配、
 * 也不接受 port=0（"内核自动分配"），严格 bind 指定端口；冲突（EADDRINUSE）
 * 返回 NETMANAGER_ERR_TPROXY_PORT_BIND，由 ext 换号重试。
 * mark 同理由 ext 分配，本类不参与（mark 只用于 iptables/ip rule，与 socket 无关）。
 *
 * 回程 socket 不由系统侧提供：应用以 IP_FREEBIND 自建（设计说明书 §3.6），
 * 系统侧零回程状态、零清理负担。
 */

#ifndef TPROXY_SOCKET_MANAGER_H
#define TPROXY_SOCKET_MANAGER_H

#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <sys/types.h>

namespace OHOS {
namespace NetManagerStandard {

struct TproxySocketInfo {
    int32_t tproxyId = -1;  // 资源表键，自增分配（从 1 起）；-1 为全链路统一无效哨兵，0 不作为失效值
    int32_t fd = -1;        // base 持有的原始 fd（Close 时释放）
    uint16_t port = 0;      // 实际绑定端口（由 ext 分配后传入）
    uint8_t family = 0;     // socket 族：AF_INET / AF_INET6（按族单建）
    uid_t uid = 0;          // 创建者 uid，用于资源配额归属记账与 Close 归属校验
};

/**
 * TPROXY 透明监听 socket 资源管理器（单例，netsysnative 进程内）。
 * 只做 socket 生命周期与资源记录，不承载 redirector 业务逻辑。
 */
class TproxySocketManager {
public:
    static TproxySocketManager &GetInstance();

    /**
     * 创建透明监听 socket（按族单建，端口与族均由调用方声明）。
     * AF_INET 路径：socket(AF_INET) → IP_TRANSPARENT → IP_ORIGDSTADDR
     *               → bind(0.0.0.0:port)；
     * AF_INET6 路径：socket(AF_INET6) → IPV6_TRANSPARENT → IPV6_ORIGDSTADDR
     *                → IPV6_V6ONLY=1 → bind([::]:port)。
     * family 非 AF_INET/AF_INET6 或 port==0 返回参数错误。
     * 全局或单 uid 并发数超限返回 NETMANAGER_ERR_TPROXY_RESOURCE_EXHAUSTED。
     * @param port    监听端口（ext 侧 TproxyResourceAllocator 分配，必填）
     * @param family  socket 族，AF_INET / AF_INET6（按首条 UDP 规则的 dstIp 声明）
     * @param tproxyId [out] 资源表键
     * @param outFd   [out] dup 给调用方的 fd（stub 层 WriteFileDescriptor 转交）
     */
    int32_t TproxySocketOpen(uint16_t port, uint8_t family, int32_t &tproxyId,
                             int32_t &outFd);

    /** 关闭 socket（幂等：不存在的 tproxyId 返回成功，防 double close 误伤复用 fd；
     *  非创建者调用返回 NETMANAGER_ERR_PERMISSION_DENIED，防跨调用方误关） */
    int32_t TproxySocketClose(int32_t tproxyId);

    /** 关闭并清空全部 socket（幂等，不重置 nextTproxyId_） */
    int32_t TproxySocketCloseAll();

    /**
     * 以下为无状态辅助方法：内部实现与白盒测试复用，无锁、无状态成员读写。
     * 对外暴露不破坏封装语义（不操作 tproxyTable_/nextTproxyId_）。
     */
    int32_t CreateTransparentSocket(uint8_t family);
    int32_t BindSpecific(int32_t fd, uint8_t family, uint16_t port);
    /** 登记 socket（调用方须持锁）；id 回绕冲突时拒绝覆盖并返回 -1，fd 由调用方释放 */
    int32_t RegisterSocketLocked(int32_t fd, uint16_t port, uint8_t family, uid_t uid,
                                 TproxySocketInfo &info);

    // 白盒访问 tproxyTable_/nextTproxyId_ 状态成员（fixture 经此声明访问）。
    // friend 不影响生产代码行为，仅编译期生效，与 UNIT_TEST 宏解耦避免 target 漏定义时白盒访问失效。
    friend class TproxySocketManagerTest;

private:
    TproxySocketManager() = default;
    ~TproxySocketManager() = default;
    TproxySocketManager(const TproxySocketManager &) = delete;
    TproxySocketManager &operator=(const TproxySocketManager &) = delete;

    /**
     * 资源配额自检（调用方必须持有 mutex_）。
     * 全局并发数或单 uid 并发数任一达到上限返回
     * NETMANAGER_ERR_TPROXY_RESOURCE_EXHAUSTED，防止单个调用方循环 Open 耗尽进程 fd/端口。
     */
    int32_t CheckResourceLimitLocked(uid_t uid) const;

    /** 加锁做资源配额自检（Open 入口提前拒绝，避免无谓的特权 socket 分配） */
    int32_t CheckResourceLimit(uid_t uid);

    /** 持锁登记 socket 并 dup 一份给调用方；失败时清理登记，fd 由调用方负责关闭 */
    int32_t RegisterOpenedSocket(int32_t fd, uint16_t port, uint8_t family, uid_t uid,
                                 int32_t &tproxyId, int32_t &outFd);

    /** 创建透明 socket 并绑定指定端口（失败时关闭 fd 并置 -1） */
    int32_t CreateBoundSocket(uint8_t family, uint16_t port, int32_t &fd);

    // 全局并发 socket 上限，兜底 netsysnative 进程 fd 与端口资源
    static constexpr size_t MAX_TPROXY_SOCKET_NUM = 256;
    // 单 uid 并发 socket 上限，防止单一调用方独占全局配额
    static constexpr size_t MAX_TPROXY_SOCKET_NUM_PER_UID = 32;

    std::mutex mutex_;
    std::map<int32_t, TproxySocketInfo> tproxyTable_;
    int32_t nextTproxyId_ = 1;
};

} // namespace NetManagerStandard
} // namespace OHOS

#endif // TPROXY_SOCKET_MANAGER_H
