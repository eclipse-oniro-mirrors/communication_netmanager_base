/*
 * Copyright (c) 2021-2024 Huawei Device Co., Ltd.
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

#include <charconv>
#include "common_event_support.h"

#include "broadcast_manager.h"
#include "event_report.h"
#include "net_conn_service_iface.h"
#include "net_manager_constants.h"
#include "net_mgr_log_wrapper.h"
#include "net_stats_client.h"
#include "netmanager_base_common_utils.h"
#include "netsys_controller.h"
#include "portal_capability.h"
#include "network.h"
#include "route_utils.h"
#include "securec.h"
#include "ffrt.h"

using namespace OHOS::NetManagerStandard::CommonUtils;

namespace OHOS {
namespace NetManagerStandard {
namespace {
// hisysevent error messgae
constexpr const char *ERROR_MSG_CREATE_PHYSICAL_NETWORK_FAILED = "Create physical network failed, net id:";
constexpr const char *ERROR_MSG_CREATE_VIRTUAL_NETWORK_FAILED = "Create virtual network failed, net id:";
constexpr const char *ERROR_MSG_ADD_NET_INTERFACE_FAILED = "Add network interface failed";
constexpr const char *ERROR_MSG_REMOVE_NET_INTERFACE_FAILED = "Remove network interface failed";
constexpr const char *ERROR_MSG_DELETE_NET_IP_ADDR_FAILED = "Delete network ip address failed";
constexpr const char *ERROR_MSG_ADD_NET_IP_ADDR_FAILED = "Add network ip address failed";
constexpr const char *ERROR_MSG_REMOVE_NET_ROUTES_FAILED = "Remove network routes failed";
constexpr const char *ERROR_MSG_ADD_NET_ROUTES_FAILED = "Add network routes failed";
constexpr const char *ERROR_MSG_UPDATE_NET_ROUTES_FAILED = "Update netlink routes failed,routes list is empty";
constexpr const char *ERROR_MSG_SET_NET_RESOLVER_FAILED = "Set network resolver config failed";
constexpr const char *ERROR_MSG_UPDATE_NET_DNSES_FAILED = "Update netlink dns failed,dns list is empty";
constexpr const char *ERROR_MSG_SET_NET_MTU_FAILED = "Set netlink interface mtu failed";
constexpr const char *ERROR_MSG_SET_NET_TCP_BUFFER_SIZE_FAILED = "Set netlink tcp buffer size failed";
constexpr const char *ERROR_MSG_UPDATE_STATS_CACHED = "force update kernel map stats cached failed";
constexpr const char *ERROR_MSG_SET_DEFAULT_NETWORK_FAILED = "Set default network failed";
constexpr const char *ERROR_MSG_CLEAR_DEFAULT_NETWORK_FAILED = "Clear default network failed";
constexpr const char *LOCAL_ROUTE_NEXT_HOP = "0.0.0.0";
constexpr const char *LOCAL_ROUTE_IPV6_DESTINATION = "::";
constexpr const char *INVALID_IPV4 = "0.0.0.0";
constexpr const char *INVALID_IPV6 = "::";
constexpr int32_t BATCH_ROUTE_THRESHOLD = 1024;
constexpr int32_t DETECTION_RESULT_WAIT_MS = 3 * 1000;
constexpr int32_t LAST_DETECTION_LAPSE_MS = 2000;
constexpr int32_t ERRNO_EADDRNOTAVAIL = -99;
constexpr int32_t MAX_IPV4_DNS_NUM = 5;
constexpr int32_t MAX_IPV6_DNS_NUM = 2;
constexpr int32_t MAX_ROUTE_ADDRESS_LENGTH = 4096;
constexpr int32_t MAX_IPV6_PREFIX_LENGTH = 128;
// Keys of the parameters carried by the connectivity change common event.
constexpr const char *NET_PARAM_KEY_NET_TYPE = "NetType";
constexpr const char *NET_PARAM_KEY_IS_SUPPORT_INTERNET = "isSupportInternet";
constexpr const char *NET_PARAM_KEY_IS_INTERNAL_DEFAULT = "isInternalDefault";
struct DnsConfig {
    std::vector<std::string> servers;
    std::vector<std::string> domains;
    std::stringstream log;
    int32_t ipv4Count = 0;
    int32_t ipv6Count = 0;
};

bool IsInvalidDnsAddress(const INetAddr &dns)
{
    return dns.address_.empty() || dns.address_ == INVALID_IPV4 || dns.address_ == INVALID_IPV6;
}

void AddDnsLog(const std::string &address, DnsConfig &config)
{
    config.log << '[' << CommonUtils::ToAnonymousIp(address).c_str() << ']';
}

void AddIpv4DnsServer(const INetAddr &dns, DnsConfig &config)
{
    if (config.ipv4Count++ >= MAX_IPV4_DNS_NUM) {
        return;
    }
    config.servers.emplace_back(dns.address_);
    AddDnsLog(dns.address_, config);
}

void AddIpv6DnsServer(const INetAddr &dns, const std::string &ifaceName, DnsConfig &config)
{
    if (config.ipv6Count++ >= MAX_IPV6_DNS_NUM) {
        return;
    }
    std::string finalAddress = dns.address_;
    if (CommonUtils::IsIPv6LinkLocal(finalAddress) && finalAddress.find('%') == std::string::npos &&
        !ifaceName.empty()) {
        finalAddress += "%" + ifaceName;
    }
    config.servers.emplace_back(finalAddress);
    AddDnsLog(dns.address_, config);
}

void AddDnsServer(const INetAddr &dns, const std::string &ifaceName, DnsConfig &config)
{
    auto dnsFamily = GetAddrFamily(dns.address_);
    if (dns.type_ == INetAddr::IPV4 || dnsFamily == AF_INET) {
        AddIpv4DnsServer(dns, config);
        return;
    }
    if (dns.type_ == INetAddr::IPV6 || dnsFamily == AF_INET6) {
        AddIpv6DnsServer(dns, ifaceName, config);
        return;
    }
    config.servers.emplace_back(dns.address_);
    AddDnsLog(dns.address_, config);
    NETMGR_LOG_W("unknown dns.type_");
}

void CollectDnsConfig(const NetLinkInfo &netLinkInfo, bool includeSearchDomains, DnsConfig &config)
{
    for (const auto &dns : netLinkInfo.dnsList_) {
        if (IsInvalidDnsAddress(dns)) {
            continue;
        }
        // Keep the historical host-name collection semantics for all
        // suppliers. VPN online update additionally carries search domains in
        // NetLinkInfo::domain_.
        config.domains.emplace_back(dns.hostName_);
        AddDnsServer(dns, netLinkInfo.ifaceName_, config);
    }
    if (!includeSearchDomains) {
        return;
    }
    std::istringstream domainStream(netLinkInfo.domain_);
    std::string domain;
    while (domainStream >> domain) {
        config.domains.emplace_back(domain);
    }
}

enum SocketDestroyType {
    DESTROY_DEFAULT_CELLULAR,
    DESTROY_SPECIAL_CELLULAR,
    DESTROY_DEFAULT,
};
} // namespace

Network::Network(int32_t netId, uint32_t supplierId, NetBearType bearerType,
                 const std::shared_ptr<NetConnEventHandler> &eventHandler)
    : netId_(netId),
      supplierId_(supplierId),
      netSupplierType_(bearerType),
      eventHandler_(eventHandler)
{
}

Network::~Network()
{
    StopNetDetection();
}

int32_t Network::GetNetId() const
{
    return netId_;
}

uint32_t Network::GetSupplierId() const
{
    return supplierId_;
}

bool Network::operator==(const Network &network) const
{
    return netId_ == network.netId_;
}

bool Network::UpdateBasicNetwork(bool isAvailable_)
{
    NETMGR_LOG_D("Enter UpdateBasicNetwork");
    if (isAvailable_) {
        if (netSupplierType_ == BEARER_VPN) {
            return CreateVirtualNetwork();
        }
        return CreateBasicNetwork();
    } else {
        if (netSupplierType_ == BEARER_VPN) {
            return ReleaseVirtualNetwork();
        }
        StopNat464Service();
        return ReleaseBasicNetwork();
    }
}

bool Network::CreateBasicNetwork()
{
    NETMGR_LOG_D("Enter CreateBasicNetwork");
    if (!isPhyNetCreated_) {
        NETMGR_LOG_D("Create physical network");
        // Create a physical network
        if (NetsysController::GetInstance().NetworkCreatePhysical(netId_, 0) != NETMANAGER_SUCCESS) {
            std::string errMsg = std::string(ERROR_MSG_CREATE_PHYSICAL_NETWORK_FAILED).append(std::to_string(netId_));
            SendSupplierFaultHiSysEvent(FAULT_CREATE_PHYSICAL_NETWORK_FAILED, errMsg);
            return false;
        }
        NetsysController::GetInstance().CreateNetworkCache(netId_);
        isPhyNetCreated_ = true;
    }
    return true;
}

bool Network::CreateVirtualNetwork()
{
    NETMGR_LOG_D("Enter create virtual network");
    if (!isVirtualCreated_) {
        // Create a virtual network here
        std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
        bool hasDns = netLinkInfo_.dnsList_.size() ? true : false;
        lock.unlock();
        if (NetsysController::GetInstance().NetworkCreateVirtual(netId_, hasDns) != NETMANAGER_SUCCESS) {
            std::string errMsg = std::string(ERROR_MSG_CREATE_VIRTUAL_NETWORK_FAILED).append(std::to_string(netId_));
            SendSupplierFaultHiSysEvent(FAULT_CREATE_VIRTUAL_NETWORK_FAILED, errMsg);
            return false;
        }
        NetsysController::GetInstance().CreateNetworkCache(netId_, true);
        isVirtualCreated_ = true;
    }
    return true;
}

bool Network::IsIfaceNameInUse()
{
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    return NetConnServiceIface().IsIfaceNameInUse(netLinkInfo_.ifaceName_, netId_);
}

void Network::ReleaseRouteList(NetLinkInfo &netLinkInfoBck)
{
    for (const auto &inetAddr : netLinkInfoBck.netAddrList_) {
        int32_t prefixLen = inetAddr.prefixlen_ == 0 ? Ipv4PrefixLen(inetAddr.netMask_) : inetAddr.prefixlen_;
        NetsysController::GetInstance().DelInterfaceAddress(netLinkInfoBck.ifaceName_, inetAddr.address_, prefixLen);
    }
    for (const auto &route : netLinkInfoBck.routeList_) {
        if (route.destination_.address_ != LOCAL_ROUTE_NEXT_HOP &&
            route.destination_.address_ != LOCAL_ROUTE_IPV6_DESTINATION) {
            auto family = GetAddrFamily(route.destination_.address_);
            std::string nextHop = (family == AF_INET6) ? "" : LOCAL_ROUTE_NEXT_HOP;
            if (!IsAddressValid(route)) {
                continue;
            }
            auto destAddress = route.destination_.address_ + "/" + std::to_string(route.destination_.prefixlen_);
            NetsysController::GetInstance().NetworkRemoveRoute(LOCAL_NET_ID, route.iface_, destAddress, nextHop);
        }
    }
    isNeedResume_ = false;
}

bool Network::ReleaseBasicNetwork()
{
    if (!isPhyNetCreated_) {
        NETMGR_LOG_E("physical network has not created");
        return true;
    }
    NETMGR_LOG_D("Destroy physical network");
    StopNetDetection();
    NETMGR_LOG_D("ReleaseBasicNetwork supplierId %{public}u, netId %{public}d",
        supplierId_, netId_);
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    NetLinkInfo netLinkInfoBck = netLinkInfo_;
    lock.unlock();
    if (!IsIfaceNameInUse() || isNeedResume_) {
        ReleaseRouteList(netLinkInfoBck);
    } else {
        int socketType = SocketDestroyType::DESTROY_DEFAULT;
        if (isInternalDefault_) {
            socketType = SocketDestroyType::DESTROY_SPECIAL_CELLULAR;
        } else if (netSupplierType_ == BEARER_CELLULAR) {
            socketType = SocketDestroyType::DESTROY_DEFAULT_CELLULAR;
        }
        for (const auto &inetAddr : netLinkInfoBck.netAddrList_) {
            int32_t prefixLen = inetAddr.prefixlen_ == 0 ? Ipv4PrefixLen(inetAddr.netMask_) : inetAddr.prefixlen_;
            NetsysController::GetInstance().DelInterfaceAddress(netLinkInfoBck.ifaceName_, inetAddr.address_,
                                                                prefixLen, socketType);
        }
    }
    for (const auto &route : netLinkInfoBck.routeList_) {
        if (!IsAddressValid(route)) {
            continue;
        }
        auto destAddress = route.destination_.address_ + "/" + std::to_string(route.destination_.prefixlen_);
        NetsysController::GetInstance().NetworkRemoveRoute(netId_, route.iface_, destAddress,
                                                           route.gateway_.address_);
    }
    NetsysController::GetInstance().NetworkRemoveInterface(netId_, netLinkInfoBck.ifaceName_);
    NetsysController::GetInstance().NetworkDestroy(netId_);
    NetsysController::GetInstance().DestroyNetworkCache(netId_);
    std::unique_lock<std::shared_mutex> wlock(netLinkInfoMutex_);
    netLinkInfo_.Initialize();
    isPhyNetCreated_ = false;
    return true;
}

bool Network::ReleaseVirtualNetwork()
{
    NETMGR_LOG_D("Enter release virtual network");
    if (isVirtualCreated_) {
        std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
        NetLinkInfo netLinkInfoBck = netLinkInfo_;
        lock.unlock();
        for (const auto &inetAddr : netLinkInfoBck.netAddrList_) {
            int32_t prefixLen = inetAddr.prefixlen_;
            if (prefixLen == 0) {
                prefixLen = Ipv4PrefixLen(inetAddr.netMask_);
            }
            NetsysController::GetInstance().DelInterfaceAddress(
                netLinkInfoBck.ifaceName_, inetAddr.address_, prefixLen);
        }
        NetsysController::GetInstance().NetworkRemoveInterface(netId_, netLinkInfoBck.ifaceName_);
        NetsysController::GetInstance().NetworkDestroy(netId_, true);
        NetsysController::GetInstance().DestroyNetworkCache(netId_, true);
        std::unique_lock<std::shared_mutex> wlock(netLinkInfoMutex_);
        netLinkInfo_.Initialize();
        isVirtualCreated_ = false;
    }
    return true;
}

bool Network::IsValidIpRoute(const INetAddr &destination, const std::string &nextHop)
{
    std::string ip;
    auto pos = destination.address_.find("/");
    if (pos != std::string::npos) {
        ip = destination.address_.substr(0, pos);
    } else {
        ip = destination.address_;
    }
    auto family = GetAddrFamily(ip);
    if (family == AF_INET) {
        return IsValidIPV4(ip) && (IsValidIPV4(nextHop) || nextHop.empty());
    } else if (family == AF_INET6) {
        if (pos != std::string::npos) {
            std::string prefixStr = destination.address_.substr(pos + 1);
            int prefix = -1;
            auto result = std::from_chars(prefixStr.data(), prefixStr.data() + prefixStr.size(), prefix);
            if (result.ec != std::errc()) {
                return false;
            }
            return (IsValidIPV6(ip) && prefix > 0 && prefix <= MAX_IPV6_PREFIX_LENGTH &&
                    (IsValidIPV6(nextHop) || nextHop.empty()));
        } else {
            return IsValidIPV6(ip) && (IsValidIPV6(nextHop) || nextHop.empty());
        }
    } else {
        return false;
    }
}

void Network::UpdateNetLinkInfoLinkType(const NetLinkInfo &netLinkInfo)
{
    NetLinkInfo tmpNetLinkInfo = netLinkInfo;
    bool hasIpv4 = false;
    bool hasIpv6 = false;
    bool validIpv4Route = false;
    bool validIpv6Route = false;
    for (const auto &route : tmpNetLinkInfo.routeList_) {
        auto family = GetAddrFamily(route.destination_.address_);
        if (IsValidIpRoute(route.destination_, route.gateway_.address_)) {
            if (family == AF_INET) {
                validIpv4Route = true;
            }
            if (family == AF_INET6) {
                validIpv6Route = true;
            }
        }
        if (validIpv4Route && validIpv6Route) {
            break;
        }
    }
    for (const auto &addr : tmpNetLinkInfo.netAddrList_) {
        auto family = GetAddrFamily(addr.address_);
        if (family == AF_INET && validIpv4Route) {
            hasIpv4 = true;
        }
        if (family == AF_INET6 && validIpv6Route && CommonUtils::IsUsableGlobalIpv6Addr(addr.address_)) {
            hasIpv6 = true;
        }
        if (hasIpv4 && hasIpv6) {
            break;
        }
    }
    tmpNetLinkInfo.isIpv4LinkValid_ = hasIpv4;
    tmpNetLinkInfo.isIpv6LinkValid_ = hasIpv6;
    std::unique_lock<std::shared_mutex> wlock(netLinkInfoMutex_);
    netLinkInfo_ = tmpNetLinkInfo;
}

bool Network::UpdateNetLinkInfo(const NetLinkInfo &netLinkInfo)
{
    NETMGR_LOG_D("update net link information process");
    UpdateStatsCached(netLinkInfo);
    bool updateSuccess = UpdateInterfaces(netLinkInfo);
    bool isIfaceNameInUse = NetConnServiceIface().IsIfaceNameInUse(netLinkInfo.ifaceName_, netId_);
    bool hasSameIpAddr = false;
    if (!isIfaceNameInUse || isSupportInternet_) {
        bool ipUpdateSuccess = true;
        hasSameIpAddr = UpdateIpAddrs(netLinkInfo, ipUpdateSuccess);
        updateSuccess = ipUpdateSuccess && updateSuccess;
    }
    updateSuccess = UpdateRoutes(netLinkInfo) && updateSuccess;
    updateSuccess = UpdateDns(netLinkInfo) && updateSuccess;
    updateSuccess = UpdateMtu(netLinkInfo) && updateSuccess;
    UpdateTcpBufferSize(netLinkInfo);
    UpdateNetLinkInfoLinkType(netLinkInfo);
    UpdateNat464Service();
    UpdateNetConnState(NET_CONN_STATE_CONNECTED);
    if (netSupplierType_ != BEARER_VPN && isSupportInternet_) {
        if (DelayStartDetectionForIpUpdate(hasSameIpAddr)) {
            return true;
        }
        StartNetDetection(true);
    }
    // Existing non-VPN suppliers treat UpdateNetLinkInfo as a best-effort
    // notification. Only VPN online updates need the data-plane error so the
    // caller can roll the transaction back.
    return netSupplierType_ == BEARER_VPN ? updateSuccess : true;
}

bool Network::DelayStartDetectionForIpUpdate(bool hasSameIpAddr)
{
    if (!hasSameIpAddr) {
        return false;
    }
    if ((netSupplierType_ != BEARER_CELLULAR && netSupplierType_ != BEARER_WIFI)) {
        return false;
    }
    std::shared_lock<std::shared_mutex> lockMonitor(netMonitorMutex_);
    if (netMonitor_ == nullptr || !netMonitor_->IsDetecting()) {
        return false;
    }
    uint64_t nowTime = CommonUtils::GetCurrentMilliSecond();
    std::string taskName = "DelayStartDetection";
    if ((nowTime - netMonitor_->GetLastDetectTime()) >= LAST_DETECTION_LAPSE_MS) {
        return false;
    }
    lockMonitor.unlock();
    NETMGR_LOG_I("UpdateNetLinkInfo: delay start detection");
    if (eventHandler_) {
        eventHandler_->RemoveTask(taskName);
        std::weak_ptr<Network> wp = shared_from_this();
        eventHandler_->PostAsyncTask(
            [wp] {
                auto sp = wp.lock();
                if (sp != nullptr) {
                    sp->StartNetDetection(true);
                }
            }, taskName, DETECTION_RESULT_WAIT_MS);
    }
    return true;
}

NetLinkInfo Network::GetNetLinkInfo() const
{
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    NetLinkInfo linkInfo = netLinkInfo_;
    if (netSupplierType_ == BEARER_VPN) {
        return linkInfo;
    }
    for (auto iter = linkInfo.routeList_.begin(); iter != linkInfo.routeList_.end();) {
        if (iter->destination_.address_ == LOCAL_ROUTE_NEXT_HOP ||
            iter->destination_.address_ == LOCAL_ROUTE_IPV6_DESTINATION) {
            ++iter;
            continue;
        }
        iter = linkInfo.routeList_.erase(iter);
    }
    return linkInfo;
}

HttpProxy Network::GetHttpProxy() const
{
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    return netLinkInfo_.httpProxy_;
}

std::string Network::GetIfaceName() const
{
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    return netLinkInfo_.ifaceName_;
}

std::string Network::GetIdent() const
{
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    return netLinkInfo_.ident_;
}

bool Network::UpdateInterfaces(const NetLinkInfo &newNetLinkInfo)
{
    NETMGR_LOG_D("Network UpdateInterfaces in.");
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    NetLinkInfo netLinkInfoBck = netLinkInfo_;
    lock.unlock();
    if (newNetLinkInfo.ifaceName_ == netLinkInfoBck.ifaceName_) {
        NETMGR_LOG_D("Network UpdateInterfaces out. same with before.");
        return true;
    }

    bool updateSuccess = true;
    // Call netsys to add and remove interface
    if (!newNetLinkInfo.ifaceName_.empty()) {
        int32_t ret = NetsysController::GetInstance().NetworkAddInterface(
            netId_, newNetLinkInfo.ifaceName_, netSupplierType_,
            netSupplierType_ == BEARER_VPN && newNetLinkInfo.isLocalNetworkRouted_);
        if (ret != NETMANAGER_SUCCESS) {
            SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_ADD_NET_INTERFACE_FAILED);
            updateSuccess = false;
        }
    }
    if (!netLinkInfoBck.ifaceName_.empty()) {
        int32_t ret = NetsysController::GetInstance().NetworkRemoveInterface(netId_, netLinkInfoBck.ifaceName_);
        if (ret != NETMANAGER_SUCCESS) {
            SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_REMOVE_NET_INTERFACE_FAILED);
            updateSuccess = false;
        }
    }
    std::unique_lock<std::shared_mutex> wlock(netLinkInfoMutex_);
    netLinkInfo_.ifaceName_ = newNetLinkInfo.ifaceName_;
    NETMGR_LOG_D("Network UpdateInterfaces out.");
    return updateSuccess;
}

bool Network::RemoveRouteByFamily(INetAddr::IpType addrFamily)
{
    bool updateSuccess = true;
    auto route = netLinkInfo_.routeList_.begin();
    while (route != netLinkInfo_.routeList_.end()) {
        if (route->destination_.type_ != addrFamily) {
            route++;
            continue;
        }
        if (!IsAddressValid(*route)) {
            route++;
            continue;
        }
        std::string destAddress =
            route->destination_.address_ + "/" + std::to_string(route->destination_.prefixlen_);
        if (NetsysController::GetInstance().NetworkRemoveRoute(netId_, route->iface_, destAddress,
            route->gateway_.address_) != NETMANAGER_SUCCESS) {
            updateSuccess = false;
        }
        route = netLinkInfo_.routeList_.erase(route);
    }
    return updateSuccess;
}

bool Network::UpdateIpAddrs(const NetLinkInfo &newNetLinkInfo)
{
    bool updateSuccess = true;
    return UpdateIpAddrs(newNetLinkInfo, updateSuccess);
}

bool Network::UpdateIpAddrs(const NetLinkInfo &newNetLinkInfo, bool &updateSuccess)
{
    // netLinkInfo_ represents the old, netLinkInfo represents the new
    // Preserve VPN data-plane continuity while replacing an address. Add the
    // new VPN address before removing the old one so the interface never has
    // an empty address family during an online update. The normal add pass is
    // still required for same-address prefix changes and as a fallback when
    // the best-effort pre-add cannot be completed.
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    NetLinkInfo netLinkInfoBck = netLinkInfo_;
    lock.unlock();
    if (netSupplierType_ == BEARER_VPN && !netLinkInfoBck.netAddrList_.empty() &&
        !HandleUpdateIpAddrs(newNetLinkInfo)) {
        NETMGR_LOG_W("Pre-add new VPN addresses failed, continue with normal replacement");
    }
    bool hasSameIpv4Addr = false;
    bool hasSameIpv6Addr = false;
    NETMGR_LOG_I("UpdateIpAddrs, old ip addrs size: [%{public}zu]", netLinkInfoBck.netAddrList_.size());
    for (const auto &inetAddr : netLinkInfoBck.netAddrList_) {
        auto family = GetAddrFamily(inetAddr.address_);
        if (newNetLinkInfo.HasNetAddr(inetAddr)) {
            if (family == AF_INET) {
                hasSameIpv4Addr = true;
            } else if (family == AF_INET6) {
                hasSameIpv6Addr = true;
            }
            NETMGR_LOG_W("Same ip address:[%{public}s], there is not need to be deleted",
                CommonUtils::ToAnonymousIp(inetAddr.address_).c_str());
            continue;
        }
        auto prefixLen = inetAddr.prefixlen_ ? static_cast<int32_t>(inetAddr.prefixlen_)
                                             : ((family == AF_INET6) ? Ipv6PrefixLen(inetAddr.netMask_)
                                                                     : Ipv4PrefixLen(inetAddr.netMask_));
        int32_t ret =
            NetsysController::GetInstance().DelInterfaceAddress(
                netLinkInfoBck.ifaceName_, inetAddr.address_, prefixLen);
        if (NETMANAGER_SUCCESS != ret) {
            SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_DELETE_NET_IP_ADDR_FAILED);
            updateSuccess = false;
        }
    }

    if (!hasSameIpv4Addr) {
        NETMGR_LOG_W("No same IPv4 address found and route not removed, remove IPv4 route by family");
        std::unique_lock<std::shared_mutex> lock(netLinkInfoMutex_);
        updateSuccess = RemoveRouteByFamily(INetAddr::IpType::IPV4) && updateSuccess;
        lock.unlock();
    }

    if (!hasSameIpv6Addr) {
        NETMGR_LOG_W("No same IPv6 address found and route not removed, remove IPv6 route by family");
        std::unique_lock<std::shared_mutex> lock(netLinkInfoMutex_);
        updateSuccess = RemoveRouteByFamily(INetAddr::IpType::IPV6) && updateSuccess;
        lock.unlock();
    }

    updateSuccess = HandleUpdateIpAddrs(newNetLinkInfo) && updateSuccess;
    return hasSameIpv4Addr || hasSameIpv6Addr;
}

bool Network::HandleUpdateIpAddrs(const NetLinkInfo &newNetLinkInfo)
{
    bool updateSuccess = true;
    NETMGR_LOG_I("HandleUpdateIpAddrs, new ip addrs size: [%{public}zu]", newNetLinkInfo.netAddrList_.size());
    for (const auto &inetAddr : newNetLinkInfo.netAddrList_) {
        std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
        if (netLinkInfo_.HasNetAddr(inetAddr)) {
            NETMGR_LOG_W("Same ip address:[%{public}s], there is no need to add it again",
                         CommonUtils::ToAnonymousIp(inetAddr.address_).c_str());
            continue;
        }
        lock.unlock();
        auto family = GetAddrFamily(inetAddr.address_);
        auto prefixLen = inetAddr.prefixlen_ ? static_cast<int32_t>(inetAddr.prefixlen_)
                                             : ((family == AF_INET6) ? Ipv6PrefixLen(inetAddr.netMask_)
                                                                     : Ipv4PrefixLen(inetAddr.netMask_));
        if (NETMANAGER_SUCCESS != NetsysController::GetInstance().AddInterfaceAddress(newNetLinkInfo.ifaceName_,
                                                                                      inetAddr.address_, prefixLen)) {
            SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_ADD_NET_IP_ADDR_FAILED);
            updateSuccess = false;
        }
    }
    return updateSuccess;
}

static void HandleDeleteIpv6Route(const NetLinkInfo &netLinkInfoBck,
    const NetLinkInfo &newNetLinkInfo, const int32_t netId)
{
    bool lostIPv6Router = netLinkInfoBck.HasIpv6DefaultRoute() && !newNetLinkInfo.HasIpv6DefaultRoute();
    if (lostIPv6Router && newNetLinkInfo.IsIpv4Provisioned()) {
        NETMGR_LOG_I("UpdateRoutes, Restart IPV6");
        if (NetsysController::GetInstance().SetEnableIpv6(newNetLinkInfo.ifaceName_, 0, true) != NETMANAGER_SUCCESS) {
            NETMGR_LOG_E("SetEnableIpv6 failed");
        }
        if (NetsysController::GetInstance().FlushDnsCache(static_cast<uint16_t>(netId)) != NETMANAGER_SUCCESS) {
            NETMGR_LOG_E("FlushDnsCache failed");
        }
    }
}

bool Network::IsAddressValid(const Route &route)
{
    if (route.destination_.address_.length() > MAX_ROUTE_ADDRESS_LENGTH) {
        NETMGR_LOG_E("too large address: %{public}lu", route.destination_.address_.length());
        return false;
    }
    return true;
}

bool Network::HasRemovedAddress(const NetLinkInfo &oldLinkInfo, const NetLinkInfo &newLinkInfo, int32_t family) const
{
    for (const auto &addr : oldLinkInfo.netAddrList_) {
        if (GetAddrFamily(addr.address_) == family && !newLinkInfo.HasNetAddr(addr)) {
            return true;
        }
    }
    return false;
}

bool Network::NeedRestoreRoute(const Route &route, bool restoreIpv4Routes, bool restoreIpv6Routes) const
{
    auto family = GetAddrFamily(route.destination_.address_);
    return (family == AF_INET && restoreIpv4Routes) || (family == AF_INET6 && restoreIpv6Routes);
}

bool Network::RestoreVpnRoute(const Route &route)
{
    std::string destAddress = route.destination_.address_ + "/" + std::to_string(route.destination_.prefixlen_);
    (void)NetsysController::GetInstance().NetworkRemoveRoute(
        netId_, route.iface_, destAddress, route.gateway_.address_);
    int32_t result = NetsysController::GetInstance().NetworkAddRoute(
        netId_, route.iface_, destAddress, route.gateway_.address_, route.isExcludedRoute_);
    if (result == NETMANAGER_SUCCESS) {
        return true;
    }
    NETMGR_LOG_E("Restore unchanged VPN route failed, ret=%{public}d", result);
    SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_ADD_NET_ROUTES_FAILED);
    return false;
}

bool Network::RemoveOldRoute(const Route &route)
{
    std::string destAddress = route.destination_.address_ + "/" + std::to_string(route.destination_.prefixlen_);
    int32_t result = NetsysController::GetInstance().NetworkRemoveRoute(
        netId_, route.iface_, destAddress, route.gateway_.address_);
    int32_t localResult = NETMANAGER_SUCCESS;
    if (netSupplierType_ != BEARER_VPN && route.destination_.address_ != LOCAL_ROUTE_NEXT_HOP &&
        route.destination_.address_ != LOCAL_ROUTE_IPV6_DESTINATION) {
        auto family = GetAddrFamily(route.destination_.address_);
        std::string nextHop = (family == AF_INET6) ? "" : LOCAL_ROUTE_NEXT_HOP;
        localResult = NetsysController::GetInstance().NetworkRemoveRoute(
            LOCAL_NET_ID, route.iface_, destAddress, nextHop);
    }
    if (result == NETMANAGER_SUCCESS && localResult == NETMANAGER_SUCCESS) {
        return true;
    }
    SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_REMOVE_NET_ROUTES_FAILED);
    return false;
}

bool Network::UpdateOldRoutes(const NetLinkInfo &oldLinkInfo, const NetLinkInfo &newLinkInfo,
    bool restoreIpv4Routes, bool restoreIpv6Routes)
{
    bool updateSuccess = true;
    NETMGR_LOG_D("UpdateRoutes, old routes: [%{public}s]", oldLinkInfo.ToStringRoute("").c_str());
    for (const auto &route : oldLinkInfo.routeList_) {
        if (!newLinkInfo.HasRoute(route)) {
            if (IsAddressValid(route)) {
                updateSuccess = RemoveOldRoute(route) && updateSuccess;
            }
            continue;
        }
        if (NeedRestoreRoute(route, restoreIpv4Routes, restoreIpv6Routes) && IsAddressValid(route)) {
            updateSuccess = RestoreVpnRoute(route) && updateSuccess;
            continue;
        }
        NETMGR_LOG_W("Same route:[%{public}s] ifo, there is not need to be deleted",
            CommonUtils::ToAnonymousIp(route.destination_.address_).c_str());
    }
    return updateSuccess;
}

bool Network::UpdateRoutes(const NetLinkInfo &newNetLinkInfo)
{
    // netLinkInfo_ contains the old routes info, netLinkInfo contains the new routes info
    // Update: remove old routes first, then add the new routes
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    NetLinkInfo netLinkInfoBck = netLinkInfo_;
    lock.unlock();

    bool restoreIpv4Routes = netSupplierType_ == BEARER_VPN &&
        HasRemovedAddress(netLinkInfoBck, newNetLinkInfo, AF_INET);
    bool restoreIpv6Routes = netSupplierType_ == BEARER_VPN &&
        HasRemovedAddress(netLinkInfoBck, newNetLinkInfo, AF_INET6);
    bool updateSuccess = UpdateOldRoutes(
        netLinkInfoBck, newNetLinkInfo, restoreIpv4Routes, restoreIpv6Routes);
    bool addSuccess = newNetLinkInfo.routeList_.size() > BATCH_ROUTE_THRESHOLD ?
        BatchUpdateRoutes(netLinkInfoBck, newNetLinkInfo) : UpdateNewRoutes(netLinkInfoBck, newNetLinkInfo);
    HandleDeleteIpv6Route(netLinkInfoBck, newNetLinkInfo, netId_);
    return addSuccess && updateSuccess;
}

bool Network::UpdateNewRoutes(const NetLinkInfo &netLinkInfoBck, const NetLinkInfo &newNetLinkInfo)
{
    bool updateSuccess = true;
    NETMGR_LOG_D("UpdateRoutes, new routes: [%{public}s]", newNetLinkInfo.ToStringRoute("").c_str());
    for (const auto &route : newNetLinkInfo.routeList_) {
        if (netLinkInfoBck.HasRoute(route)) {
            NETMGR_LOG_W("Same route:[%{public}s]", CommonUtils::ToAnonymousIp(route.destination_.address_).c_str());
            continue;
        }
        if (!IsAddressValid(route)) {
            continue;
        }
        std::string destAddress = route.destination_.address_ + "/" + std::to_string(route.destination_.prefixlen_);
        auto ret = NetsysController::GetInstance().NetworkAddRoute(
            netId_, route.iface_, destAddress, route.gateway_.address_, route.isExcludedRoute_);
        int32_t res = NETMANAGER_SUCCESS;
        if (netSupplierType_ != BEARER_VPN && route.destination_.address_ != LOCAL_ROUTE_NEXT_HOP &&
            route.destination_.address_ != LOCAL_ROUTE_IPV6_DESTINATION) {
            auto family = GetAddrFamily(route.destination_.address_);
            std::string nextHop = (family == AF_INET6) ? "" : LOCAL_ROUTE_NEXT_HOP;
            res = NetsysController::GetInstance().NetworkAddRoute(LOCAL_NET_ID, route.iface_, destAddress, nextHop);
        }
        if (ret != NETMANAGER_SUCCESS || res != NETMANAGER_SUCCESS) {
            SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_ADD_NET_ROUTES_FAILED);
            updateSuccess = false;
        }
    }
    if (newNetLinkInfo.routeList_.empty()) {
        SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_UPDATE_NET_ROUTES_FAILED);
    }
    return updateSuccess;
}

bool Network::BatchUpdateRoutes(const NetLinkInfo &netLinkInfoBck, const NetLinkInfo &newNetLinkInfo)
{
    NETMGR_LOG_D("Add Routes, new routes: [%{public}s]", newNetLinkInfo.ToStringRoute("").c_str());
    std::vector<nmd::NetworkRouteInfo> batchRoutes;
    std::vector<nmd::NetworkRouteInfo> batchLocalRoutes;
    batchRoutes.reserve(newNetLinkInfo.routeList_.size());
    batchLocalRoutes.reserve(newNetLinkInfo.routeList_.size());
    for (const auto &route : newNetLinkInfo.routeList_) {
        if (netLinkInfoBck.HasRoute(route)) {
            NETMGR_LOG_W("Same route:[%{public}s]", CommonUtils::ToAnonymousIp(route.destination_.address_).c_str());
            continue;
        }
        if (!IsAddressValid(route)) {
            continue;
        }
        std::string destAddress = route.destination_.address_ + "/" + std::to_string(route.destination_.prefixlen_);
        nmd::NetworkRouteInfo infos;
        infos.ifName = route.iface_;
        infos.destination = destAddress;
        infos.nextHop = route.gateway_.address_;
        infos.isExcludedRoute = route.isExcludedRoute_;
        batchRoutes.emplace_back(std::move(infos));
        if (netSupplierType_ != BEARER_VPN && route.destination_.address_ != LOCAL_ROUTE_NEXT_HOP &&
            route.destination_.address_ != LOCAL_ROUTE_IPV6_DESTINATION) {
            auto family = GetAddrFamily(route.destination_.address_);
            std::string nextHop = (family == AF_INET6) ? "" : LOCAL_ROUTE_NEXT_HOP;
            nmd::NetworkRouteInfo localInfo;
            localInfo.ifName = route.iface_;
            localInfo.destination = destAddress;
            localInfo.nextHop = nextHop;
            batchLocalRoutes.emplace_back(std::move(localInfo));
        }
    }
    int32_t ret = NETMANAGER_SUCCESS;
    if (!batchRoutes.empty()) {
        ret = NetsysController::GetInstance().NetworkAddRoutes(netId_, batchRoutes);
    }
    int32_t res = NETMANAGER_SUCCESS;
    if (!batchLocalRoutes.empty()) {
        res = NetsysController::GetInstance().NetworkAddRoutes(LOCAL_NET_ID, batchLocalRoutes);
    }
    if (ret != NETMANAGER_SUCCESS || res != NETMANAGER_SUCCESS) {
        NETMGR_LOG_E("Add Routes failed. ret=%{public}d, res=%{public}d", ret, res);
        SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_ADD_NET_ROUTES_FAILED);
    }
    if (newNetLinkInfo.routeList_.empty()) {
        SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_UPDATE_NET_ROUTES_FAILED);
    }
    return ret == NETMANAGER_SUCCESS && res == NETMANAGER_SUCCESS;
}

bool Network::UpdateDns(const NetLinkInfo &netLinkInfo)
{
    NETMGR_LOG_D("Network UpdateDns in.");
    DnsConfig config;
    CollectDnsConfig(netLinkInfo, netSupplierType_ == BEARER_VPN, config);
    NETMGR_LOG_I("update dns server: %{public}s", config.log.str().c_str());
    // Call netsys to set dns, use default timeout and retry
    int32_t ret = NetsysController::GetInstance().SetResolverConfig(
        netId_, 0, 0, config.servers, config.domains);
    bool updateSuccess = ret == NETMANAGER_SUCCESS;
    if (ret != NETMANAGER_SUCCESS) {
        SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_SET_NET_RESOLVER_FAILED);
    }
    NETMGR_LOG_I("SetUserDefinedServerFlag: netId:[%{public}d], flag:[%{public}d]", netId_,
        netLinkInfo.isUserDefinedDnsServer_);
    ret = NetsysController::GetInstance().SetUserDefinedServerFlag(netId_, netLinkInfo.isUserDefinedDnsServer_);
    if (ret != NETMANAGER_SUCCESS) {
        NETMGR_LOG_E("SetUserDefinedServerFlag failed");
        updateSuccess = false;
    }
    if (netLinkInfo.dnsList_.empty()) {
        SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_UPDATE_NET_DNSES_FAILED);
    }
    return updateSuccess;
}

bool Network::UpdateMtu(const NetLinkInfo &netLinkInfo)
{
    NETMGR_LOG_D("Network UpdateMtu in.");
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    if (netLinkInfo.mtu_ == netLinkInfo_.mtu_) {
        NETMGR_LOG_D("Network UpdateMtu out. same with before.");
        return true;
    }
    lock.unlock();

    int32_t ret = NetsysController::GetInstance().SetInterfaceMtu(netLinkInfo.ifaceName_, netLinkInfo.mtu_);
    if (ret != NETMANAGER_SUCCESS) {
        SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_SET_NET_MTU_FAILED);
    }
    NETMGR_LOG_D("Network UpdateMtu out.");
    return ret == NETMANAGER_SUCCESS;
}

void Network::UpdateTcpBufferSize(const NetLinkInfo &netLinkInfo)
{
    NETMGR_LOG_D("Network UpdateTcpBufferSize in.");
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    if (netLinkInfo.tcpBufferSizes_ == netLinkInfo_.tcpBufferSizes_) {
        NETMGR_LOG_D("Network UpdateTcpBufferSize out. same with before.");
        return;
    }
    lock.unlock();
    int32_t ret = NetsysController::GetInstance().SetTcpBufferSizes(netLinkInfo.tcpBufferSizes_);
    if (ret != NETMANAGER_SUCCESS) {
        SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_SET_NET_TCP_BUFFER_SIZE_FAILED);
    }
    NETMGR_LOG_D("Network UpdateTcpBufferSize out.");
}

void Network::UpdateStatsCached(const NetLinkInfo &netLinkInfo)
{
    NETMGR_LOG_D("Network UpdateStatsCached in.");
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    if (netLinkInfo.ifaceName_ == netLinkInfo_.ifaceName_ && netLinkInfo.ident_ == netLinkInfo_.ident_) {
        NETMGR_LOG_D("Network UpdateStatsCached out. same with before");
        return;
    }
    lock.unlock();
    int32_t ret = NetStatsClient::GetInstance().UpdateStatsData();
    if (ret != NETMANAGER_SUCCESS) {
        SendSupplierFaultHiSysEvent(FAULT_UPDATE_NETLINK_INFO_FAILED, ERROR_MSG_UPDATE_STATS_CACHED);
    }
    NETMGR_LOG_D("Network UpdateStatsCached out.");
}

void Network::RegisterNetDetectionCallback(const sptr<INetDetectionCallback> &callback)
{
    NETMGR_LOG_I("Enter RNDCB");
    if (callback == nullptr) {
        NETMGR_LOG_E("The parameter callback is null");
        return;
    }

    for (const auto &iter : netDetectionRetCallback_) {
        if (callback->AsObject().GetRefPtr() == iter->AsObject().GetRefPtr()) {
            NETMGR_LOG_D("netDetectionRetCallback_ had this callback");
            return;
        }
    }

    netDetectionRetCallback_.emplace_back(callback);
}

int32_t Network::UnRegisterNetDetectionCallback(const sptr<INetDetectionCallback> &callback)
{
    NETMGR_LOG_I("Enter URNDCB");
    if (callback == nullptr) {
        NETMGR_LOG_E("The parameter of callback is null");
        return NETMANAGER_ERR_LOCAL_PTR_NULL;
    }

    for (auto iter = netDetectionRetCallback_.begin(); iter != netDetectionRetCallback_.end(); ++iter) {
        if (callback->AsObject().GetRefPtr() == (*iter)->AsObject().GetRefPtr()) {
            netDetectionRetCallback_.erase(iter);
            return NETMANAGER_SUCCESS;
        }
    }

    return NETMANAGER_SUCCESS;
}

void Network::StartNetDetection(bool needReport)
{
#ifdef CONFIG_FACTORY_MODE
    NETMGR_LOG_I("factory mode, stop net detection");
    return;
#endif

#ifndef IP_CMD_QUICK_CONFIG
    if (!IsConnected()) {
        NETMGR_LOG_W("Network[%{public}d] is not connected, stop net detection", netId_);
        return;
    }
#endif

    NETMGR_LOG_D("Enter StartNetDetection");
#ifdef FEATURE_SUPPORT_POWERMANAGER
    if (forbidDetectionFlag_.load()) {
        NETMGR_LOG_W("Sleep status, forbid detection");
        return;
    }
#endif
    if (needReport) {
        StopNetDetection();
    }
    InitNetMonitor();
}

#ifdef FEATURE_SUPPORT_POWERMANAGER
void Network::UpdateForbidDetectionFlag(bool forbidDetectionFlag)
{
    forbidDetectionFlag_.store(forbidDetectionFlag);
}
#endif

void Network::SetNetCaps(const std::set<NetCap> &netCaps)
{
    isSupportInternet_ = netCaps.find(NetCap::NET_CAPABILITY_INTERNET) != netCaps.end();
    isInternalDefault_ = netCaps.find(NetCap::NET_CAPABILITY_INTERNAL_DEFAULT) != netCaps.end();
}

void Network::NetDetectionForDnsHealth(bool dnsHealthSuccess)
{
#ifdef FEATURE_SUPPORT_POWERMANAGER
    if (forbidDetectionFlag_.load()) {
        NETMGR_LOG_W("Sleep status, forbid dns health detection");
        return;
    }
#endif
#ifndef IP_CMD_QUICK_CONFIG
    if (!IsConnected()) {
        NETMGR_LOG_W("Network[%{public}d] is not connected, stop dns health detection", netId_);
        return;
    }
#endif

    NETMGR_LOG_D("Enter NetDetectionForDnsHealthSync");
    std::shared_lock<std::shared_mutex> lockMonitor(netMonitorMutex_);
    if (netMonitor_ == nullptr) {
        NETMGR_LOG_D("netMonitor_ is nullptr");
        return;
    }
    NetDetectionStatus lastDetectResult = detectResult_;
    {
        static NetDetectionStatus preStatus = UNKNOWN_STATE;
        if (preStatus != lastDetectResult) {
            NETMGR_LOG_I("Last netDetectionState: [%{public}d->%{public}d]", preStatus, lastDetectResult);
            preStatus = lastDetectResult;
        }
    }
    if (IsDetectionForDnsSuccess(lastDetectResult, dnsHealthSuccess)) {
        NETMGR_LOG_I("Dns report success, so restart detection.");
        isDetectingForDns_ = true;
        netMonitor_->Start();
    } else if (IsDetectionForDnsFail(lastDetectResult, dnsHealthSuccess)) {
        NETMGR_LOG_D("Dns report fail, start net detection");
        netMonitor_->Start();
    }
}

void Network::StopNetDetection()
{
    NETMGR_LOG_D("Enter StopNetDetection");
    std::unique_lock<std::shared_mutex> lockMonitor(netMonitorMutex_);
    if (netMonitor_ != nullptr) {
        netMonitor_->Stop();
        netMonitor_->StopDualStackProbe();
        lastDetectTime_ = netMonitor_->GetLastDetectTime();
        netMonitor_ = nullptr;
    }
}

void Network::InitNetMonitor()
{
    std::unique_lock<std::shared_mutex> lockMonitor(netMonitorMutex_);
    if (netMonitor_ != nullptr) {
        netMonitor_->Start();
        return;
    }
    lockMonitor.unlock();
    NETMGR_LOG_I("InitNetMonitor");
    std::weak_ptr<INetMonitorCallback> monitorCallback = shared_from_this();
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    NetLinkInfo netLinkInfoBck = netLinkInfo_;
    lock.unlock();
    NetMonitorInfo netMonitorInfo;
    netMonitorInfo.isScreenOn = isScreenOn_;
    netMonitorInfo.lastDetectTime = lastDetectTime_;
    std::unique_lock<std::shared_mutex> lockMonitor2(netMonitorMutex_);
    netMonitor_ = std::make_shared<NetMonitor>(
        netId_, netSupplierType_, netLinkInfoBck, monitorCallback, netMonitorInfo);
    netMonitor_->UpdateDualStackProbeTime(dualStackProbeTime_);
    netMonitor_->Start();
}

void Network::HandleNetMonitorResult(NetDetectionStatus netDetectionState, const std::string &urlRedirect,
    const PortalCapability &capability)
{
    NETMGR_LOG_D("HNMR, [%{public}d]", netDetectionState);
    isDetectingForDns_ = false;
    NotifyNetDetectionResult(NetDetectionResultConvert(static_cast<int32_t>(netDetectionState)), urlRedirect,
        capability);
    if (netCallback_ && (detectResult_ != netDetectionState)) {
        detectResult_ = netDetectionState;
        netCallback_(supplierId_, netDetectionState);
    }
}

void Network::NotifyNetDetectionResult(NetDetectionResultCode detectionResult, const std::string &urlRedirect,
    const PortalCapability &capability)
{
    std::string notifyUrl = urlRedirect;
    if (capability.HasMultiDeviceCapability()) {
        notifyUrl += PORTAL_CAPABILITY_TAIL + BuildPortalCapabilityJson(capability);
    }
    for (const auto &callback : netDetectionRetCallback_) {
        NETMGR_LOG_D("start callback!");
        if (callback) {
            callback->OnNetDetectionResultChanged(detectionResult, notifyUrl);
        }
    }
}

NetDetectionResultCode Network::NetDetectionResultConvert(int32_t internalRet)
{
    switch (internalRet) {
        case static_cast<int32_t>(INVALID_DETECTION_STATE):
            return NET_DETECTION_FAIL;
        case static_cast<int32_t>(VERIFICATION_STATE):
            return NET_DETECTION_SUCCESS;
        case static_cast<int32_t>(CAPTIVE_PORTAL_STATE):
            return NET_DETECTION_CAPTIVE_PORTAL;
        default:
            break;
    }
    return NET_DETECTION_FAIL;
}

void Network::SetDefaultNetWork()
{
    int32_t ret = NetsysController::GetInstance().SetDefaultNetWork(netId_);
    if (ret != NETMANAGER_SUCCESS) {
        SendSupplierFaultHiSysEvent(FAULT_SET_DEFAULT_NETWORK_FAILED, ERROR_MSG_SET_DEFAULT_NETWORK_FAILED);
        return;
    }
#ifdef FEATURE_SUPPORT_POWERMANAGER
    StartNetDetection(false);
#endif
}

void Network::ClearDefaultNetWorkNetId()
{
    int32_t ret = NetsysController::GetInstance().ClearDefaultNetWorkNetId();
    if (ret != NETMANAGER_SUCCESS) {
        SendSupplierFaultHiSysEvent(FAULT_CLEAR_DEFAULT_NETWORK_FAILED, ERROR_MSG_CLEAR_DEFAULT_NETWORK_FAILED);
    }
}

bool Network::IsConnecting() const
{
    return state_ == NET_CONN_STATE_CONNECTING;
}

bool Network::IsConnected() const
{
    return state_ == NET_CONN_STATE_CONNECTED;
}

void Network::UpdateNetConnState(NetConnState netConnState)
{
    if (state_ == netConnState) {
        NETMGR_LOG_D("Ignore same network state changed.");
        return;
    }
    NetConnState oldState = state_;
    switch (netConnState) {
        case NET_CONN_STATE_IDLE:
        case NET_CONN_STATE_CONNECTING:
        case NET_CONN_STATE_CONNECTED:
        case NET_CONN_STATE_DISCONNECTING:
            state_ = netConnState;
            break;
        case NET_CONN_STATE_DISCONNECTED:
            state_ = netConnState;
            ResetNetlinkInfo();
            break;
        default:
            state_ = NET_CONN_STATE_UNKNOWN;
            break;
    }

    SendConnectionChangedBroadcast(netConnState);
    UpdateNat464Service();
    NETMGR_LOG_I("Network[%{public}d] state changed, from [%{public}d] to [%{public}d]", netId_, oldState, state_);
}

void Network::SendConnectionChangedBroadcast(const NetConnState &netConnState) const
{
    BroadcastInfo info;
    info.action = EventFwk::CommonEventSupport::COMMON_EVENT_CONNECTIVITY_CHANGE;
    info.data = "Net Manager Connection State Changed";
    info.code = static_cast<int32_t>(netConnState);
    info.ordered = false;
    std::map<std::string, int32_t> param = {
        {NET_PARAM_KEY_NET_TYPE, static_cast<int32_t>(netSupplierType_)},
        {NET_PARAM_KEY_IS_SUPPORT_INTERNET, static_cast<int32_t>(isSupportInternet_)},
        {NET_PARAM_KEY_IS_INTERNAL_DEFAULT, static_cast<int32_t>(isInternalDefault_)},
    };
    NETMGR_LOG_I("Send connection changed broadcast, netId: %{public}d, netType: %{public}d, "
        "state: %{public}d, isSupportInternet: %{public}d, isInternalDefault: %{public}d", netId_,
        static_cast<int32_t>(netSupplierType_), info.code, static_cast<int32_t>(isSupportInternet_),
        static_cast<int32_t>(isInternalDefault_));
    BroadcastManager::GetInstance().SendBroadcast(info, param);
}

void Network::SendSupplierFaultHiSysEvent(NetConnSupplerFault errorType, const std::string &errMsg)
{
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    struct EventInfo eventInfo = {.netlinkInfo = netLinkInfo_.ToString(" "),
                                  .supplierId = static_cast<int32_t>(supplierId_),
                                  .errorType = static_cast<int32_t>(errorType),
                                  .errorMsg = errMsg};
    EventReport::SendSupplierFaultEvent(eventInfo);
}

void Network::ResetNetlinkInfo()
{
    std::unique_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    netLinkInfo_.Initialize();
    detectResult_ = UNKNOWN_STATE;
}

void Network::UpdateGlobalHttpProxy(const HttpProxy &httpProxy)
{
    StartNetDetection(true);
}

void Network::OnHandleNetMonitorResult(NetDetectionStatus netDetectionState, const std::string &urlRedirect,
    const PortalCapability &capability)
{
    if (eventHandler_) {
        auto network = shared_from_this();
        eventHandler_->PostAsyncTask([netDetectionState, urlRedirect, capability, network]() {
            network->HandleNetMonitorResult(netDetectionState, urlRedirect, capability);
            }, 0);
    }
}

void Network::OnHandleDualStackProbeResult(DualStackProbeResultCode dualStackProbeResultCode)
{
    if (eventHandler_) {
        auto network = shared_from_this();
        eventHandler_->PostAsyncTask([dualStackProbeResultCode,
            network]() { network->HandleNetProbeResult(dualStackProbeResultCode); }, 0);
    }
}

bool Network::ResumeNetworkInfo()
{
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    NetLinkInfo nli = netLinkInfo_;
    lock.unlock();
    if (isSupportInternet_) {
        isNeedResume_ = true;
    }
    NETMGR_LOG_D("ResumeNetworkInfo UpdateBasicNetwork false");
    if (!UpdateBasicNetwork(false)) {
        NETMGR_LOG_E("%s release existed basic network failed", __FUNCTION__);
        return false;
    }

    NETMGR_LOG_D("ResumeNetworkInfo UpdateBasicNetwork true");
    if (!UpdateBasicNetwork(true)) {
        NETMGR_LOG_E("%s create basic network failed", __FUNCTION__);
        return false;
    }

    NETMGR_LOG_D("ResumeNetworkInfo UpdateNetLinkInfo");
    return UpdateNetLinkInfo(nli);
}

bool Network::IsDetectionForDnsSuccess(NetDetectionStatus netDetectionState, bool dnsHealthSuccess)
{
    return ((netDetectionState == INVALID_DETECTION_STATE) && dnsHealthSuccess && !isDetectingForDns_);
}

bool Network::IsDetectionForDnsFail(NetDetectionStatus netDetectionState, bool dnsHealthSuccess)
{
    return ((netDetectionState == VERIFICATION_STATE) && !dnsHealthSuccess && !(netMonitor_->IsDetecting()));
}

bool Network::IsNat464Prefered(const NetLinkInfo &netLinkInfoBck)
{
    if (netSupplierType_ != BEARER_CELLULAR && netSupplierType_ != BEARER_WIFI && netSupplierType_ != BEARER_ETHERNET) {
        return false;
    }
    if (std::any_of(netLinkInfoBck.netAddrList_.begin(), netLinkInfoBck.netAddrList_.end(),
                    [](const INetAddr &i) { return i.type_ != INetAddr::IPV6; })) {
        return false;
    }
    if (netLinkInfoBck.ifaceName_.empty() || !IsConnected()) {
        return false;
    }
    return true;
}

void Network::StopNat464Service()
{
    std::shared_ptr<Nat464Service> nat464Service;
    {
        std::lock_guard<std::mutex> nat464Lock(nat464Mutex_);
        nat464Service = nat464Service_;
    }
    if (nat464Service != nullptr) {
        nat464Service->UpdateService(NAT464_SERVICE_STOP);
    }
}

void Network::UpdateNat464Service()
{
    NetLinkInfo netLinkInfoBck;
    {
        std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
        netLinkInfoBck = netLinkInfo_;
    }
    if (!IsNat464Prefered(netLinkInfoBck)) {
        StopNat464Service();
        return;
    }
    // LCOV_EXCL_START
    std::shared_ptr<Nat464Service> nat464Service;
    {
        std::lock_guard<std::mutex> nat464Lock(nat464Mutex_);
        if (nat464Service_ == nullptr) {
            nat464Service_ = std::make_shared<Nat464Service>(netId_, netLinkInfoBck.ifaceName_);
        }
        nat464Service = nat464Service_;
    }
    nat464Service->MaybeUpdateV6Iface(netLinkInfoBck.ifaceName_);
    nat464Service->UpdateService(NAT464_SERVICE_CONTINUE);
    // LCOV_EXCL_STOP
}

void Network::CloseSocketsUid(uint32_t uid)
{
    std::shared_lock<std::shared_mutex> lock(netLinkInfoMutex_);
    for (const auto &inetAddr : netLinkInfo_.netAddrList_) {
        NetsysController::GetInstance().CloseSocketsUid(inetAddr.address_, uid);
    }
}

void Network::SetScreenState(bool isScreenOn)
{
    isScreenOn_ = isScreenOn;
    std::shared_lock<std::shared_mutex> lockMonitor(netMonitorMutex_);
    if (netMonitor_ == nullptr) {
        return;
    }
    netMonitor_->SetScreenState(isScreenOn);
}

int32_t Network::StartDualStackProbeThread()
{
#ifdef FEATURE_SUPPORT_POWERMANAGER
    if (forbidDetectionFlag_.load()) {
        NETMGR_LOG_W("Sleep status, forbid dual stack probe");
        return NETMANAGER_ERR_INTERNAL;
    }
#endif
    std::shared_lock<std::shared_mutex> lockMonitor(netMonitorMutex_);
    if (netMonitor_) {
        return netMonitor_->StartDualStackProbeThread();
    }
    return NETMANAGER_ERR_INTERNAL;
}

int32_t Network::RegisterDualStackProbeCallback(std::shared_ptr<IDualStackProbeCallback>& callback)
{
    NETMGR_LOG_I("Enter RNPCB");
    if (callback == nullptr) {
        NETMGR_LOG_E("The parameter callback is null");
        return NETMANAGER_ERR_LOCAL_PTR_NULL;
    }

    std::unique_lock<std::shared_mutex> lock(dualStackProbeMutex_);
    for (const auto &iter : dualStackProbeCallback_) {
        if (callback == iter) {
            NETMGR_LOG_D("dualStackProbeCallback_ had this callback");
            return NETMANAGER_SUCCESS;
        }
    }

    dualStackProbeCallback_.emplace_back(callback);
    return NETMANAGER_SUCCESS;
}

int32_t Network::UnRegisterDualStackProbeCallback(std::shared_ptr<IDualStackProbeCallback>& callback)
{
    NETMGR_LOG_I("Enter URNPCB");
    if (callback == nullptr) {
        NETMGR_LOG_E("The parameter of callback is null");
        return NETMANAGER_ERR_LOCAL_PTR_NULL;
    }

    std::unique_lock<std::shared_mutex> lock(dualStackProbeMutex_);
    for (auto iter = dualStackProbeCallback_.begin(); iter != dualStackProbeCallback_.end(); ++iter) {
        if (callback == *iter) {
            dualStackProbeCallback_.erase(iter);
            return NETMANAGER_SUCCESS;
        }
    }

    return NETMANAGER_SUCCESS;
}

void Network::SetNetDetectionHandler(const NetDetectionHandler &handler)
{
    netCallback_ = handler;
}

void Network::HandleNetProbeResult(DualStackProbeResultCode DualStackProbeResultCode)
{
    std::shared_lock<std::shared_mutex> lock(dualStackProbeMutex_);
    for (const auto &callback : dualStackProbeCallback_) {
        NETMGR_LOG_D("start DualStackProbe callback!");
        if (callback) {
            callback->OnHandleDualStackProbeResult(DualStackProbeResultCode);
        }
    }
}

void Network::UpdateDualStackProbeTime(int32_t dualStackProbeTime)
{
    std::shared_lock<std::shared_mutex> lockMonitor(netMonitorMutex_);
    dualStackProbeTime_ = dualStackProbeTime;
    if (netMonitor_) {
        netMonitor_->UpdateDualStackProbeTime(dualStackProbeTime);
    }
}

} // namespace NetManagerStandard
} // namespace OHOS
