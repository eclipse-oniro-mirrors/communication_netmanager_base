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
 * @file tproxy_socket_manager.cpp
 * @brief UDP TPROXY 透明监听 socket 创建与资源管理实现
 *
 * 【真实落点】foundation/communication/netmanager_base/
 *             services/netmanagernative/src/netsys/tproxy_socket_manager.cpp（新增文件）
 */

#include "tproxy_socket_manager.h"

#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include "net_manager_constants.h"
#include "netnative_log_wrapper.h"

#include "ipc_skeleton.h"

/*
 * socket 选项常量（以内核 UAPI 实名为准，见设计说明书 §2.5.4）。
 * musl 头文件若缺失，产品代码自带数值定义（不改三方库）；
 * 数值必须与内核 include/uapi/linux/{in,in6}.h 一致（编译期核对，勿凭记忆填写）。
 */
#ifndef IP_TRANSPARENT
#define IP_TRANSPARENT 19
#endif
#ifndef IP_ORIGDSTADDR
#define IP_ORIGDSTADDR 20
#endif
#ifndef IPV6_TRANSPARENT
#define IPV6_TRANSPARENT 75
#endif
#ifndef IPV6_ORIGDSTADDR
#define IPV6_ORIGDSTADDR 74
#endif
#ifndef IPV6_V6ONLY
#define IPV6_V6ONLY 26
#endif

namespace OHOS {
namespace NetManagerStandard {

namespace {
constexpr int32_t SOCKET_OPT_ENABLE = 1;
} // namespace

TproxySocketManager &TproxySocketManager::GetInstance()
{
    static TproxySocketManager instance;
    return instance;
}

/**
 * 创建透明 UDP socket（按族单建，family 由调用方声明）。
 *
 * AF_INET6 路径：IPV6_TRANSPARENT + IPV6_ORIGDSTADDR + IPV6_V6ONLY=1
 * （仅承载 v6 投递，v4 由 AF_INET socket 承载，两族互不混传）；
 * AF_INET 路径：IP_TRANSPARENT + IP_ORIGDSTADDR。
 * 选项需 CAP_NET_ADMIN，本进程（netsysnative）持有该能力。
 */
int32_t TproxySocketManager::CreateTransparentSocket(uint8_t family)
{
    int32_t fd = socket(family, SOCK_DGRAM, 0);
    if (fd < 0) {
        NETNATIVE_LOGE("tproxy socket(family=%{public}u) failed, errno=%{public}d", family, errno);
        return -1;
    }
    const bool isV6 = (family == AF_INET6);
    const int32_t level = isV6 ? IPPROTO_IPV6 : IPPROTO_IP;

    // TRANSPARENT：允许接收目的地非本机的包（TPROXY 投递的前提）
    int32_t optTrans = isV6 ? IPV6_TRANSPARENT : IP_TRANSPARENT;
    if (setsockopt(fd, level, optTrans, &SOCKET_OPT_ENABLE, sizeof(SOCKET_OPT_ENABLE)) < 0) {
        NETNATIVE_LOGE("setsockopt(TRANSPARENT) failed, family=%{public}u errno=%{public}d",
                       family, errno);
        close(fd);
        return -1;
    }

    // ORIGDSTADDR：recvmsg 时经 cmsg 附加包的原始目的地
    int32_t optOrigDst = isV6 ? IPV6_ORIGDSTADDR : IP_ORIGDSTADDR;
    if (setsockopt(fd, level, optOrigDst, &SOCKET_OPT_ENABLE, sizeof(SOCKET_OPT_ENABLE)) < 0) {
        NETNATIVE_LOGE("setsockopt(ORIGDSTADDR) failed, family=%{public}u errno=%{public}d",
                       family, errno);
        close(fd);
        return -1;
    }

    if (isV6) {
        // V6ONLY=1：本 fd 仅承载 v6 投递（按族单建，v4 走 AF_INET socket）
        if (setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY,
                       &SOCKET_OPT_ENABLE, sizeof(SOCKET_OPT_ENABLE)) < 0) {
            NETNATIVE_LOGE("setsockopt(IPV6_V6ONLY) failed, errno=%{public}d", errno);
            close(fd);
            return -1;
        }
    }
    return fd;
}

/**
 * 严格 bind 调用方指定的端口（不用 bind(0)，端口由 ext 侧
 * TproxyResourceAllocator 试探分配后传入）。
 * 绑 ANY：TPROXY 按「原始目的地址 + on-port」查找 socket，绑 ANY 使任意
 * 原始目的地都能命中本 socket。
 * EADDRINUSE 单独返回 NETMANAGER_ERR_TPROXY_PORT_BIND，供 ext 换号重试；
 * 其余 bind 失败（无权限等）按 socket 创建失败处理。
 */
int32_t TproxySocketManager::BindSpecific(int32_t fd, uint8_t family, uint16_t port)
{
    int32_t ret = 0;
    if (family == AF_INET6) {
        struct sockaddr_in6 addr6 = {};
        addr6.sin6_family = AF_INET6;
        addr6.sin6_addr = in6addr_any;
        addr6.sin6_port = htons(port);
        ret = bind(fd, reinterpret_cast<struct sockaddr *>(&addr6), sizeof(addr6));
    } else {
        struct sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(port);
        ret = bind(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr));
    }
    if (ret < 0) {
        NETNATIVE_LOGE("tproxy bind(port=%{public}u family=%{public}u) failed, errno=%{public}d",
                       port, family, errno);
        return (errno == EADDRINUSE) ? NETMANAGER_ERR_TPROXY_PORT_BIND
                                     : NETMANAGER_ERR_TPROXY_SOCKET_CREATE;
    }
    return NETMANAGER_SUCCESS;
}

