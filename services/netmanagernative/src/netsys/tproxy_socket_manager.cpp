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
                                                  TproxySocketInfo &info)
{
    int32_t tproxyId = nextTproxyId_++;
    info.tproxyId = tproxyId;
    info.fd = fd;
    info.port = port;
    info.family = family;
    tproxyTable_[tproxyId] = info;
    return tproxyId;
}

int32_t TproxySocketManager::TproxySocketOpen(uint16_t port, uint8_t family,
                                              int32_t &tproxyId, int32_t &outFd)
{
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

    int32_t fd = CreateTransparentSocket(family);
    if (fd < 0) {
        return NETMANAGER_ERR_TPROXY_SOCKET_CREATE;
    }
    int32_t ret = BindSpecific(fd, family, port);
    if (ret != NETMANAGER_SUCCESS) {
        close(fd);
        return ret;
    }

    TproxySocketInfo info;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tproxyId = RegisterSocketLocked(fd, port, family, info);

        // dup 一份给调用方：base 持原件管生命周期，副本经 WriteFileDescriptor 转交
        outFd = dup(fd);
        if (outFd < 0) {
            NETNATIVE_LOGE("dup failed, errno=%{public}d", errno);
            tproxyTable_.erase(tproxyId);
            close(fd);
            tproxyId = 0;
            return NETMANAGER_ERR_TPROXY_FD_TRANSFER;
        }
    }

    NETNATIVE_LOGI("TproxySocketOpen ok: id=%{public}d port=%{public}u family=%{public}u",
                   tproxyId, port, family);
    return NETMANAGER_SUCCESS;
}

int32_t TproxySocketManager::TproxySocketClose(int32_t tproxyId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = tproxyTable_.find(tproxyId);
    if (it == tproxyTable_.end()) {
        // 幂等：重复清理路径（Destroy + OnProcessDied）返回成功，防 double close
        NETNATIVE_LOGW("TproxySocketClose id=%{public}d not found, treat as success", tproxyId);
        return NETMANAGER_SUCCESS;
    }
    close(it->second.fd);
    tproxyTable_.erase(it);
    NETNATIVE_LOGI("TproxySocketClose ok: id=%{public}d", tproxyId);
    return NETMANAGER_SUCCESS;
}

} // namespace NetManagerStandard
} // namespace OHOS
