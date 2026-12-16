/*
 * Copyright (c) 2022-2023 Huawei Device Co., Ltd.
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

#include <pthread.h>
#include <atomic>
#include <thread>
#include <charconv>
#include <chrono>
#include <future>

#include "dns_resolv_listen.h"
#include "net_manager_constants.h"
#include "netmanager_base_common_utils.h"
#include "netnative_log_wrapper.h"
#include "singleton.h"
#include "dns_quality_diag.h"
#ifdef QOS_MANAGER_ENABLE
#include "qos.h"
#include "concurrent_task_client.h"
#include <sys/resource.h>
#endif

#include "dns_manager.h"
#include <arpa/inet.h>
#include <netdb.h>
#include "bpf_netfirewall.h"

namespace OHOS {
namespace nmd {
using namespace OHOS::NetManagerStandard::CommonUtils;
constexpr const char *IPV6_DEFAULT_GATEWAY = "::";
namespace {
constexpr int32_t DNS_PROXY_STOP_TIMEOUT_MS = 1000;
}
void StartListen()
{
    NETNATIVE_LOG_D("Enter threadStart");
#ifdef QOS_MANAGER_ENABLE
    std::unordered_map<std::string, std::string> payload;
    payload["pid"] = std::to_string(getpid());
    OHOS::ConcurrentTask::ConcurrentTaskClient::GetInstance().RequestAuth(payload);
    if (SetThreadQos(QOS::QosLevel::QOS_USER_INITIATED) != 0) {
        setpriority(PRIO_PROCESS, 0, PRIO_MIN);
    }
    NETNATIVE_LOGI("DnsMgerListen set qos end");
#endif
    DnsResolvListen().StartListen();
}

DnsManager::DnsManager() : dnsProxyListen_(std::make_shared<DnsProxyListen>())
{
    std::thread t(StartListen);
    std::string threadName = "DnsMgerListen";
    pthread_setname_np(t.native_handle(), threadName.c_str());
    t.detach();
#ifdef FEATURE_NET_FIREWALL_ENABLE
    firewallDomainRulesQueue_ = std::make_shared<ffrt::queue>("firewallDomainRulesQueue");
#endif
}

void DnsManager::EnableIpv6(uint16_t netId, std::string &destination, const std::string &nextHop, bool enable)
{
    if (!enable) {
        NETNATIVE_LOGI("Disable ipv6 dns, netId=%{public}d", netId);
        DnsParamCache::GetInstance().EnableIpv6(netId, false);
        return;
    }

    auto pos = destination.find("/");
    if (pos == std::string::npos) {
        return;
    }
    std::string ip = destination.substr(0, pos);
    std::string prefixStr = destination.substr(pos + 1);
    int prefix = -1;
    auto result = std::from_chars(prefixStr.data(), prefixStr.data() + prefixStr.size(), prefix);
    if (result.ec != std::errc()) {
        return;
    }

    if ((IsValidIPV6(ip) && prefix == 0) && (IsValidIPV6(nextHop) || nextHop.empty())) {
        NETNATIVE_LOGI("Enable ipv6 dns, netId=%{public}d", netId);
        DnsParamCache::GetInstance().EnableIpv6(netId);
    }
}

void DnsManager::EnableIpv4(uint16_t netId, const std::string &destination, const std::string &nextHop)
{
    std::string ip = "";
    auto pos = destination.find("/");
    if (pos != std::string::npos) {
        ip = destination.substr(0, pos);
    } else {
        ip = destination;
        NETNATIVE_LOGI("EnableIpv4 npos");
    }
    if ((IsValidIPV4(ip)) && (IsValidIPV4(nextHop) || nextHop.empty())) {
        DnsParamCache::GetInstance().EnableIpv4(netId);
    }
}

void DnsManager::SetClatDnsEnableIpv4(int32_t netId, bool enable)
{
    DnsParamCache::GetInstance().SetClatDnsEnableIpv4(netId, enable);
}

int32_t DnsManager::SetResolverConfig(uint16_t netId, uint16_t baseTimeoutMillis, uint8_t retryCount,
                                      const std::vector<std::string> &servers, const std::vector<std::string> &domains)
{
    NETNATIVE_LOG_D("manager_SetResolverConfig netId[%{public}d]", netId);
    return DnsParamCache::GetInstance().SetResolverConfig(netId, baseTimeoutMillis, retryCount, servers, domains);
}

int32_t DnsManager::SetPrivateDnsConfig(int32_t mode, const std::string &hostName)
{
    NETNATIVE_LOGI("manager_SetPrivateDnsConfig mode[%{public}d]", mode);
#ifdef FEATURE_PRIVATE_DNS_ENABLE
    if (mode != NetManagerStandard::PRIVATE_DNS_MODE_OFF) {
        // Acquire the proxy before switching the resolver to loopback, so clients never point to a
        // loopback address without a listener.
        bool firstAcquire = false;
        int32_t startRet = AcquireDnsProxyListen(DnsProxyOwner::PRIVATE_DNS, firstAcquire);
        if (startRet != 0) {
            NETNATIVE_LOGE("AcquireDnsProxyListen failed, ret[%{public}d]", startRet);
            return startRet;
        }
        int32_t ret = DnsParamCache::GetInstance().SetPrivateDnsConfig(mode, hostName);
        if (ret != 0) {
            NETNATIVE_LOGE("SetPrivateDnsConfig failed, ret[%{public}d]", ret);
            if (firstAcquire) {
                (void)ReleaseDnsProxyListen(DnsProxyOwner::PRIVATE_DNS);
            }
            return ret;
        }
        return ret;
    }
#endif
    int32_t ret = DnsParamCache::GetInstance().SetPrivateDnsConfig(mode, hostName);
    if (ret != 0) {
        NETNATIVE_LOGE("SetPrivateDnsConfig failed, ret[%{public}d]", ret);
        return ret;
    }
#ifdef FEATURE_PRIVATE_DNS_ENABLE
    // The cache has already been switched back to the real nameservers before the proxy is released.
    // The proxy is kept alive if network share still needs it.
    if (IsPrivateDnsProxyHeld()) {
        (void)ReleaseDnsProxyListen(DnsProxyOwner::PRIVATE_DNS);
    }
#endif
    return ret;
}

int32_t DnsManager::GetResolverConfig(uint16_t netId, std::vector<std::string> &servers,
                                      std::vector<std::string> &domains, uint16_t &baseTimeoutMillis,
                                      uint8_t &retryCount)
{
    NETNATIVE_LOG_D("manager_GetResolverConfig netId[%{public}d]", netId);
    return DnsParamCache::GetInstance().GetResolverConfig(netId, servers, domains, baseTimeoutMillis, retryCount);
}

int32_t DnsManager::CreateNetworkCache(uint16_t netId, bool isVpnNet)
{
    NETNATIVE_LOG_D("manager_CreateNetworkCache netId[%{public}d]", netId);
    return DnsParamCache::GetInstance().CreateCacheForNet(netId, isVpnNet);
}

int32_t DnsManager::DestroyNetworkCache(uint16_t netId, bool isVpnNet)
{
    return DnsParamCache::GetInstance().DestroyNetworkCache(netId, isVpnNet);
}

void DnsManager::SetDefaultNetwork(int32_t netId)
{
    DnsParamCache::GetInstance().SetDefaultNetwork(netId);
}

void DnsManager::ShareDnsSet(uint16_t netId)
{
    dnsProxyListen_->SetParseNetId(netId);
}

int32_t DnsManager::StartDnsProxyListen(bool loopbackOnly)
{
    // Private DNS always asks for loopback; network share always asks for all interfaces.
    bool firstAcquire = false;
    return AcquireDnsProxyListen(loopbackOnly ? DnsProxyOwner::PRIVATE_DNS : DnsProxyOwner::SHARE,
                                 firstAcquire);
}

void DnsManager::StopDnsProxyListen()
{
    ReleaseDnsProxyListen(DnsProxyOwner::SHARE);
}

bool DnsManager::IsDnsProxyHeldBy(DnsProxyOwner owner) const
{
    return (owner == DnsProxyOwner::PRIVATE_DNS) ? privateDnsProxyHeld_ : shareProxyHeld_;
}

bool DnsManager::IsPrivateDnsProxyHeld()
{
    std::lock_guard<ffrt::mutex> stateLock(proxyOwnerMutex_);
    return privateDnsProxyHeld_;
}

bool DnsManager::WaitPreviousProxyStopped()
{
    {
        std::lock_guard<ffrt::mutex> stateLock(proxyOwnerMutex_);
        if (!proxyStopPending_) {
            return true;
        }
    }
    // A previous OffListen timed out. Signal the old thread again and confirm it exited before
    // starting a second listener on the same port.
    dnsProxyListen_->OffListen();
    if (!dnsProxyListen_->WaitListenStopped(DNS_PROXY_STOP_TIMEOUT_MS)) {
        NETNATIVE_LOGE("Previous dns proxy listen thread is still running");
        return false;
    }
    std::lock_guard<ffrt::mutex> stateLock(proxyOwnerMutex_);
    proxyStopPending_ = false;
    return true;
}

void DnsManager::SetProxyOwnerHeld(DnsProxyOwner owner, bool held)
{
    std::lock_guard<ffrt::mutex> stateLock(proxyOwnerMutex_);
    if (owner == DnsProxyOwner::PRIVATE_DNS) {
        privateDnsProxyHeld_ = held;
    } else {
        shareProxyHeld_ = held;
    }
}

void DnsManager::MarkProxyStartFailed()
{
    bool stopped = dnsProxyListen_->WaitListenStopped(0);
    std::lock_guard<ffrt::mutex> stateLock(proxyOwnerMutex_);
    // The proxy has been stopped, so no owner holds it anymore.
    privateDnsProxyHeld_ = false;
    shareProxyHeld_ = false;
    proxyStopPending_ = !stopped;
}

int32_t DnsManager::StopProxyListenOnRelease()
{
    dnsProxyListen_->OffListen();
    // Wait for the listen thread to exit so a following acquire cannot race with it.
    if (!dnsProxyListen_->WaitListenStopped(DNS_PROXY_STOP_TIMEOUT_MS)) {
        NETNATIVE_LOGE("DnsProxy listen thread did not stop after release");
        // Keep the proxy marked as possibly alive so no new listener is started.
        std::lock_guard<ffrt::mutex> stateLock(proxyOwnerMutex_);
        proxyStopPending_ = true;
        return NetManagerStandard::NETMANAGER_ERROR;
    }
    std::lock_guard<ffrt::mutex> stateLock(proxyOwnerMutex_);
    proxyStopPending_ = false;
    return NetManagerStandard::NETMANAGER_SUCCESS;
}

int32_t DnsManager::RebindProxyOnRelease(bool loopbackOnly)
{
    int32_t ret = EnsureDnsProxyListening(loopbackOnly);
    if (ret != NetManagerStandard::NETMANAGER_SUCCESS) {
        NETNATIVE_LOGE("Rebind dns proxy failed, ret[%{public}d]", ret);
        MarkProxyStartFailed();
    }
    return ret;
}

bool DnsManager::IsProxyAlreadyHeldLocked(DnsProxyOwner owner, bool &shareHeld)
{
    std::lock_guard<ffrt::mutex> stateLock(proxyOwnerMutex_);
    if (IsDnsProxyHeldBy(owner)) {
        return true;
    }
    // Any network share user forces the proxy to listen on all interfaces.
    shareHeld = shareProxyHeld_ || (owner == DnsProxyOwner::SHARE);
    return false;
}

int32_t DnsManager::AcquireDnsProxyListen(DnsProxyOwner owner, bool &firstAcquire)
{
    firstAcquire = false;
    // Serialize owner changes before touching the flags, mirroring ReleaseDnsProxyListen.
    std::lock_guard<ffrt::mutex> lifecycleLock(proxyLifecycleMutex_);
    bool shareHeld = false;
    if (IsProxyAlreadyHeldLocked(owner, shareHeld)) {
        return NetManagerStandard::NETMANAGER_SUCCESS;
    }
    if (!WaitPreviousProxyStopped()) {
        return NetManagerStandard::NETMANAGER_ERROR;
    }
    int32_t ret = EnsureDnsProxyListening(!shareHeld);
    if (ret != NetManagerStandard::NETMANAGER_SUCCESS) {
        NETNATIVE_LOGE("EnsureDnsProxyListening failed, ret[%{public}d]", ret);
        MarkProxyStartFailed();
        return ret;
    }
    SetProxyOwnerHeld(owner, true);
    firstAcquire = true;
    return NetManagerStandard::NETMANAGER_SUCCESS;
}

bool DnsManager::NoProxyOwnerHeld() const
{
    return !privateDnsProxyHeld_ && !shareProxyHeld_;
}

bool DnsManager::NeedRebindOnRelease(bool needStop, bool loopbackOnly) const
{
    if (needStop) {
        return false;
    }
    if (!dnsProxyListen_->IsListening()) {
        return false;
    }
    return dnsProxyListen_->IsBindLoopbackOnly() != loopbackOnly;
}

int32_t DnsManager::ReleaseDnsProxyListen(DnsProxyOwner owner)
{
    // Serialize with Acquire first, then snapshot the flags so a concurrent acquire cannot start a
    // listener between the snapshot and the stop/rebind below.
    std::lock_guard<ffrt::mutex> lifecycleLock(proxyLifecycleMutex_);
    bool needStop = false;
    bool needRebind = false;
    bool loopbackOnly = false;
    {
        std::lock_guard<ffrt::mutex> stateLock(proxyOwnerMutex_);
        if (owner == DnsProxyOwner::PRIVATE_DNS) {
            privateDnsProxyHeld_ = false;
        } else {
            shareProxyHeld_ = false;
        }
        needStop = NoProxyOwnerHeld();
        // Network share still holds the proxy, so it must stay on all interfaces. Otherwise
        // private DNS is the only user and the proxy must be rebound to loopback.
        loopbackOnly = !shareProxyHeld_;
        needRebind = NeedRebindOnRelease(needStop, loopbackOnly);
    }
    if (needStop) {
        return StopProxyListenOnRelease();
    }
    if (needRebind) {
        return RebindProxyOnRelease(loopbackOnly);
    }
    return NetManagerStandard::NETMANAGER_SUCCESS;
}

int32_t DnsManager::PrepareDnsProxyRebind(bool loopbackOnly, bool &alreadyListening)
{
    alreadyListening = false;
    if (!dnsProxyListen_->IsListening()) {
        return NetManagerStandard::NETMANAGER_SUCCESS;
    }
    if (dnsProxyListen_->IsBindLoopbackOnly() == loopbackOnly) {
        alreadyListening = true;
        return NetManagerStandard::NETMANAGER_SUCCESS;
    }
    NETNATIVE_LOGI("DnsProxy rebind, loopbackOnly:%{public}d -> %{public}d",
                   dnsProxyListen_->IsBindLoopbackOnly(), loopbackOnly);
    dnsProxyListen_->OffListen();
    if (!dnsProxyListen_->WaitListenStopped(DNS_PROXY_STOP_TIMEOUT_MS)) {
        NETNATIVE_LOGE("DnsProxy listen thread did not stop, skip rebind");
        return NetManagerStandard::NETMANAGER_ERROR;
    }
    return NetManagerStandard::NETMANAGER_SUCCESS;
}

int32_t DnsManager::StartProxyThreadAndWait()
{
    std::shared_ptr<DnsProxyListen> proxy = dnsProxyListen_;
    auto listenPromise = std::make_shared<std::promise<bool>>();
    auto listenFuture = listenPromise->get_future();
    auto settled = std::make_shared<std::atomic<bool>>(false);
    std::thread t([proxy, listenPromise, settled] () {
        auto complete = [listenPromise, settled](bool success) {
            bool expected = false;
            if (settled->compare_exchange_strong(expected, true)) {
                listenPromise->set_value(success);
            }
        };
        NETNATIVE_LOG_D("begin StartProxyListen");
        // The start may have been cancelled (OffListen) before this thread got scheduled.
        if (!proxy->IsListening()) {
            complete(false);
            return;
        }
        proxy->StartListen(complete);
    });
    pthread_setname_np(t.native_handle(), "DnsPxyListen");
    t.detach();
    if (listenFuture.wait_for(std::chrono::milliseconds(DNS_PROXY_STOP_TIMEOUT_MS)) !=
        std::future_status::ready) {
        NETNATIVE_LOGE("StartDnsProxyListen timed out");
        dnsProxyListen_->OffListen();
        (void)dnsProxyListen_->WaitListenStopped(DNS_PROXY_STOP_TIMEOUT_MS);
        return NetManagerStandard::NETMANAGER_ERROR;
    }
    if (!listenFuture.get()) {
        NETNATIVE_LOGE("StartDnsProxyListen failed");
        dnsProxyListen_->OffListen();
        (void)dnsProxyListen_->WaitListenStopped(DNS_PROXY_STOP_TIMEOUT_MS);
        return NetManagerStandard::NETMANAGER_ERROR;
    }
    return NetManagerStandard::NETMANAGER_SUCCESS;
}

int32_t DnsManager::EnsureDnsProxyListening(bool loopbackOnly)
{
    bool alreadyListening = false;
    int32_t ret = PrepareDnsProxyRebind(loopbackOnly, alreadyListening);
    if ((ret != NetManagerStandard::NETMANAGER_SUCCESS) || alreadyListening) {
        return ret;
    }
    dnsProxyListen_->SetBindLoopbackOnly(loopbackOnly);
    dnsProxyListen_->OnListen();
    return StartProxyThreadAndWait();
}

void DnsManager::GetDumpInfo(std::string &info)
{
    NETNATIVE_LOG_D("Get dump info");
    DnsParamCache::GetInstance().GetDumpInfo(info);
}

int32_t DnsManager::GetAddrInfo(const std::string &hostName, const std::string &serverName, const AddrInfo &hints,
                                uint16_t netId, std::vector<AddrInfo> &res)
{
    if (netId == 0) {
        netId = DnsParamCache::GetInstance().GetDefaultNetwork();
        NETNATIVE_LOG_D("DnsManager DnsGetaddrinfo netId == 0 defaultNetId_ : %{public}d", netId);
    }
    struct addrinfo hint = {};
    struct addrinfo *result;
    struct queryparam qparam = {};

    if ((hostName.size() == 0) && (serverName.size() == 0)) {
        return -1;
    }

    qparam.qp_netid = netId;
    qparam.qp_type = 1;

    hint.ai_family = hints.aiFamily;
    hint.ai_flags = hints.aiFlags;
    hint.ai_protocol = hints.aiProtocol;
    hint.ai_socktype = hints.aiSockType;
 
    int32_t ret = getaddrinfo_ext(((hostName.size() == 0) ? NULL : hostName.c_str()),
                                  ((serverName.size() == 0) ? NULL : serverName.c_str()),
                                  &hint, &result, &qparam);
    if (ret == 0) {
        ret = FillAddrInfo(res, result);
        freeaddrinfo(result);
    }

    return ret;
}

int32_t DnsManager::RegisterDnsResultCallback(const sptr<NetsysNative::INetDnsResultCallback> &callback,
                                              uint32_t timeStep)
{
    return DnsQualityDiag::GetInstance().RegisterResultListener(callback, timeStep);
}

int32_t DnsManager::UnregisterDnsResultCallback(const sptr<NetsysNative::INetDnsResultCallback> &callback)
{
    return DnsQualityDiag::GetInstance().UnregisterResultListener(callback);
}

int32_t DnsManager::AddUidRange(int32_t netId, const std::vector<NetManagerStandard::UidRange> &uidRanges)
{
    NETNATIVE_LOG_D("DnsManager::AddUidRange");
    return DnsParamCache::GetInstance().AddUidRange(netId, uidRanges);
}

int32_t DnsManager::DelUidRange(int32_t netId, const std::vector<NetManagerStandard::UidRange> &uidRanges)
{
    NETNATIVE_LOG_D("DnsManager::DelUidRange");
    return DnsParamCache::GetInstance().DelUidRange(netId, uidRanges);
}

int32_t DnsManager::FillAddrInfo(std::vector<AddrInfo> &addrInfo, addrinfo *res)
{
    int32_t resNum = 0;
    addrinfo *tmp = res;

    while (tmp) {
        AddrInfo info;
        info.aiFlags = static_cast<int32_t>(tmp->ai_flags);
        info.aiFamily = static_cast<int32_t>(tmp->ai_family);
        info.aiSockType = static_cast<int32_t>(tmp->ai_socktype);
        info.aiProtocol = static_cast<int32_t>(tmp->ai_protocol);
        info.aiAddrLen = tmp->ai_addrlen;
        // LCOV_EXCL_START
        if (tmp->ai_addr != nullptr) {
            if (memcpy_s(&info.aiAddr, sizeof(info.aiAddr), tmp->ai_addr, tmp->ai_addrlen) != 0) {
                NETNATIVE_LOGE("memcpy_s failed");
                return -1;
            }
        } else {
            info.aiAddrLen = 0;
        }
        if (tmp->ai_canonname != nullptr) {
            if (strcpy_s(info.aiCanonName, sizeof(info.aiCanonName), tmp->ai_canonname) != 0) {
                NETNATIVE_LOGE("strcpy_s failed");
                return -1;
            }
        }
        // LCOV_EXCL_STOP
        ++resNum;
        addrInfo.emplace_back(info);
        tmp = tmp->ai_next;
        if (resNum >= MAX_RESULTS) {
            break;
        }
    }
    NETNATIVE_LOGI("FillAddrInfo %{public}d", resNum);
    return 0;
}

#ifdef FEATURE_NET_FIREWALL_ENABLE
int32_t DnsManager::SetFirewallCurrentUserId(int32_t userId)
{
    return DnsParamCache::GetInstance().SetFirewallCurrentUserId(userId);
}

int32_t DnsManager::SetFirewallRules(NetFirewallRuleType type, const std::vector<sptr<NetFirewallBaseRule>> &ruleList,
                                     bool isFinish)
{
    int32_t ret = DnsParamCache::GetInstance().SetFirewallRules(type, ruleList, isFinish);
    if (ret != 0) {
        return ret;
    }
    EeffectDomainRules(type, ruleList, isFinish);
    return 0;
}

void DnsManager::EeffectDomainRules(NetFirewallRuleType type, const std::vector<sptr<NetFirewallBaseRule>> &ruleList,
                                    bool isFinish)
{
    if (type != NetFirewallRuleType::RULE_DOMAIN || firewallDomainRulesQueue_ == nullptr) {
        return;
    }
    std::weak_ptr<DnsManager> wp = shared_from_this();
    firewallDomainRulesQueue_->submit([wp, ruleList, isFinish]() {
        auto sharedSelf = wp.lock();
        if (sharedSelf == nullptr) {
            return;
        }
        for (auto &rule : ruleList) {
            auto domainRule = firewall_rule_cast<NetFirewallDomainRule>(rule);
            if (domainRule == nullptr || domainRule->ruleAction != FirewallRuleAction::RULE_ALLOW) {
                continue;
            }
            sharedSelf->firewallDomainRules_.emplace_back(domainRule);
        }
        if (!isFinish) {
            return;
        }
        for (auto &rule : sharedSelf->firewallDomainRules_) {
            for (auto &domain : rule->domains) {
                AddrInfo addrInfo = {};
                addrInfo.aiFamily = AF_UNSPEC;
                addrInfo.aiSockType = SOCK_STREAM;
                addrInfo.aiProtocol = IPPROTO_TCP;
                std::vector<AddrInfo> res;
                sharedSelf->GetAddrInfo(domain.domain, "", addrInfo, 0, res);
            }
        }
        sharedSelf->firewallDomainRules_.clear();
    });
}

int32_t DnsManager::ClearFirewallRules(NetFirewallRuleType type)
{
    return DnsParamCache::GetInstance().ClearFirewallRules(type);
}
#endif

#ifdef FEATURE_NET_FIREWALL_ENABLE
void DnsManager::RegisterFirewallDnsProviders()
{
    auto bpf = OHOS::NetManagerStandard::NetsysBpfNetFirewall::GetInstance();
    if (bpf == nullptr) {
        NETNATIVE_LOGE("RegisterFirewallDnsProviders: bpf firewall instance is null");
        return;
    }
    /* Server-set provider: stateless read of DnsParamCache — no lifetime
     * coupling to this manager. Per-user: base chain UNION that user's
     * RULE_DNS servers — the resolver face substitutes RULE_DNS servers
     * into per-app configs, so the authorization face must recognize them
     * or default-deny drops every query to them at the DNS gate. */
    bpf->RegisterDnsServerSetProvider([](int32_t userId, std::vector<std::string> &servers) {
        return DnsParamCache::GetInstance().GetAuthorizedDnsServers(userId, servers);
    });
    /* Pre-warm resolver: weak_ptr only — the bpf singleton may outlive this
     * manager, a dangling strong ref must never keep it half-alive. */
    std::weak_ptr<DnsManager> wp = shared_from_this();
    bpf->RegisterDnsPrewarmResolver([wp](const std::string &host, std::vector<std::string> &ips) {
        auto self = wp.lock();
        if (self == nullptr) {
            return static_cast<int32_t>(-1);
        }
        return self->ResolveForPrewarm(host, ips);
    });
    /* Cache-flush provider: stateless singleton call — same no-lifetime-
     * coupling contract as the server-set provider. Fired after every
     * completed rule/default mutation so allow-era cached answers cannot
     * bypass a newly set deny (cache2 hits serve without re-adjudication). */
    bpf->RegisterDnsCacheFlushProvider([]() { return DnsParamCache::GetInstance().FlushAllDnsCache(); });
}
#endif