int32_t TproxySocketManager::RegisterSocketLocked(int32_t fd, uint16_t port, uint8_t family,
                                                  uid_t uid, TproxySocketInfo &info)
{
    int32_t tproxyId = nextTproxyId_++;
    // nextTproxyId_ 只增不重用，回绕后可能与现存表项冲突：拒绝覆盖，避免旧 fd 泄漏
    // 及后续 Close 误关被覆盖方 socket；返回无效哨兵 -1，fd 由调用方负责释放。
    if (tproxyTable_.find(tproxyId) != tproxyTable_.end()) {
        NETNATIVE_LOGE("RegisterSocketLocked id wrap collision, id=%{public}d", tproxyId);
        return -1;
    }
    info.tproxyId = tproxyId;
    info.fd = fd;
    info.port = port;
    info.family = family;
    info.uid = uid;
    tproxyTable_[tproxyId] = info;
    return tproxyId;
}

/**
 * 资源配额自检（调用方必须持有 mutex_）。
 * 全局并发 socket 数或单 uid 并发数任一达到上限即拒绝，防止单个调用方
 * 循环 Open 无限建 socket 耗尽 netsysnative 进程 fd 与端口资源。
 */
int32_t TproxySocketManager::CheckResourceLimitLocked(uid_t uid) const
{
    int32_t ownedByUid = 0;
    for (const auto &entry : tproxyTable_) {
        if (entry.second.uid == uid) {
            ++ownedByUid;
        }
    }
    const int32_t total = static_cast<int32_t>(tproxyTable_.size());
    if (total >= static_cast<int32_t>(MAX_TPROXY_SOCKET_NUM) ||
        ownedByUid >= static_cast<int32_t>(MAX_TPROXY_SOCKET_NUM_PER_UID)) {
        NETNATIVE_LOGE("tproxy resource exhausted: total=%{public}d uid=%{public}u owned=%{public}d",
                       total, static_cast<uint32_t>(uid), ownedByUid);
        return NETMANAGER_ERR_TPROXY_RESOURCE_EXHAUSTED;
    }
    return NETMANAGER_SUCCESS;
}

/** 加锁做资源配额自检（Open 入口提前拒绝，避免无谓的特权 socket 分配） */
int32_t TproxySocketManager::CheckResourceLimit(uid_t uid)
{
    std::lock_guard<std::mutex> lock(mutex_);
    return CheckResourceLimitLocked(uid);
}

/** 持锁登记 socket 并 dup 一份给调用方；失败时清理登记，fd 由调用方负责关闭 */
int32_t TproxySocketManager::RegisterOpenedSocket(int32_t fd, uint16_t port, uint8_t family, uid_t uid,
                                                  int32_t &tproxyId, int32_t &outFd)
{
    TproxySocketInfo info{};
    std::lock_guard<std::mutex> lock(mutex_);
    // 锁内判定：建 socket 期间可能有并发 Open 抢占配额，此处为准
    int32_t ret = CheckResourceLimitLocked(uid);
    if (ret != NETMANAGER_SUCCESS) {
        return ret;
    }
    tproxyId = RegisterSocketLocked(fd, port, family, uid, info);
    if (tproxyId < 0) {
        // id 回绕冲突：拒绝登记，fd 由上层 Open 统一释放
        return NETMANAGER_ERR_TPROXY_RESOURCE_EXHAUSTED;
    }
    outFd = dup(fd);
    if (outFd < 0) {
        NETNATIVE_LOGE("dup failed, errno=%{public}d", errno);
        tproxyTable_.erase(tproxyId);
        tproxyId = -1;
        return NETMANAGER_ERR_TPROXY_FD_TRANSFER;
    }
    return NETMANAGER_SUCCESS;
}

