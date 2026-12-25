/*
 * Copyright (c) 2025 Huawei Device Co., Ltd.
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

#include "multi_vpn_manager.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <netinet/in.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <thread>
#include <linux/ppp_defs.h>
#include <linux/if_ppp.h>
#include <linux/if_tun.h>
#include <linux/ipv6.h>
#include "init_socket.h"
#include "net_manager_constants.h"
#include "netmanager_base_common_utils.h"
#include "netnative_log_wrapper.h"
#include "securec.h"
#include "netlink_socket.h"
#include "route_manager.h"

namespace OHOS {
namespace NetManagerStandard {

namespace {
constexpr uint32_t DEFAULT_MTU = 1500;
constexpr int32_t NET_MASK_MAX_LENGTH = 32;
constexpr int32_t MAX_UNIX_SOCKET_CLIENT = 5;
constexpr int32_t IPV6_MAX_LENGTH = 128;
} // namespace

int32_t MultiVpnManager::SendVpnInterfaceFdToClient(int32_t clientFd, int32_t tunFd)
{
    char buf[1] = {0};
    iovec iov;
    iov.iov_base = buf;
    iov.iov_len = sizeof(buf);
    union {
        cmsghdr align;
        char cmsg[CMSG_SPACE(sizeof(int32_t))];
    } cmsgu;
    if (memset_s(cmsgu.cmsg, sizeof(cmsgu.cmsg), 0, sizeof(cmsgu.cmsg)) != EOK) {
        NETNATIVE_LOGE("memset_s cmsgu.cmsg failed!");
        return NETMANAGER_ERROR;
    }
    msghdr message;
    if (memset_s(&message, sizeof(message), 0, sizeof(message)) != EOK) {
        NETNATIVE_LOGE("memset_s message failed!");
        return NETMANAGER_ERROR;
    }

    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    message.msg_control = cmsgu.cmsg;
    message.msg_controllen = sizeof(cmsgu.cmsg);
    cmsghdr *cmsgh = CMSG_FIRSTHDR(&message);
    // LCOV_EXCL_START
    if (cmsgh == nullptr) {
        NETNATIVE_LOGE("CMSG_FIRSTHDR return nullptr!");
        return NETMANAGER_ERROR;
    }
    // LCOV_EXCL_STOP
    cmsgh->cmsg_len = CMSG_LEN(sizeof(tunFd));
    cmsgh->cmsg_level = SOL_SOCKET;
    cmsgh->cmsg_type = SCM_RIGHTS;
    if (memcpy_s(CMSG_DATA(cmsgh), sizeof(tunFd), &tunFd, sizeof(tunFd)) != EOK) {
        NETNATIVE_LOGE("memcpy_s cmsgu failed!");
        return NETMANAGER_ERROR;
    }
    if (sendmsg(clientFd, &message, 0) < 0) {
        NETNATIVE_LOGE("sendmsg error: %{public}d, clientfd[%{public}d], tunfd[%{public}d]", errno, clientFd, tunFd);
        return NETMANAGER_ERROR;
    }
    return NETMANAGER_SUCCESS;
}

int32_t MultiVpnManager::InitIfreq(ifreq &ifr, const std::string &ifName)
{
    if (memset_s(&ifr, sizeof(ifr), 0, sizeof(ifr)) != EOK) {
        NETNATIVE_LOGE("memset_s ifr failed!");
        return NETMANAGER_ERROR;
    }
    if (strncpy_s(ifr.ifr_name, IFNAMSIZ, ifName.c_str(), strlen(ifName.c_str())) != EOK) {
        NETNATIVE_LOGE("strcpy_s ifr name fail");
        return NETMANAGER_ERROR;
    }
    return NETMANAGER_SUCCESS;
}

int32_t MultiVpnManager::SetVpnResult(std::atomic_int &fd, unsigned long cmd, ifreq &ifr)
{
    if (fd >= 0) {
        if (ioctl(fd, cmd, &ifr) < 0) {
            NETNATIVE_LOGE("set vpn error, errno:%{public}d", errno);
            return NETMANAGER_ERROR;
        }
    }
    return NETMANAGER_SUCCESS;
}

// LCOV_EXCL_START
int32_t MultiVpnManager::SetVpnMtu(const std::string &ifName, int32_t mtu)
{
    if (mtu <= 0) {
        NETNATIVE_LOGE("invalid mtu value");
        return NETMANAGER_ERROR;
    }

    ifreq ifr;
    if (InitIfreq(ifr, ifName) != NETMANAGER_SUCCESS) {
        return NETMANAGER_ERROR;
    }
    ifr.ifr_mtu = mtu;

    bool ipv4Success = false;
    bool ipv6Success = false;
    std::atomic_int net4Sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (net4Sock >= 0) {
        NETMANAGER_FDSAN_EXCHANGE(net4Sock, NETMANAGER_FDSAN_TAG);
        if (SetVpnResult(net4Sock, SIOCSIFMTU, ifr) == NETMANAGER_SUCCESS) {
            ipv4Success = true;
        } else {
            NETNATIVE_LOGE("set MTU failed for IPv4: %{public}d", errno);
        }
        NETMANAGER_FDSAN_CLOSE(net4Sock, NETMANAGER_FDSAN_TAG);
    } else {
        NETNATIVE_LOGE("create IPv4 socket failed: %{public}d", errno);
    }

    std::atomic_int net6Sock = socket(AF_INET6, SOCK_DGRAM, 0);
    if (net6Sock >= 0) {
        NETMANAGER_FDSAN_EXCHANGE(net6Sock, NETMANAGER_FDSAN_TAG);
        if (SetVpnResult(net6Sock, SIOCSIFMTU, ifr) == NETMANAGER_SUCCESS) {
            ipv6Success = true;
        } else {
            NETNATIVE_LOGE("set MTU failed for IPv6: %{public}d", errno);
        }
        NETMANAGER_FDSAN_CLOSE(net6Sock, NETMANAGER_FDSAN_TAG);
    } else {
        NETNATIVE_LOGE("create IPv6 socket failed: %{public}d", errno);
    }

    if (!ipv4Success || !ipv6Success) {
        NETNATIVE_LOGE("set MTU failed");
        return NETMANAGER_ERROR;
    }
    NETNATIVE_LOGE("set MTU success");
    return NETMANAGER_SUCCESS;
}
// LCOV_EXCL_STOP

int32_t MultiVpnManager::AddVpnRemoteAddress(const std::string &ifName, std::atomic_int &net4Sock, ifreq &ifr)
{
    /* ppp need set dst ip */
    if (strstr(ifName.c_str(), PPP_CARD_NAME) != NULL) {
        std::string remoteIpv4AddrCopy;
        {
            std::lock_guard<std::mutex> autoLock(mutex_);
            remoteIpv4AddrCopy = remoteIpv4Addr_;
        }
        in_addr remoteIpv4Addr = {};
        if (inet_aton(remoteIpv4AddrCopy.c_str(), &remoteIpv4Addr) == 0) {
            NETNATIVE_LOGE("addr inet_aton error");
            return NETMANAGER_ERROR;
        }
        auto remoteAddr = reinterpret_cast<sockaddr_in *>(&ifr.ifr_dstaddr);
        remoteAddr->sin_family = AF_INET;
        remoteAddr->sin_addr = remoteIpv4Addr;
        if (ioctl(net4Sock, SIOCSIFDSTADDR, &ifr) < 0) {
            NETNATIVE_LOGE("ioctl set ipv4 address failed: %{public}d", errno);
            return NETMANAGER_ERROR;
        }
    }
    return NETMANAGER_SUCCESS;
}