int32_t DnsManager::ResolveForPrewarm(const std::string &host, std::vector<std::string> &ips)
{
    /* System identity: this process is the resolver host itself (qp_type=1
     * query path, no app report) — the same query shape EeffectDomainRules
     * uses for its user-space cache warm-up. */
    AddrInfo hints = {};
    hints.aiFamily = AF_UNSPEC;
    hints.aiSockType = SOCK_STREAM;
    hints.aiProtocol = IPPROTO_TCP;
    std::vector<AddrInfo> res;
    if (GetAddrInfo(host, "", hints, 0, res) != 0 || res.empty()) {
        NETNATIVE_LOGW("ResolveForPrewarm: resolve failed: %{public}s", host.c_str());
        return -1;
    }
    for (const auto &ai : res) {
        char buf[INET6_ADDRSTRLEN] = { 0 };
        const struct sockaddr *sa = &ai.aiAddr.sa;
        if (sa->sa_family == AF_INET) {
            auto *sin = reinterpret_cast<const struct sockaddr_in *>(sa);
            if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf)) != nullptr) {
                ips.emplace_back(buf);
            }
            continue;
        }
        if (sa->sa_family == AF_INET6) {
            auto *sin6 = reinterpret_cast<const struct sockaddr_in6 *>(sa);
            if (inet_ntop(AF_INET6, &sin6->sin6_addr, buf, sizeof(buf)) != nullptr) {
                ips.emplace_back(buf);
            }
        }
    }
    return ips.empty() ? -1 : 0;
}