/** 创建透明 socket 并严格绑定指定端口（任一步失败即关闭 fd，出参置 -1） */
int32_t TproxySocketManager::CreateBoundSocket(uint8_t family, uint16_t port, int32_t &fd)
{
    fd = CreateTransparentSocket(family);
    if (fd < 0) {
        return NETMANAGER_ERR_TPROXY_SOCKET_CREATE;
    }
    int32_t ret = BindSpecific(fd, family, port);
    if (ret != NETMANAGER_SUCCESS) {
        close(fd);
        fd = -1;
    }
    return ret;
}

int32_t TproxySocketManager::TproxySocketOpen(uint16_t port, uint8_t family,
                                              int32_t &tproxyId, int32_t &outFd)
{
    // 出参先置确定值：族/端口校验失败、socket 创建失败等早退路径也必须有确定出参。
    // tproxyId 全链路统一以 -1 表示无效（与 stub/proxy/netsyscontroller、ext 侧口径一致）
    tproxyId = -1;
    outFd = -1;
    // 族合法性前置校验：按族单建，family 由调用方按首条 UDP 规则声明，
    // 非 AF_INET/AF_INET6 直接拒绝（参数错误），不猜测不混传
    if (family != AF_INET && family != AF_INET6) {
        NETNATIVE_LOGE("TproxySocketOpen invalid family=%{public}u", family);
        return NETMANAGER_ERR_INVALID_PARAMETER;
    }
    // port 必须由 ext 侧分配器给出；拒绝 0（不再走内核自动分配，对齐 udp.md §4.3）
    if (port == 0) {
        NETNATIVE_LOGE("TproxySocketOpen invalid port=0, must be allocated by ext");
        return NETMANAGER_ERR_INVALID_PARAMETER;
    }

    // 调用方归属：binder 线程上取真实调用方 uid，用于配额记账与 Close 归属校验
    const uid_t callerUid = static_cast<uid_t>(IPCSkeleton::GetCallingUid());
    // 分配特权 socket 前先做配额判定，超限直接拒绝，避免无谓的内核资源占用
    int32_t ret = CheckResourceLimit(callerUid);
    if (ret != NETMANAGER_SUCCESS) {
        return ret;
    }

    int32_t fd = -1;
    ret = CreateBoundSocket(family, port, fd);
    if (ret != NETMANAGER_SUCCESS) {
        return ret;
    }
    ret = RegisterOpenedSocket(fd, port, family, callerUid, tproxyId, outFd);
    if (ret != NETMANAGER_SUCCESS) {
        close(fd);
        return ret;
    }

    NETNATIVE_LOGI("TproxySocketOpen ok: id=%{public}d port=%{public}u family=%{public}u uid=%{public}u",
                   tproxyId, port, family, static_cast<uint32_t>(callerUid));
    return NETMANAGER_SUCCESS;
}

int32_t TproxySocketManager::TproxySocketClose(int32_t tproxyId)
{
    const uid_t callerUid = static_cast<uid_t>(IPCSkeleton::GetCallingUid());
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = tproxyTable_.find(tproxyId);
    if (it == tproxyTable_.end()) {
        // 幂等：重复清理路径（Destroy + OnProcessDied）返回成功，防 double close
        NETNATIVE_LOGW("TproxySocketClose id=%{public}d not found, treat as success", tproxyId);
        return NETMANAGER_SUCCESS;
    }
    // 归属校验：只允许创建者关闭，防按可枚举 tproxyId 误关他人监听 socket
    if (it->second.uid != callerUid) {
        NETNATIVE_LOGE("TproxySocketClose id=%{public}d owner=%{public}u caller=%{public}u denied",
                       tproxyId, static_cast<uint32_t>(it->second.uid), static_cast<uint32_t>(callerUid));
        return NETMANAGER_ERR_PERMISSION_DENIED;
    }
    close(it->second.fd);
    tproxyTable_.erase(it);
    NETNATIVE_LOGI("TproxySocketClose ok: id=%{public}d", tproxyId);
    return NETMANAGER_SUCCESS;
}

int32_t TproxySocketManager::TproxySocketCloseAll()
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto &entry : tproxyTable_) {
        close(entry.second.fd);
    }
    tproxyTable_.clear();
    return NETMANAGER_SUCCESS;
}

} // namespace NetManagerStandard
} // namespace OHOS