int32_t MultiVpnManager::SetVpnAddress(const std::string &ifName, const std::string &vpnAddr, int32_t prefix)
{
    bool isIpv6 = CommonUtils::IsValidIPV6(vpnAddr);
    bool isIpv4 = CommonUtils::IsValidIPV4(vpnAddr);
    if (!isIpv4 && !isIpv6) {
        NETNATIVE_LOGE("invalid ip address format");
        return NETMANAGER_ERROR;
    }

    if (isIpv6) {
        return SetVpnAddressIPv6(ifName, vpnAddr, prefix);
    } else {
        return SetVpnAddressIPv4(ifName, vpnAddr, prefix);
    }
}

int32_t MultiVpnManager::SetVpnUp(const std::string &ifName, bool isIpv6)
{
    ifreq ifr = {};
    if (InitIfreq(ifr, ifName) != NETMANAGER_SUCCESS) {
        return NETMANAGER_ERROR;
    }
    ifr.ifr_flags = IFF_UP | IFF_NOARP;

    int32_t addressFamily = isIpv6 ? AF_INET6 : AF_INET;
    std::atomic_int sock = socket(addressFamily, SOCK_DGRAM, 0);
    if (sock < 0) {
        NETNATIVE_LOGE("create SOCK_DGRAM failed for %{public}s", isIpv6 ? "IPv6" : "IPv4");
        return NETMANAGER_ERROR;
    }
    NETMANAGER_FDSAN_EXCHANGE(sock, NETMANAGER_FDSAN_TAG);

    int32_t ret = SetVpnResult(sock, SIOCSIFFLAGS, ifr);
    NETMANAGER_FDSAN_CLOSE(sock, NETMANAGER_FDSAN_TAG);
    if (ret == NETMANAGER_ERROR) {
        NETNATIVE_LOGE("set interface up failed for %{public}s", isIpv6 ? "IPv6" : "IPv4");
        return NETMANAGER_ERROR;
    }
    return NETMANAGER_SUCCESS;
}