int32_t DnsManager::SetUserDefinedServerFlag(uint16_t netId, bool flag)
{
    NETNATIVE_LOGI("manager_SetUserDefinedServerFlag netId[%{public}d] flag[%{public}d]", netId, flag);
    return DnsParamCache::GetInstance().SetUserDefinedServerFlag(netId, flag);
}

int32_t DnsManager::SetNetworkDnsFamilyCapability(uint16_t netId, bool ipv4Enable, bool ipv6Enable)
{
    NETNATIVE_LOGI("SetNetworkDnsFamilyCapability netId[%{public}d], ipv4[%{public}d], ipv6[%{public}d]",
        netId, ipv4Enable, ipv6Enable);
    return DnsParamCache::GetInstance().SetNetworkDnsFamilyCapability(netId, ipv4Enable, ipv6Enable);
}

int32_t DnsManager::FlushDnsCache(uint16_t netId)
{
    NETNATIVE_LOGI("manager_FlushDnsCache netId[%{public}d]", netId);
    return DnsParamCache::GetInstance().FlushDnsCache(netId);
}

int32_t DnsManager::SetIpv6UidBlackList(std::vector<int32_t> &netIds, int32_t uid)
{
    if (uid < 0) {
        NETNATIVE_LOGE("manager_SetIpv6UidBlackList invalid uid:%{public}d", uid);
        return NetManagerStandard::NETMANAGER_ERR_PARAMETER_ERROR;
    }
    NETNATIVE_LOGI("manager_SetIpv6UidBlackList uid:%{public}d", uid);
    DnsParamCache::GetInstance().SetIpv6UidBlackList(netIds, static_cast<uint32_t>(uid));
    return 0;
}

int32_t DnsManager::SetPresetDomains(const std::map<uint32_t, std::vector<std::string>> &domains)
{
    NETNATIVE_LOGI("manager_SetPresetDomains uid num:%{public}zu", domains.size());
    DnsParamCache::GetInstance().SetPresetDomains(domains);
    return 0;
}

} // namespace nmd
} // namespace OHOS