// LCOV_EXCL_START
int32_t MultiVpnManager::SetVpnDown(const std::string &ifName)
{
    ifreq ifr = {};
    if (InitIfreq(ifr, ifName) != NETMANAGER_SUCCESS) {
        return NETMANAGER_ERROR;
    }
    ifr.ifr_flags &= ~IFF_UP;
    bool ipv4Success = false;
    bool ipv6Success = false;

    std::atomic_int net4Sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (net4Sock >= 0) {
        NETMANAGER_FDSAN_EXCHANGE(net4Sock, NETMANAGER_FDSAN_TAG);
        if (SetVpnResult(net4Sock, SIOCSIFFLAGS, ifr) == NETMANAGER_SUCCESS) {
            ipv4Success = true;
        } else {
            NETNATIVE_LOGE("set interface down failed for IPv4");
        }
        NETMANAGER_FDSAN_CLOSE(net4Sock, NETMANAGER_FDSAN_TAG);
    } else {
        NETNATIVE_LOGE("create IPv4 socket failed");
    }

    std::atomic_int net6Sock = socket(AF_INET6, SOCK_DGRAM, 0);
    if (net6Sock >= 0) {
        NETMANAGER_FDSAN_EXCHANGE(net6Sock, NETMANAGER_FDSAN_TAG);
        if (SetVpnResult(net6Sock, SIOCSIFFLAGS, ifr) == NETMANAGER_SUCCESS) {
            ipv6Success = true;
        } else {
            NETNATIVE_LOGE("set interface down failed for IPv6");
        }
        NETMANAGER_FDSAN_CLOSE(net6Sock, NETMANAGER_FDSAN_TAG);
    } else {
        NETNATIVE_LOGE("create IPv6 socket failed");
    }

    if (ipv4Success || ipv6Success) {
        return NETMANAGER_SUCCESS;
    }

    NETNATIVE_LOGE("set interface down failed for both IPv4 and IPv6");
    return NETMANAGER_ERROR;
}
// LCOV_EXCL_STOP

int32_t MultiVpnManager::CreateVpnInterface(const std::string &ifName)
{
    int32_t ret = NETMANAGER_SUCCESS;
    if (strstr(ifName.c_str(), XFRM_CARD_NAME) != NULL) {
        uint32_t ifNameId = CommonUtils::StrToUint(ifName.substr(strlen(XFRM_CARD_NAME)));
        std::string phyNameCopy;
        {
            std::lock_guard<std::mutex> autoLock(mutex_);
            phyNameCopy = phyName_;
        }
        ret = nmd::CreateVpnIfByNetlink(ifName.c_str(), ifNameId, phyNameCopy.c_str(), DEFAULT_MTU);
    } else if (strstr(ifName.c_str(), PPP_CARD_NAME) != NULL) {
        ret = CreatePppInterface(ifName);
    } else if ((strstr(ifName.c_str(), MULTI_TUN_CARD_NAME) != NULL) ||
        (strstr(ifName.c_str(), INNER_CHL_NAME) != NULL)) {
        ret = CreateMultiTunInterface(ifName);
    } else {
        NETNATIVE_LOGE("CreateVpnInterface failed, invalid ifName");
        return NETMANAGER_ERROR;
    }
    return ret;
}

int32_t MultiVpnManager::DestroyVpnInterface(const std::string &ifName)
{
    NETNATIVE_LOGI("destroy vpn interface:%{public}s", ifName.c_str());
    bool isXfrm = strstr(ifName.c_str(), XFRM_CARD_NAME) != NULL;
    bool isPpp = strstr(ifName.c_str(), PPP_CARD_NAME) != NULL;
    bool isMultiTun = strstr(ifName.c_str(), MULTI_TUN_CARD_NAME) != NULL;
    bool isVic = strstr(ifName.c_str(), INNER_CHL_NAME) != NULL;
    if (!isXfrm && !isPpp && !isMultiTun && !isVic) {
        NETNATIVE_LOGE("DestroyVpnInterface failed, invalid ifName");
        return NETMANAGER_ERROR;
    }
    SetVpnDown(ifName);
    nmd::DeleteVpnIfByNetlink(ifName.c_str());
    if (isPpp || isMultiTun || isVic) {
        DestroyMultiVpnFd(ifName);
    }
    return NETMANAGER_SUCCESS;
}

int32_t MultiVpnManager::CreatePppInterface(const std::string &ifName)
{
    int32_t currentIfunit = 0;
    ifreq ifr = {};
    {
        std::lock_guard<std::mutex> autoLock(mutex_);
        auto it = multiVpnFdMap_.find(ifName);
        if (it == multiVpnFdMap_.end()) {
            NETNATIVE_LOGE("ifName not exist");
            return NETMANAGER_ERROR;
        }
        // LCOV_EXCL_START
        if (memset_s(&ifr, sizeof(ifr), 0, sizeof(ifr)) != EOK) {
            NETNATIVE_LOGE("memset_s ifr failed!");
            return NETMANAGER_ERROR;
        }
        if (ioctl(multiVpnFdMap_[ifName], PPPIOCGUNIT, &currentIfunit) < 0) {
            NETNATIVE_LOGE("ioctl PPPIOCGUNIT failed errno: %{public}d", errno);
            return NETMANAGER_ERROR;
        }
        // LCOV_EXCL_STOP
    }
    NETNATIVE_LOGI("Created PPP interface: currentIfunit:%{public}d\n", currentIfunit);
    std::string oldName = "ppp" + std::to_string(currentIfunit);
    SetVpnDown(oldName);
    if (strncpy_s(ifr.ifr_name, IFNAMSIZ, oldName.c_str(), strlen(oldName.c_str())) != EOK) {
        NETNATIVE_LOGE("strcpy_s ifr name fail");
        return NETMANAGER_ERROR;
    }
    ifr.ifr_name[IFNAMSIZ - 1] = '\0';
    if (strncpy_s(ifr.ifr_newname, IFNAMSIZ, ifName.c_str(), strlen(ifName.c_str())) != EOK) {
        NETNATIVE_LOGE("strcpy_s ifr name fail");
        return NETMANAGER_ERROR;
    }
    ifr.ifr_newname[IFNAMSIZ - 1] = '\0';
    std::atomic_int net4Sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (net4Sock < 0) {
        NETNATIVE_LOGE("create SOCK_DGRAM ipv4 failed: %{public}d", errno);
        return NETMANAGER_ERROR;
    }
    NETMANAGER_FDSAN_EXCHANGE(net4Sock, NETMANAGER_FDSAN_TAG);
    int32_t ioRet = ioctl(net4Sock, SIOCSIFNAME, &ifr);
    NETMANAGER_FDSAN_CLOSE(net4Sock, NETMANAGER_FDSAN_TAG);
    if (ioRet < 0) {
        NETNATIVE_LOGE("ioctl failed errno: %{public}d", errno);
        return NETMANAGER_ERROR;
    }
    NETNATIVE_LOGI("Created PPP interface");
    return NETMANAGER_SUCCESS;
}

void MultiVpnManager::CreatePppFd(const std::string &ifName)
{
    if (strstr(ifName.c_str(), PPP_CARD_NAME) == NULL) {
        NETNATIVE_LOGE("CreatePppFd failed");
        return;
    }
    {
        std::lock_guard<std::mutex> autoLock(mutex_);
        multiVpnListeningName_ = ifName;
        PushPendingIfNameLocked(ifName);
    }
    StartMultiVpnInterfaceFdListen();
}

void MultiVpnManager::ClearPppFd(const std::string &connectName)
{
    if (strstr(connectName.c_str(), L2TP_NAME) == NULL ||
        connectName.substr(0, strlen(L2TP_NAME)) != L2TP_NAME) {
        NETNATIVE_LOGE("ClearPppFd failed, not valid l2tp connection");
        return;
    }
    std::string ifNameId = connectName.substr(strlen(L2TP_NAME));
    if (ifNameId.empty()) {
        NETNATIVE_LOGE("ClearPppFd failed, no ifNameId");
        return;
    }
    for (char c : ifNameId) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            NETNATIVE_LOGE("ClearPppFd failed, invalid ifNameId");
            return;
        }
    }
    std::string ifName = PPP_CARD_NAME + ifNameId;
    DestroyMultiVpnFd(ifName);
}

int32_t MultiVpnManager::CreateMultiTunInterface(const std::string &ifName)
{
    std::unique_lock<std::mutex> autoLock(mutex_);
    int32_t multiVpnFd = -1;
    if (GetMultiVpnFd(ifName, multiVpnFd) != NETMANAGER_SUCCESS) {
        return NETMANAGER_ERROR;
    }
    ifreq ifr = {};
    if (InitIfreq(ifr, ifName) != NETMANAGER_SUCCESS) {
        return NETMANAGER_ERROR;
    }

    ifr.ifr_flags = IFF_TUN | IFF_NO_PI;
    // LCOV_EXCL_START
    if (ioctl(multiVpnFd, TUNSETIFF, &ifr) < 0) {
        NETNATIVE_LOGE("multi tun set iff error: %{public}d", errno);
        NETMANAGER_FDSAN_CLOSE(multiVpnFd, NETMANAGER_FDSAN_TAG);
        multiVpnFdMap_.erase(ifName);
        return NETMANAGER_ERROR;
    }
    // LCOV_EXCL_STOP
    multiVpnListeningName_ = ifName;
    autoLock.unlock();
    StartMultiVpnInterfaceFdListen();
    return NETMANAGER_SUCCESS;
}

int32_t MultiVpnManager::GetMultiVpnFd(const std::string &ifName, int32_t &multiVpnFd)
{
    auto it = multiVpnFdMap_.find(ifName);
    if (it != multiVpnFdMap_.end()) {
        NETNATIVE_LOGE("ifName already exist");
        multiVpnFd = it->second.load();
        return NETMANAGER_SUCCESS;
    }
    if (strstr(ifName.c_str(), PPP_CARD_NAME) != NULL) {
        multiVpnFd = open(PPP_DEVICE_PATH, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    } else if ((strstr(ifName.c_str(), MULTI_TUN_CARD_NAME) != NULL) ||
        (strstr(ifName.c_str(), INNER_CHL_NAME) != NULL)) {
        multiVpnFd = open(TUN_DEVICE_PATH, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    } else {
        NETNATIVE_LOGE("GetMultiVpnFd faild, IfName err");
        return NETMANAGER_ERROR;
    }
    // LCOV_EXCL_START
    if (multiVpnFd < 0) {
        NETNATIVE_LOGE("open virtual device failed: %{public}d", errno);
        return NETMANAGER_ERROR;
    }
    // LCOV_EXCL_STOP
    NETMANAGER_FDSAN_EXCHANGE(multiVpnFd, NETMANAGER_FDSAN_TAG);
    multiVpnFdMap_[ifName] = multiVpnFd;
    return NETMANAGER_SUCCESS;
}

void MultiVpnManager::PushPendingIfNameLocked(const std::string &ifName)
{
    if (std::find(pendingIfNames_.begin(), pendingIfNames_.end(), ifName) == pendingIfNames_.end()) {
        pendingIfNames_.push_back(ifName);
    }
}

std::string MultiVpnManager::ReceiveClientRequest(int32_t clientFd)
{
    constexpr int32_t CLIENT_REQUEST_TIMEOUT_MS = 100;
    pollfd pfd = {};
    pfd.fd = clientFd;
    pfd.events = POLLIN;
    int32_t ret = poll(&pfd, 1, CLIENT_REQUEST_TIMEOUT_MS);
    if (ret <= 0 || (static_cast<unsigned short>(pfd.revents) & POLLIN) == 0) {
        return "";
    }
    char buf[IFNAMSIZ] = {0};
    ssize_t len = recv(clientFd, buf, sizeof(buf) - 1, 0);
    if (len <= 0) {
        return "";
    }
    if (len == sizeof(buf) - 1) {
        char extra = 0;
        if (recv(clientFd, &extra, 1, MSG_DONTWAIT | MSG_PEEK) > 0) {
            NETNATIVE_LOGE("client request too long, reject");
            return "";
        }
    }
    for (ssize_t i = 0; i < len; i++) {
        if (!isalnum(static_cast<unsigned char>(buf[i])) && buf[i] != '-' && buf[i] != '_') {
            return "";
        }
    }
    return std::string(buf);
}

void MultiVpnManager::SetVpnRemoteAddress(const std::string &remoteIp)
{
    std::lock_guard<std::mutex> autoLock(mutex_);
    remoteIpv4Addr_ = remoteIp;
}

int32_t MultiVpnManager::DestroyMultiVpnFd(const std::string &ifName)
{
    int32_t stopFd = -1;
    {
        std::lock_guard<std::mutex> autoLock(mutex_);
        if (strstr(ifName.c_str(), PPP_CARD_NAME) == NULL &&
            strstr(ifName.c_str(), MULTI_TUN_CARD_NAME) == NULL &&
            strstr(ifName.c_str(), INNER_CHL_NAME) == NULL) {
            NETNATIVE_LOGE("DestroyMultiVpnFd faild, IfName err");
            return NETMANAGER_ERROR;
        }
        auto it = multiVpnFdMap_.find(ifName);
        if (it == multiVpnFdMap_.end()) {
            NETNATIVE_LOGE("ifName not exist");
            return NETMANAGER_ERROR;
        }
        pendingIfNames_.erase(std::remove(pendingIfNames_.begin(), pendingIfNames_.end(), ifName),
            pendingIfNames_.end());
        auto multiVpnFd = it->second.load();
        if (multiVpnFd >= 0) {
            NETMANAGER_FDSAN_CLOSE(multiVpnFd, NETMANAGER_FDSAN_TAG);
        }
        multiVpnFdMap_.erase(it);
        if (multiVpnFdMap_.empty() && pendingIfNames_.empty()) {
            stopFd = multiVpnStopFd_;
        }
    }
    if (stopFd >= 0) {
        uint64_t one = 1;
        (void)write(stopFd, &one, sizeof(one));
    }
    return NETMANAGER_SUCCESS;
}

void MultiVpnManager::ResetMultiVpnFdListenLocked()
{
    multiVpnListeningFlag_ = false;
    if (multiVpnStopFd_ >= 0) {
        NETMANAGER_FDSAN_CLOSE(multiVpnStopFd_, NETMANAGER_FDSAN_TAG);
        multiVpnStopFd_ = -1;
    }
}

bool MultiVpnManager::TryStopMultiVpnFdListenLocked()
{
    if (!multiVpnFdMap_.empty() || !pendingIfNames_.empty()) {
        return false;
    }
    ResetMultiVpnFdListenLocked();
    return true;
}

void MultiVpnManager::StartMultiVpnInterfaceFdListen()
{
    {
        std::lock_guard<std::mutex> autoLock(mutex_);
        if (multiVpnListeningFlag_) {
            NETNATIVE_LOGI("MultiVpnInterface fd is listening...");
            return;
        }
        int32_t efd = eventfd(0, EFD_CLOEXEC);
        // LCOV_EXCL_START
        if (efd < 0) {
            NETNATIVE_LOGE("create eventfd error: %{public}d", errno);
            return;
        }
        NETMANAGER_FDSAN_EXCHANGE(efd, NETMANAGER_FDSAN_TAG);
        if (multiVpnStopFd_ >= 0) {
            NETMANAGER_FDSAN_CLOSE(multiVpnStopFd_, NETMANAGER_FDSAN_TAG);
        }
        // LCOV_EXCL_STOP
        multiVpnStopFd_ = efd;
        multiVpnListeningFlag_ = true;
    }
    NETNATIVE_LOGI("StartMultiVpnInterfaceFdListen...");
    std::thread t([sp = shared_from_this()]() { sp->StartMultiVpnSocketListen(); });
    pthread_setname_np(t.native_handle(), "unix_socket_multivpnfd");
    t.detach();
}

void MultiVpnManager::StartMultiVpnSocketListen()
{
    NETNATIVE_LOGI("StartMultiVpnSocketListen...");
    int32_t serverfd = GetControlSocket("multivpnfd");
    if (serverfd >= 0 && NETMANAGER_FDSAN_GET_OWNER_TAG(serverfd) == 0) {
        NETMANAGER_FDSAN_EXCHANGE(serverfd, NETMANAGER_FDSAN_TAG);
    }
    if (serverfd < 0) {
        NETNATIVE_LOGE("get control socket error: %{public}d", errno);
        std::lock_guard<std::mutex> autoLock(mutex_);
        ResetMultiVpnFdListenLocked();
        return;
    }
    // LCOV_EXCL_START
    if (listen(serverfd, MAX_UNIX_SOCKET_CLIENT) < 0) {
        NETMANAGER_FDSAN_CLOSE(serverfd, NETMANAGER_FDSAN_TAG);
        NETNATIVE_LOGE("listen socket error: %{public}d", errno);
        std::lock_guard<std::mutex> autoLock(mutex_);
        ResetMultiVpnFdListenLocked();
        return;
    }

    int32_t stopFd = -1;
    {
        std::lock_guard<std::mutex> autoLock(mutex_);
        stopFd = multiVpnStopFd_;
    }
    if (stopFd < 0) {
        return;
    }

    sockaddr_in clientAddr;
    socklen_t len = sizeof(clientAddr);
    pollfd fds[2] = {{serverfd, POLLIN, 0}, {stopFd, POLLIN, 0}};
    while (true) {
        int32_t ret = poll(fds, 2, -1);
        if (ret < 0) {
            if (errno == EINTR) {
                continue;
            }
            NETNATIVE_LOGE("poll error: %{public}d", errno);
            usleep(10000);
            continue;
        }
        if (static_cast<unsigned short>(fds[1].revents) & POLLIN) {
            eventfd_t val = 0;
            (void)read(stopFd, &val, sizeof(val));
            std::lock_guard<std::mutex> autoLock(mutex_);
            if (TryStopMultiVpnFdListenLocked()) {
                NETNATIVE_LOGI("multivpnfd listener exit");
                return;
            }
            continue;
        }
        if ((static_cast<unsigned short>(fds[0].revents) & POLLIN) == 0) {
            continue;
        }
        int32_t clientFd = accept(serverfd, reinterpret_cast<sockaddr *>(&clientAddr), &len);
        if (clientFd >= 0) {
            NETMANAGER_FDSAN_EXCHANGE(clientFd, NETMANAGER_FDSAN_TAG);
        }
        if (clientFd < 0) {
            if (errno == EINTR) {
                continue;
            }
            NETNATIVE_LOGE("accept socket error: %{public}d", errno);
            usleep(10000);
            continue;
        }

        int32_t peerUid = -1;
        if (!CommonUtils::IsTrustedVpnFdClient(clientFd, peerUid)) {
            NETNATIVE_LOGE("reject unauthorized multivpnfd client, peer uid: %{public}d", peerUid);
            NETMANAGER_FDSAN_CLOSE(clientFd, NETMANAGER_FDSAN_TAG);
            continue;
        }

        HandleMultiVpnClientRequest(clientFd);
        NETMANAGER_FDSAN_CLOSE(clientFd, NETMANAGER_FDSAN_TAG);
    }
    // LCOV_EXCL_STOP
}

// LCOV_EXCL_START
void MultiVpnManager::HandleMultiVpnClientRequest(int32_t clientFd)
{
    std::string requestedIfName = ReceiveClientRequest(clientFd);
    std::lock_guard<std::mutex> autoLock(mutex_);
    if (!requestedIfName.empty()) {
        auto it = multiVpnFdMap_.find(requestedIfName);
        if (it == multiVpnFdMap_.end()) {
            NETNATIVE_LOGE("requested ifName %{public}s not exist", requestedIfName.c_str());
            return;
        }
        SendVpnInterfaceFdToClient(clientFd, it->second.load());
        return;
    }

    std::string ifName = multiVpnListeningName_;
    if (!pendingIfNames_.empty()) {
        ifName = pendingIfNames_.front();
        pendingIfNames_.pop_front();
    }
    int32_t multiVpnFd = -1;
    if (GetMultiVpnFd(ifName, multiVpnFd) == NETMANAGER_SUCCESS) {
        SendVpnInterfaceFdToClient(clientFd, multiVpnFd);
    }
}
// LCOV_EXCL_STOP

void MultiVpnManager::SetXfrmPhyIfName(const std::string &phyName)
{
    std::lock_guard<std::mutex> autoLock(mutex_);
    phyName_ = phyName;
}

int32_t MultiVpnManager::SetVpnCallMode(const std::string &message)
{
    if (message.empty()) {
        NETNATIVE_LOGE("message is empty");
        return NETMANAGER_ERROR;
    }
    return nmd::RouteManager::SetVpnCallMode(message);
}

int32_t MultiVpnManager::SetVpnAddressIPv6(const std::string &ifName, const std::string &vpnAddr, int32_t prefix)
{
    if (prefix < 0 || prefix > IPV6_MAX_LENGTH) {
        NETNATIVE_LOGE("ipv6 prefix: %{public}d error", prefix);
        return NETMANAGER_ERROR;
    }

    std::atomic_int net6Sock = socket(AF_INET6, SOCK_DGRAM, 0);
    if (net6Sock < 0) {
        NETNATIVE_LOGE("create SOCK_DGRAM ipv6 failed: %{public}d", errno);
        return NETMANAGER_ERROR;
    }
    NETMANAGER_FDSAN_EXCHANGE(net6Sock, NETMANAGER_FDSAN_TAG);

    ifreq ifr = {};
    if (InitIfreq(ifr, ifName) != NETMANAGER_SUCCESS) {
        NETMANAGER_FDSAN_CLOSE(net6Sock, NETMANAGER_FDSAN_TAG);
        return NETMANAGER_ERROR;
    }

    int32_t ifindex = 0;
    if (ioctl(net6Sock, SIOCGIFINDEX, &ifr) < 0) {
        NETNATIVE_LOGE("get ifindex failed: %{public}d", errno);
        NETMANAGER_FDSAN_CLOSE(net6Sock, NETMANAGER_FDSAN_TAG);
        return NETMANAGER_ERROR;
    }
// LCOV_EXCL_START
    ifindex = ifr.ifr_ifindex;

    struct in6_ifreq ifr6 = {};
    ifr6.ifr6_prefixlen = static_cast<uint32_t>(prefix);
    ifr6.ifr6_ifindex = ifindex;

    if (inet_pton(AF_INET6, vpnAddr.c_str(), &ifr6.ifr6_addr) != 1) {
        NETNATIVE_LOGE("inet_pton ipv6 address failed");
        NETMANAGER_FDSAN_CLOSE(net6Sock, NETMANAGER_FDSAN_TAG);
        return NETMANAGER_ERROR;
    }

    if (ioctl(net6Sock, SIOCSIFADDR, &ifr6) < 0) {
        NETNATIVE_LOGE("ioctl set ipv6 address failed: %{public}d", errno);
        NETMANAGER_FDSAN_CLOSE(net6Sock, NETMANAGER_FDSAN_TAG);
        return NETMANAGER_ERROR;
    }

    int32_t ret = SetVpnUp(ifName, true);
    NETMANAGER_FDSAN_CLOSE(net6Sock, NETMANAGER_FDSAN_TAG);

    if (ret != NETMANAGER_SUCCESS) {
        NETNATIVE_LOGE("SetVpnUp failed after setting ipv6 address");
        return ret;
    }

    NETNATIVE_LOGI("set ipv6 address success");
    return NETMANAGER_SUCCESS;
}
// LCOV_EXCL_STOP

int32_t MultiVpnManager::SetVpnAddressIPv4(const std::string &ifName, const std::string &vpnAddr, int32_t prefix)
{
    if (prefix <= 0 || prefix > NET_MASK_MAX_LENGTH) {
        NETNATIVE_LOGE("ipv4 prefix: %{public}d error", prefix);
        return NETMANAGER_ERROR;
    }
    ifreq ifr = {};
    if (InitIfreq(ifr, ifName) != NETMANAGER_SUCCESS) {
        return NETMANAGER_ERROR;
    }
// LCOV_EXCL_START
    std::atomic_int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        NETNATIVE_LOGE("create SOCK_DGRAM ipv4 failed: %{public}d", errno);
        return NETMANAGER_ERROR;
    }
    NETMANAGER_FDSAN_EXCHANGE(sock, NETMANAGER_FDSAN_TAG);

    int32_t ret = ConfigureVpnIpv4Address(ifName, sock, ifr, vpnAddr, prefix);
    if (ret != NETMANAGER_SUCCESS) {
        NETMANAGER_FDSAN_CLOSE(sock, NETMANAGER_FDSAN_TAG);
        return ret;
    }

    ret = SetVpnUp(ifName, false);
    NETMANAGER_FDSAN_CLOSE(sock, NETMANAGER_FDSAN_TAG);

    if (ret != NETMANAGER_SUCCESS) {
        NETNATIVE_LOGE("SetVpnUp failed after setting ipv4 address");
        return ret;
    }

    NETNATIVE_LOGI("set ipv4 address success");
    return NETMANAGER_SUCCESS;
}
// LCOV_EXCL_STOP

// LCOV_EXCL_START
int32_t MultiVpnManager::ConfigureVpnIpv4Address(const std::string &ifName, std::atomic_int &sock, ifreq &ifr,
                                                 const std::string &vpnAddr, int32_t prefix)
{
    in_addr ipv4Addr = {};
    if (inet_aton(vpnAddr.c_str(), &ipv4Addr) == 0) {
        NETNATIVE_LOGE("addr inet_aton error");
        return NETMANAGER_ERROR;
    }

    auto sin = reinterpret_cast<sockaddr_in *>(&ifr.ifr_addr);
    sin->sin_family = AF_INET;
    sin->sin_addr = ipv4Addr;
    if (ioctl(sock, SIOCSIFADDR, &ifr) < 0) {
        NETNATIVE_LOGE("ioctl set ipv4 address failed: %{public}d", errno);
        return NETMANAGER_ERROR;
    }

    if (AddVpnRemoteAddress(ifName, sock, ifr) != NETMANAGER_SUCCESS) {
        return NETMANAGER_ERROR;
    }

    in_addr_t mask = prefix ? (~0 << (NET_MASK_MAX_LENGTH - prefix)) : 0;
    sin = reinterpret_cast<sockaddr_in *>(&ifr.ifr_netmask);
    sin->sin_family = AF_INET;
    sin->sin_addr.s_addr = htonl(mask);
    if (ioctl(sock, SIOCSIFNETMASK, &ifr) < 0) {
        NETNATIVE_LOGE("ioctl set ip mask failed: %{public}d", errno);
        return NETMANAGER_ERROR;
    }
    return NETMANAGER_SUCCESS;
}
// LCOV_EXCL_STOP
} // namespace NetManagerStandard
} // namespace OHOS
