/*
 * Copyright (c) 2022 Huawei Device Co., Ltd.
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
#include "dns_param_cache.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <set>

#include "net_manager_constants.h"
#include "netmanager_base_common_utils.h"
#include "netnative_log_wrapper.h"
#include "parameters.h"
#ifdef FEATURE_PRIVATE_DNS_ENABLE
#include "private_dns_resolver.h"
#endif

#ifdef FEATURE_NET_FIREWALL_ENABLE
#include "bpf_netfirewall.h"
#include "netfirewall_parcel.h"
#include <ctime>
#endif

namespace OHOS::nmd {
using namespace OHOS::NetManagerStandard::CommonUtils;
namespace {
void GetVectorData(const std::vector<std::string> &data, std::string &result)
{
    result.append("{ ");
    std::for_each(data.begin(), data.end(), [&result](const auto &str) { result.append(ToAnonymousIp(str) + ", "); });
    result.append("}\n");
}
constexpr int RES_TIMEOUT = 4000;    // min. milliseconds between retries
constexpr int RES_DEFAULT_RETRY = 2; // Default
constexpr uint32_t DECIMAL_BASE = 10;

std::vector<std::string> ExtractIpStrings(const AddrInfo &addrInfo)
{
    std::vector<std::string> ipAddresses;
    char ipStr[INET6_ADDRSTRLEN] = {0};
    if (addrInfo.aiFamily == AF_INET) {
        if (inet_ntop(AF_INET, &addrInfo.aiAddr.sin.sin_addr, ipStr, sizeof(ipStr)) != nullptr) {
            ipAddresses.push_back(ipStr);
        }
    } else if (addrInfo.aiFamily == AF_INET6) {
        if (inet_ntop(AF_INET6, &addrInfo.aiAddr.sin6.sin6_addr, ipStr, sizeof(ipStr)) != nullptr) {
            ipAddresses.push_back(ipStr);
        }
    }
    return ipAddresses;
}

// The resolv client sends the cache key name as "host serv ai_family ai_flags ai_protocol ai_socktype"
// (MakeKey in netsys_client.c) with an embedded trailing NUL, while preset domain matching expects the
// bare host. Host names cannot contain spaces, so strip the decoration before matching, otherwise
// both the exact compare and the suffix match always fail.
std::string GetBareHostName(const std::string &name)
{
    std::string host = name;
    if (!host.empty() && host.back() == '\0') {
        host.pop_back();
    }
    size_t spacePos = host.find(' ');
    if (spacePos != std::string::npos) {
        host.resize(spacePos);
    }
    return host;
}
} // namespace

DnsParamCache::DnsParamCache() : defaultNetId_(0)
{
}

bool DnsParamCache::IsValidPresetDomain(const std::string &domain)
{
    if (domain.empty() || domain.size() > DNS_DOMAIN_NAME_SIZE) {
        return false;
    }
    for (char c : domain) {
        if (!isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-') {
            return false;
        }
    }
    return true;
}

void DnsParamCache::SetPresetDomains(const std::map<uint32_t, std::vector<std::string>> &domains)
{
    size_t uidNum = domains.size();
    // Drop invalid entries at the door: an abnormally long or malformed domain must not
    // reside in presetDomains_ and participate in the per-host matching
    std::map<uint32_t, std::vector<std::string>> validDomains;
    for (const auto &item : domains) {
        std::vector<std::string> accepted;
        for (const auto &domain : item.second) {
            if (!IsValidPresetDomain(domain)) {
                NETNATIVE_LOGE("SetPresetDomains skip invalid preset domain, uid:%{public}u, size:%{public}zu",
                               item.first, domain.size());
                continue;
            }
            accepted.push_back(domain);
        }
        if (!accepted.empty()) {
            validDomains[item.first] = accepted;
        }
    }
    {
        std::lock_guard<ffrt::mutex> guard(presetDomainsMutex_);
        presetDomains_ = std::move(validDomains);
        // dns_ip_to_domain_map is written only by the preset domain pipeline and SetPresetDomains is
        // a full replacement, so stale entries of removed domains (including the empty case) must be
        // cleared while holding the same lock to serialize with SyncDnsResultToBpfMap
        ClearPresetDomainIps();
        // A full replacement resets the shared-IP eviction memory too: the new preset list
        // re-judges every IP from scratch, and collisions re-detect on the next resolutions
        sharedPresetConflictIps_.clear();
        if (!presetDomains_.empty()) {
            // Cached results of the newly delivered preset domains may contain AAAA records resolved
            // while the domain was not preset, which would bypass the skip-AAAA single A query on
            // cache hit, so purge them to force fresh single A queries
            ClearPresetDomainDnsCache();
        }
    }
    NETNATIVE_LOGI("SetPresetDomains uid num:%{public}zu", uidNum);
}

std::map<uint32_t, std::vector<std::string>> DnsParamCache::GetPresetDomains() const
{
    // Return by value: a const reference would dangle after the lock is released and race with
    // SetPresetDomains, the map is small so the copy cost is acceptable
    std::lock_guard<ffrt::mutex> guard(presetDomainsMutex_);
    return presetDomains_;
}

std::string DnsParamCache::TrimHostName(const std::string &hostName)
{
    // The resolv client sends the host name with a trailing NUL (nameLen = strlen + 1), and the
    // receiver keeps it verbatim in the std::string. Trim it before matching, otherwise both the
    // exact compare and the dot-separator index of the suffix match are shifted and always fail
    std::string host = hostName;
    if (!host.empty() && host.back() == '\0') {
        host.pop_back();
    }
    // Trim the optional trailing dot of an FQDN before matching
    if (!host.empty() && host.back() == '.') {
        host.pop_back();
    }
    return host;
}

bool DnsParamCache::MatchPresetDomainLocked(const std::vector<std::string> &domains, const std::string &bareHost)
{
    // The host must already be trimmed by TrimHostName; matching must not copy it per uid/domain
    for (const auto &presetDomain : domains) {
        if (bareHost == presetDomain) {
            return true;
        }
        if (bareHost.length() > presetDomain.length() + 1 &&
            bareHost.compare(bareHost.length() - presetDomain.length(), presetDomain.length(), presetDomain) == 0 &&
            bareHost[bareHost.length() - presetDomain.length() - 1] == '.') {
            return true;
        }
    }
    return false;
}

bool DnsParamCache::IsPresetDomainLocked(uint32_t uid, const std::string &hostName) const
{
    auto uidIter = presetDomains_.find(uid);
    if (uidIter == presetDomains_.end()) {
        return false;
    }
    std::string host = TrimHostName(hostName);
    return MatchPresetDomainLocked(uidIter->second, host);
}

bool DnsParamCache::IsPresetDomain(uint32_t uid, const std::string &hostName) const
{
    std::lock_guard<ffrt::mutex> guard(presetDomainsMutex_);
    return IsPresetDomainLocked(uid, hostName);
}

DnsParamCache &DnsParamCache::GetInstance()
{
    static DnsParamCache instance;
    return instance;
}

std::vector<std::string> DnsParamCache::SelectNameservers(const std::vector<std::string> &servers)
{
    std::vector<std::string> res = servers;
    if (res.size() > MAX_SERVER_NUM_EXT - 1) {
        res.resize(MAX_SERVER_NUM_EXT - 1);
    }
    return res;
}

std::vector<std::string> DnsParamCache::RemoveDuplicateNameservers(const std::vector<std::string> &servers)
{
    std::set<std::string> seen;
    std::vector<std::string> res;
    for (const auto& server : servers) {
        if (seen.find(server) == seen.end()) {
            seen.insert(server);
            res.push_back(server);
        }
    }
    return res;
}

namespace {
bool IsPrivateDnsModeValid(int32_t mode)
{
    return mode >= NetManagerStandard::PRIVATE_DNS_MODE_OFF && mode <= NetManagerStandard::PRIVATE_DNS_MODE_STRICT;
}

bool IsPrivateDnsHostNameValid(int32_t mode, const std::string &hostName)
{
    if (hostName.empty()) {
        return mode != NetManagerStandard::PRIVATE_DNS_MODE_STRICT;
    }
    return NetManagerStandard::IsValidPrivateDnsHostName(hostName);
}

bool IsPrivateDnsConfigSame(int32_t currentMode, const std::string &currentHostName, int32_t mode,
                            const std::string &hostName)
{
    return (currentMode == mode) && (currentHostName == hostName);
}
} // namespace

int32_t DnsParamCache::SetPrivateDnsConfig(int32_t mode, const std::string &hostName)
{
    NETNATIVE_LOG_D("DnsParamCache::SetPrivateDnsConfig, mode:%{public}d", mode);
    std::string normalizedHostName = NetManagerStandard::NormalizePrivateDnsHostName(hostName);
    if (!IsPrivateDnsModeValid(mode)) {
        NETNATIVE_LOGE("DnsParamCache::SetPrivateDnsConfig invalid mode:%{public}d", mode);
        return -EINVAL;
    }
    if (!IsPrivateDnsHostNameValid(mode, normalizedHostName)) {
        NETNATIVE_LOGE("DnsParamCache::SetPrivateDnsConfig invalid hostName, mode:%{public}d", mode);
        return -EINVAL;
    }

    {
        std::lock_guard<std::mutex> guard(privateDnsMutex_);
        if (IsPrivateDnsConfigSame(privateDnsMode_, privateDnsServerName_, mode, normalizedHostName)) {
            return 0;
        }
        privateDnsMode_ = mode;
        privateDnsServerName_ = normalizedHostName;
    }
#ifdef FEATURE_PRIVATE_DNS_ENABLE
    // The server or mode changed, so cached TLS connections must not be reused.
    PrivateDnsResolver::ClearConnectionCache();
#endif

    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    for (auto &it : serverConfigMap_) {
        it.second.GetCache().Clear();
        it.second.ClearNodataCache();
        it.second.ClearIpv6UidBlackList();
    }
    return 0;
}

int32_t DnsParamCache::GetPrivateDnsConfig(int32_t &mode, std::string &hostName) const
{
    std::lock_guard<std::mutex> guard(privateDnsMutex_);
    mode = privateDnsMode_;
    hostName = privateDnsServerName_;
    return 0;
}

int32_t DnsParamCache::CreateCacheForNet(uint16_t netId, bool isVpnNet)
{
    NETNATIVE_LOGI("DnsParamCache::CreateCacheForNet, netid:%{public}d,", netId);
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it != serverConfigMap_.end()) {
        NETNATIVE_LOGE("DnsParamCache::CreateCacheForNet, netid already exist, no need to create");
        return -EEXIST;
    }
    serverConfigMap_[netId].SetNetId(netId);
    if (isVpnNet) {
        NETNATIVE_LOGI("DnsParamCache::CreateCacheForNet clear all dns cache when vpn net create");
        for (auto iterator = serverConfigMap_.begin(); iterator != serverConfigMap_.end(); iterator++) {
            iterator->second.GetCache().Clear();
            iterator->second.ClearNodataCache();
            iterator->second.ClearIpv6UidBlackList();
        }
    }
    return 0;
}

int32_t DnsParamCache::DestroyNetworkCache(uint16_t netId, bool isVpnNet)
{
    NETNATIVE_LOGI("DnsParamCache::DestroyNetworkCache, netid:%{public}d, %{public}d", netId, isVpnNet);
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        return -ENOENT;
    }
    serverConfigMap_.erase(it);
    if (defaultNetId_ == netId) {
        defaultNetId_ = 0;
    }
    if (isVpnNet) {
        NETNATIVE_LOGI("DnsParamCache::DestroyNetworkCache clear all dns cache when vpn net destroy");
        for (auto it = serverConfigMap_.begin(); it != serverConfigMap_.end(); it++) {
            it->second.GetCache().Clear();
            it->second.ClearNodataCache();
            it->second.ClearIpv6UidBlackList();
        }
    }
#ifdef FEATURE_NET_FIREWALL_ENABLE
    /* Sync timing: the destroyed network's servers leave the union —
     * re-sync (safe under cacheMutex_, see SetResolverConfig). */
    NetsysBpfNetFirewall::GetInstance()->NotifyDnsResolverChanged();
#endif
    return 0;
}

int32_t DnsParamCache::SetResolverConfig(uint16_t netId, uint16_t baseTimeoutMsec, uint8_t retryCount,
                                         const std::vector<std::string> &servers,
                                         const std::vector<std::string> &domains)
{
    std::vector<std::string> nameservers = SelectNameservers(servers);
    NETNATIVE_LOG_D("DnsParamCache::SetResolverConfig, netid:%{public}d, numServers:%{public}d,", netId,
                    static_cast<int>(nameservers.size()));

    std::lock_guard<ffrt::mutex> guard(cacheMutex_);

    // select_domains
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        NETNATIVE_LOGE("DnsParamCache::SetResolverConfig failed, netid is non-existent");
        return -ENOENT;
    }

    auto uniqueServers = RemoveDuplicateNameservers(servers);
    auto oldDnsServers = it->second.GetServers();
    std::sort(oldDnsServers.begin(), oldDnsServers.end());

    auto newDnsServers = uniqueServers;
    std::sort(newDnsServers.begin(), newDnsServers.end());

    bool serversChanged = (oldDnsServers != newDnsServers);
    if (serversChanged) {
        it->second.GetCache().Clear();
        it->second.ClearNodataCache();
        it->second.ClearIpv6UidBlackList();
    }

    it->second.SetNetId(netId);
    it->second.SetServers(uniqueServers);
    it->second.SetDomains(domains);
    if (retryCount == 0) {
        it->second.SetRetryCount(RES_DEFAULT_RETRY);
    } else {
        it->second.SetRetryCount(retryCount);
    }
    if (baseTimeoutMsec == 0) {
        it->second.SetTimeoutMsec(RES_TIMEOUT);
    } else {
        it->second.SetTimeoutMsec(baseTimeoutMsec);
    }
#ifdef FEATURE_NET_FIREWALL_ENABLE
    /* Skip the sync fan-out when the server set is unchanged —
     * DHCP renewals re-push identical configs and would otherwise fan out a
     * per-user ffrt sync task + pre-warm trigger for nothing. Timing note
     * (解析器集变更): notifying while still holding cacheMutex_ is
     * deadlock-free — the bpf layer acquires dnsServerMutex_ only one way
     * and never takes cacheMutex_ (or any lock) while holding it; the async
     * sync task blocks here until release. */
    if (serversChanged) {
        NetsysBpfNetFirewall::GetInstance()->NotifyDnsResolverChanged();
    }
#endif
    return 0;
}

void DnsParamCache::SetDefaultNetwork(int32_t netId)
{
    defaultNetId_ = netId;
#ifdef FEATURE_NET_FIREWALL_ENABLE
    /* Sync timing (网络切换): the default network's server set leads
     * the union, a switch re-ranks it — re-sync. */
    NetsysBpfNetFirewall::GetInstance()->NotifyDnsResolverChanged();
#endif
}

int32_t DnsParamCache::GetBaseDnsServers(std::vector<std::string> &servers)
{
    /* BASE chain only. The union covers every configured
     * network — an app resolves via whichever network it is bound to, so the
     * authorization map must recognize all system resolver targets; the
     * default network leads so the per-user cap favors it. */
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    std::vector<std::string> ordered;
    std::set<std::string> seen;
    AppendBaseDnsServersLocked(ordered, seen);
    servers = std::move(ordered);
    return 0;
}

void DnsParamCache::AppendBaseDnsServersLocked(std::vector<std::string> &ordered, std::set<std::string> &seen)
{
    /* BASE chain segment of the authorization set: default network's
     * servers must stay FIRST in insertion order — BuildDnsServerKeys
     * truncates at DNS_SERVER_MAX_PER_USER per user and must never drop a
     * default-network resolver in favor of a lexicographically-smaller
     * secondary one (or, after the union, in favor of a RULE_DNS server). */
    uint16_t defaultNetId = static_cast<uint16_t>(defaultNetId_.load());
    auto addConfig = [&ordered, &seen](const DnsResolvConfig &config) {
        for (const auto &server : config.GetServers()) {
            if (seen.insert(server).second) {
                ordered.push_back(server);
            }
        }
    };
    auto defIt = serverConfigMap_.find(defaultNetId);
    if (defIt != serverConfigMap_.end()) {
        addConfig(defIt->second);
    }
    for (const auto &entry : serverConfigMap_) {
        if (entry.first == defaultNetId) {
            continue;
        }
        addConfig(entry.second);
    }
}

std::string DnsParamCache::GetPublicDnsBackupServer()
{
    /* Single read point for the public backup server — the app face
     * (AddPublicDnsServers/AddPublicDnsServersExt in dns_resolv_listen)
     * and the authorization face (GetAuthorizedDnsServers) both consume
     * this, so the parameter value can never diverge between the two.
     * Not firewall-gated: the resolver-config tail entry exists with or
     * without the firewall feature. */
    return OHOS::system::GetParameter(PUBLIC_DNS_SERVER, "");
}

void DnsParamCache::EnableIpv6(uint16_t netId, bool enable)
{
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("get Config failed: netid is not have netid:%{public}d,", netId);
        return;
    }

    it->second.EnableIpv6(enable);
}

bool DnsParamCache::IsIpv6Enable(uint16_t netId)
{
    return IsIpFamilyEnable(netId, IpFamily::IPv6);
}

bool DnsParamCache::IsIpv6Enable(uint16_t netId, uint32_t uid)
{
    return IsIpFamilyEnable(netId, uid, IpFamily::IPv6);
}

void DnsParamCache::EnableIpv4(uint16_t netId)
{
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("EnableIpv4 netid:%{public}d,", netId);
        return;
    }

    it->second.EnableIpv4();
}

void DnsParamCache::SetClatDnsEnableIpv4(int32_t netId, bool enable)
{
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    if (netId < 0 || netId > UINT16_MAX) {
        NETNATIVE_LOGI("SetClatDnsEnableIpv4 invalid netId");
        return;
    }
    auto it = serverConfigMap_.find(static_cast<uint16_t>(netId));
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("SetClatDnsEnableIpv4 netid:%{public}d,", netId);
        return;
    }
    NETNATIVE_LOGI("DnsParamCache SetClatDnsEnableIpv4, enable =%{public}d", enable);
    it->second.SetClatDnsEnableIpv4(enable);
}

bool DnsParamCache::IsIpv4Enable(uint16_t netId)
{
    return IsIpFamilyEnable(netId, IpFamily::IPv4);
}

bool DnsParamCache::IsIpv4Enable(uint16_t netId, uint32_t uid)
{
    return IsIpFamilyEnable(netId, uid, IpFamily::IPv4);
}

bool DnsParamCache::IsIpFamilyEnable(DnsResolvConfig &config, IpFamily family)
{
    if (family == IpFamily::IPv6) {
        return config.IsIpv6Enable();
    }
    return config.IsIpv4Enable() || config.IsClatIpv4Enable();
}

bool DnsParamCache::IsIpFamilyEnable(uint16_t netId, IpFamily family)
{
    if (netId == 0) {
        netId = defaultNetId_;
    }

    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("get Config failed: netid is not have netid:%{public}d,", netId);
        return false;
    }
    return IsIpFamilyEnable(it->second, family);
}

bool DnsParamCache::IsIpFamilyEnable(uint16_t netId, uint32_t uid, IpFamily family)
{
    if (netId != 0) {
        return IsIpFamilyEnable(netId, family);
    }

    std::lock_guard<ffrt::mutex> uidLock(uidRangeMutex_);
    std::lock_guard<ffrt::mutex> cacheLock(cacheMutex_);
    for (const auto &range : vpnUidRanges_) {
        if (static_cast<int64_t>(uid) >= range.begin_ && static_cast<int64_t>(uid) <= range.end_) {
            auto it = serverConfigMap_.find(range.netId_);
            if (it != serverConfigMap_.end()) {
                return IsIpFamilyEnable(it->second, family);
            }
        }
    }
    auto it = serverConfigMap_.find(defaultNetId_);
    return it != serverConfigMap_.end() && IsIpFamilyEnable(it->second, family);
}

int32_t DnsParamCache::SetNetworkDnsFamilyCapability(uint16_t netId, bool ipv4Enable, bool ipv6Enable)
{
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        NETNATIVE_LOGE("SetNetworkDnsFamilyCapability failed, netid:%{public}d does not exist", netId);
        return -ENOENT;
    }
    if (it->second.IsIpv4Enable() != ipv4Enable || it->second.IsIpv6Enable() != ipv6Enable) {
        it->second.GetCache().Clear();
        it->second.ClearNodataCache();
        it->second.ClearIpv6UidBlackList();
    }
    it->second.EnableIpv4(ipv4Enable);
    it->second.EnableIpv6(ipv6Enable);
    return 0;
}

int32_t DnsParamCache::GetResolverConfigForApp(uint16_t netId, uint32_t appUid, std::vector<std::string> &servers,
                                               std::vector<std::string> &domains, uint16_t &baseTimeoutMsec,
                                               uint8_t &retryCount)
{
    if (netId == 0) {
        netId = defaultNetId_;
        NETNATIVE_LOG_D("defaultNetId_ = [%{public}u]", netId);
    }

    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("get Config failed: netid is not have netid:%{public}d,", netId);
        return -ENOENT;
    }

    servers = it->second.GetServers();
#ifdef FEATURE_NET_FIREWALL_ENABLE
    /* RULE_DNS substitution keyed on the EXPLICIT appUid — per-request
     * state only, no cross-request residue (the former singleton
     * callingUid_ raced concurrent resolver requests and leaked one
     * request's uid into the next). GetDnsServersByAppUid returns false
     * when it collected no usable server, so an empty-primary/standby
     * rule never wipes the base chain. */
    std::vector<std::string> dns;
    if (GetDnsServersByAppUid(static_cast<int32_t>(appUid), dns)) {
        DNS_CONFIG_PRINT("GetResolverConfig hit netfirewall");
        servers.assign(dns.begin(), dns.end());
    }
#endif
    domains = it->second.GetDomains();
    baseTimeoutMsec = it->second.GetTimeoutMsec();
    retryCount = it->second.GetRetryCount();

    return 0;
}

int32_t DnsParamCache::GetResolverConfig(uint16_t netId, std::vector<std::string> &servers,
                                         std::vector<std::string> &domains, uint16_t &baseTimeoutMsec,
                                         uint8_t &retryCount)
{
    /* System-identity entry (dns proxy listen / IPC chain): no app
     * identity is available on these paths, so the substitution keys on
     * appUid = 0 — only wildcard (appUid=0, all-apps) RULE_DNS rules can
     * substitute, deterministically. */
    NETNATIVE_LOG_D("DnsParamCache::GetResolverConfig no uid");
    return GetResolverConfigForApp(netId, 0, servers, domains, baseTimeoutMsec, retryCount);
}

int32_t DnsParamCache::GetVpnResolverConfig(uint32_t uid, std::vector<std::string> &servers,
                                            std::vector<std::string> &domains, uint16_t &baseTimeoutMsec,
                                            uint8_t &retryCount)
{
    std::lock_guard<ffrt::mutex> uidLock(uidRangeMutex_);
    if (vpnNetId_.empty()) {
        return -1;
    }
    for (auto mem : vpnUidRanges_) {
        if (static_cast<int64_t>(uid) >= mem.begin_ && static_cast<int64_t>(uid) <= mem.end_) {
            std::lock_guard<ffrt::mutex> lock(cacheMutex_);
            auto it = serverConfigMap_.find(mem.netId_);
            if (it == serverConfigMap_.end()) {
                NETNATIVE_LOGE("vpn get Config failed: not have vpnnetid:%{public}d,", mem.netId_);
                continue;
            }
            servers = it->second.GetServers();
#ifdef FEATURE_NET_FIREWALL_ENABLE
            /* Same explicit-uid substitution contract as
             * GetResolverConfigForApp: keys on the request's uid, and an
             * empty rule server set leaves the base chain untouched. */
            std::vector<std::string> dns;
            if (GetDnsServersByAppUid(static_cast<int32_t>(uid), dns)) {
                DNS_CONFIG_PRINT("GetResolverConfig hit netfirewall");
                servers.assign(dns.begin(), dns.end());
            }
#endif
// LCOV_EXCL_START
            if (servers.empty()) {
                DNS_CONFIG_PRINT("GetVpnResolverConfig failed, servers is empty");
                return -1;
            }
// LCOV_EXCL_STOP
            domains = it->second.GetDomains();
            baseTimeoutMsec = it->second.GetTimeoutMsec();
            retryCount = it->second.GetRetryCount();
            return 0;
        }
    }
    return -1;
}

int32_t DnsParamCache::GetResolverConfig(uint16_t netId, uint32_t uid, std::vector<std::string> &servers,
                                         std::vector<std::string> &domains, uint16_t &baseTimeoutMsec,
                                         uint8_t &retryCount)
{
    /* App-facing entry, historical contract: VPN chain first for in-range
     * uids (the quality-diag default list must reflect what the uid
     * actually resolves through), then the base chain of the requested
     * netId as the VPN-miss fallback. BOTH the VPN chain and the RULE_DNS
     * substitution key on the EXPLICIT request uid — no cross-request
     * state. */
    NETNATIVE_LOG_D("DnsParamCache::GetResolverConfig has uid");
    if (GetVpnResolverConfig(uid, servers, domains, baseTimeoutMsec, retryCount) != 0) {
        return GetResolverConfigForApp(netId, uid, servers, domains, baseTimeoutMsec, retryCount);
    }
    return 0;
}

int32_t DnsParamCache::GetDefaultNetwork() const
{
    return defaultNetId_;
}

void DnsParamCache::SetDnsCacheCommon(uint16_t netId, uint32_t uid, const std::string &hostName,
                                      const AddrInfo &addrInfo, uint32_t ttl)
{
    if (netId == 0) {
        netId = defaultNetId_;
    }
    {
        std::lock_guard<ffrt::mutex> guard(cacheMutex_);
        auto it = serverConfigMap_.find(netId);
        if (it == serverConfigMap_.end()) {
            DNS_CONFIG_PRINT("SetDnsCache failed: netid is not have netid:%{public}d,", netId);
            return;
        }

        // LCOV_EXCL_START
        AddrInfoWithTtl addrInfoWithTtl;
        if (memcpy_s(&addrInfoWithTtl.addrInfo, sizeof(addrInfoWithTtl.addrInfo), &addrInfo,
                     sizeof(addrInfo)) != 0) {
            return;
        }
        // LCOV_EXCL_STOP
        addrInfoWithTtl.ttl = ttl;

        it->second.GetCache().Put(MakeCacheKey(uid, hostName), addrInfoWithTtl);
    }
    // Bpf sync is done outside cacheMutex_ to keep the hot critical section short
    auto ipAddresses = ExtractIpStrings(addrInfo);
    SyncDnsResultToBpfMap(uid, hostName, ipAddresses);
}

void DnsParamCache::SetDnsCache(uint16_t netId, uint32_t uid, const std::string &hostName, const AddrInfo &addrInfo)
{
    SetDnsCacheCommon(netId, uid, hostName, addrInfo, DEFAULT_DELAYED_COUNT);
}

void DnsParamCache::SetDnsCache(uint16_t netId, uint32_t uid, const std::string &hostName,
                                const AddrInfoWithTtl &addrInfo)
{
    uint32_t ttl = addrInfo.ttl;
    if (ttl == 0) {
        return;
    }
    SetDnsCacheCommon(netId, uid, hostName, addrInfo.addrInfo,
                      ttl > DEFAULT_DELAYED_COUNT ? ttl : DEFAULT_DELAYED_COUNT);
}

std::vector<AddrInfo> DnsParamCache::GetDnsCache(uint16_t netId, uint32_t uid, const std::string &hostName)
{
    if (netId == 0) {
        netId = defaultNetId_;
    }

    std::vector<AddrInfoWithTtl> infos;
    {
        std::lock_guard<ffrt::mutex> guard(cacheMutex_);
        auto it = serverConfigMap_.find(netId);
        if (it == serverConfigMap_.end()) {
            DNS_CONFIG_PRINT("GetDnsCache failed: netid is not have netid:%{public}d,", netId);
            return {};
        }
        infos = it->second.GetCache().Get(MakeCacheKey(uid, hostName));
    }

    std::vector<AddrInfo> addrInfo;
    std::vector<std::string> ipAddresses;
    for (const auto &info : infos) {
        addrInfo.push_back(info.addrInfo);
        auto ips = ExtractIpStrings(info.addrInfo);
        ipAddresses.insert(ipAddresses.end(), ips.begin(), ips.end());
    }
    // Cache hit does not trigger a real dns query, so re-sync the preset domain ips into the bpf map
    // here to keep the bpf map consistent with the still valid dns cache. The same single-lock entry
    // also re-runs the shared-IP eviction so a non-preset host hitting its cached shared-CDN answer
    // still evicts it, otherwise the eviction only works once per ttl
    SyncDnsResultToBpfMap(uid, hostName, ipAddresses);
    return addrInfo;
}

void DnsParamCache::SetCacheDelayed(uint16_t netId, uint32_t uid, const std::string &hostName)
{
    if (netId == 0) {
        netId = defaultNetId_;
    }

    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("SetCacheDelayed failed: netid is not have netid:%{public}d,", netId);
        return;
    }

    it->second.SetCacheDelayed(MakeCacheKey(uid, hostName));
}

int32_t DnsParamCache::AddUidRange(uint32_t netId, const std::vector<NetManagerStandard::UidRange> &uidRanges)
{
    std::lock_guard<ffrt::mutex> guard(uidRangeMutex_);
    NETNATIVE_LOG_D("DnsParamCache::AddUidRange size = [%{public}zu]", uidRanges.size());
    if (std::find(vpnNetId_.begin(), vpnNetId_.end(), netId) == vpnNetId_.end()) {
        vpnNetId_.push_back(netId);
    }
    for (auto mem : uidRanges) {
        NETNATIVE_LOG_D(
            "GetResolverConfig AddUidRange begin %{public}d end %{public}d netId %{public}d priority %{public}d",
            mem.begin_, mem.end_, mem.netId_, mem.priorityId_);
    }
    for (const auto &range : uidRanges) {
        if (std::find(vpnUidRanges_.begin(), vpnUidRanges_.end(), range) == vpnUidRanges_.end()) {
            vpnUidRanges_.push_back(range);
        }
    }
    std::sort(vpnUidRanges_.begin(), vpnUidRanges_.end());
    return 0;
}

int32_t DnsParamCache::DelUidRange(uint32_t netId, const std::vector<NetManagerStandard::UidRange> &uidRanges)
{
    std::lock_guard<ffrt::mutex> guard(uidRangeMutex_);
    NETNATIVE_LOG_D("DnsParamCache::DelUidRange size = [%{public}zu]", uidRanges.size());
    vpnUidRanges_.erase(std::remove_if(vpnUidRanges_.begin(), vpnUidRanges_.end(),
        [&uidRanges, netId](const NetManagerStandard::UidRange &range) {
            return range.netId_ == netId && std::find(uidRanges.begin(), uidRanges.end(), range) != uidRanges.end();
        }), vpnUidRanges_.end());
    bool hasUidRange = std::any_of(vpnUidRanges_.begin(), vpnUidRanges_.end(),
        [netId](const NetManagerStandard::UidRange &range) {
            return range.netId_ == netId;
        });
    if (!hasUidRange) {
        vpnNetId_.remove(netId);
    }
    return 0;
}

bool DnsParamCache::IsVpnOpen()
{
    std::lock_guard<ffrt::mutex> guard(uidRangeMutex_);
    return vpnUidRanges_.size();
}

bool DnsParamCache::IsVpnUid(uint32_t uid)
{
    std::lock_guard<ffrt::mutex> guard(uidRangeMutex_);
    if (vpnNetId_.empty()) {
        return false;
    }
    for (const auto &mem : vpnUidRanges_) {
        if (static_cast<int64_t>(uid) >= mem.begin_ && static_cast<int64_t>(uid) <= mem.end_) {
            return true;
        }
    }
    return false;
}

#ifdef FEATURE_NET_FIREWALL_ENABLE
int32_t DnsParamCache::GetUserId(int32_t appUid)
{
    int32_t userId = appUid / USER_ID_DIVIDOR;
    return userId > 0 ? userId : currentUserId_.load();
}

bool DnsParamCache::CollectDnsServersForKeyLocked(int32_t key, int32_t userId, std::vector<std::string> &servers)
{
    auto it = netFirewallDnsRuleMap_.find(key);
    if (it == netFirewallDnsRuleMap_.end()) {
        return false;
    }
    size_t before = servers.size();
    for (const auto &rule : it->second) {
        if (rule == nullptr || rule->userId != userId) {
            continue;
        }
        if (!rule->primaryDns.empty()) {
            servers.push_back(rule->primaryDns);
        }
        if (!rule->standbyDns.empty()) {
            servers.push_back(rule->standbyDns);
        }
    }
    return servers.size() > before;
}

bool DnsParamCache::GetDnsServersByAppUid(int32_t appUid, std::vector<std::string> &servers)
{
    if (netFirewallDnsRuleMap_.empty()) {
        return false;
    }
    DNS_CONFIG_PRINT("GetDnsServersByAppUid: appUid=%{public}d", appUid);
    int32_t userId = GetUserId(appUid);
    /* Exact appUid key WINS even when it carries no usable server for
     * this user — an app-specific rule blocks wildcard inheritance
     * (pre-existing substitution semantics, preserved verbatim). Both
     * probes go through the shared collector so the app face and the
     * authorization face can never disagree on what a rule yields. */
    if (netFirewallDnsRuleMap_.find(appUid) != netFirewallDnsRuleMap_.end()) {
        return CollectDnsServersForKeyLocked(appUid, userId, servers);
    }
    return CollectDnsServersForKeyLocked(0, userId, servers);
}

int32_t DnsParamCache::GetAuthorizedDnsServers(int32_t userId, std::vector<std::string> &servers)
{
    if (userId < 0) {
        NETNATIVE_LOGE("GetAuthorizedDnsServers: invalid userId %{public}d", userId);
        return -1;
    }
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    /* Rule segment first — collecting it also decides whether the base
     * chain still belongs in the face (fullySubstituted: a usable
     * wildcard rule substitutes EVERY app of this user via the same
     * shared collector the app face's wildcard fallback uses, so no app
     * queries a system resolver anymore and the base segment is
     * excluded entirely; per-app-only rules leave unmatched apps on the
     * base chain, and an all-empty wildcard falls through the same way —
     * the base chain must stay authorized for those apps or their DNS is
     * destroyed wholesale). The DNS_SERVER map is userId-granular, so
     * per-app equality is impossible; this union is the exact tightest
     * match. */
    std::vector<std::string> ruleSegment;
    bool fullySubstituted = false;
    AppendUserRuleDnsServersLocked(userId, ruleSegment, fullySubstituted);
    /* Base chain LEADS whenever it stays in the face, and the rule
     * segment dedups AGAINST the base — a rule server duplicating a base
     * server collapses into the base's leading slot, never the reverse:
     * the DNS_SERVER_MAX_PER_USER truncation in BuildDnsServerKeys drops
     * rule servers first, never a system resolver. */
    std::vector<std::string> ordered;
    std::set<std::string> seen;
    if (!fullySubstituted) {
        AppendBaseDnsServersLocked(ordered, seen);
    }
    for (const auto &s : ruleSegment) {
        if (seen.insert(s).second) {
            ordered.push_back(s);
        }
    }
    /* Public-DNS segment: AddPublicDnsServers (dns_resolv_listen) appends
     * the backup server to the resolver config on BOTH branches (base
     * chain and RULE_DNS substitution), so the authorization face must
     * recognize it too or the gate destroys every fallback query to it.
     * Flag-gated symmetrically with the app face: when
     * ENABLE_PUBLIC_DNS_SERVER is compiled out the resolver config never
     * carries the public server, so authorizing it here would be an
     * over-grant. Appended LAST — the truncation drops it before any
     * system/rule server. */
#ifdef ENABLE_PUBLIC_DNS_SERVER
    std::string publicDnsServer = GetPublicDnsBackupServer();
    if (!publicDnsServer.empty() && seen.insert(publicDnsServer).second) {
        ordered.push_back(publicDnsServer);
    }
#endif
    servers = std::move(ordered);
    return 0;
}

void DnsParamCache::AppendUserRuleDnsServersLocked(int32_t userId, std::vector<std::string> &ruleServers,
                                                   bool &fullySubstituted)
{
    fullySubstituted = false;
    /* Every rule of THIS user, across all appUid keys (per-app and
     * wildcard alike — the DNS_SERVER map key is userId-level, so an
     * app-specific rule's server authorizes the whole user). Other
     * users' rule servers stay out — no cross-user authorization drift.
     * Every key, including the wildcard decision, goes through the
     * shared CollectDnsServersForKeyLocked the app face also uses — the
     * two faces cannot disagree on what a rule yields. */
    std::vector<std::string> raw;
    for (const auto &entry : netFirewallDnsRuleMap_) {
        bool usable = CollectDnsServersForKeyLocked(entry.first, userId, raw);
        if (entry.first == 0 && usable) {
            fullySubstituted = true;
        }
    }
    std::set<std::string> seen;
    for (const auto &s : raw) {
        if (seen.insert(s).second) {
            ruleServers.push_back(s);
        }
    }
}

int32_t DnsParamCache::SetFirewallRules(NetFirewallRuleType type,
                                        const std::vector<sptr<NetFirewallBaseRule>> &ruleList, bool isFinish)
{
    /* RULE_DNS affects the authorization union (GetAuthorizedDnsServers):
     * collect the touched userIds under the lock and re-sync their
     * DNS_SERVER maps AFTER releasing it — the sync task does map I/O
     * (GetAllKeys + per-key write/delete) and must never stretch the DNS
     * hot-path critical section (51129900 failure family; same pattern as
     * ClearFirewallRules below). */
    std::set<int32_t> dnsSyncUsers;
    int32_t ret = 0;
    {
        std::lock_guard<ffrt::mutex> guard(cacheMutex_);
        NETNATIVE_LOGI("SetFirewallRules: size=%{public}zu isFinish=%{public}" PRId32, ruleList.size(), isFinish);
        if (ruleList.empty()) {
            NETNATIVE_LOGE("SetFirewallRules: rules is empty");
            return -1;
        }
        switch (type) {
            case NetFirewallRuleType::RULE_DNS: {
                for (const auto &rule : ruleList) {
                    firewallDnsRules_.emplace_back(firewall_rule_cast<NetFirewallDnsRule>(rule));
                }
                if (isFinish) {
                    for (const auto &rule : firewallDnsRules_) {
                        if (rule != nullptr) {
                            dnsSyncUsers.insert(rule->userId);
                        }
                    }
                    ret = SetFirewallDnsRules(firewallDnsRules_);
                    firewallDnsRules_.clear();
                }
                break;
            }
            case NetFirewallRuleType::RULE_DOMAIN: {
                ClearAllDnsCache();
                break;
            }
            default:
                break;
        }
    }
    for (int32_t userId : dnsSyncUsers) {
        NetsysBpfNetFirewall::GetInstance()->NotifyDnsRuleDnsChanged(userId);
    }
    return ret;
}

int32_t DnsParamCache::SetFirewallDnsRules(const std::vector<sptr<NetFirewallDnsRule>> &ruleList)
{
    for (const auto &rule : ruleList) {
        if (rule == nullptr) {
            continue;
        }
        std::vector<sptr<NetFirewallDnsRule>> rules;
        auto it = netFirewallDnsRuleMap_.find(rule->appUid);
        if (it != netFirewallDnsRuleMap_.end()) {
            rules = it->second;
        }
        rules.emplace_back(rule);
        netFirewallDnsRuleMap_[rule->appUid] = std::move(rules);
    }
    return 0;
}

FirewallRuleAction DnsParamCache::GetFirewallRuleAction(int32_t appUid,
                                                        const std::vector<sptr<NetFirewallDomainRule>> &rules)
{
    int32_t userId = GetUserId(appUid);
    for (const auto &rule : rules) {
        if (rule->userId != userId) {
            continue;
        }
        if ((rule->appUid && appUid == rule->appUid) || !rule->appUid) {
            return rule->ruleAction;
        }
    }

    return FirewallRuleAction::RULE_INVALID;
}

int32_t DnsParamCache::ClearFirewallRules(NetFirewallRuleType type)
{
    /* The bpf map clears are syscall strings (GetAllKeys +
     * per-key delete) — running them under cacheMutex_ stretched the DNS
     * hot-path critical section (51129900 failure family). Mirror the
     * SetDnsCacheCommon pattern: mutate in-memory state under the lock,
     * run the map I/O after releasing it. */
    bool clearDomainCache = false;
    bool clearConntrackMap = false;
    std::set<int32_t> dnsSyncUsers;
    {
        std::lock_guard<ffrt::mutex> guard(cacheMutex_);
        switch (type) {
            case NetFirewallRuleType::RULE_DNS:
                firewallDnsRules_.clear();
                /* Collect the affected users BEFORE the drop: the
                 * authorization union loses their RULE_DNS servers, so
                 * their DNS_SERVER maps need a re-sync (notified after the
                 * lock, together with the map I/O below). */
                for (const auto &entry : netFirewallDnsRuleMap_) {
                    for (const auto &rule : entry.second) {
                        if (rule != nullptr) {
                            dnsSyncUsers.insert(rule->userId);
                        }
                    }
                }
                netFirewallDnsRuleMap_.clear();
                /* DNS rules only feed the user-space resolver
                 * param table, so this ct clear is conservative redundancy (harmless:
                 * connections re-evaluate once per direction). Failure is log-only,
                 * consistent with the bpf-side ClearFirewallRules path. */
                clearConntrackMap = true;
                break;
            case NetFirewallRuleType::RULE_DOMAIN: {
                clearDomainCache = true;
                break;
            }
            case NetFirewallRuleType::RULE_ALL: {
                firewallDnsRules_.clear();
                for (const auto &entry : netFirewallDnsRuleMap_) {
                    for (const auto &rule : entry.second) {
                        if (rule != nullptr) {
                            dnsSyncUsers.insert(rule->userId);
                        }
                    }
                }
                netFirewallDnsRuleMap_.clear();
                clearDomainCache = true;
                /* Full rule reset also invalidates conntrack
                 * verdicts; failure is log-only (clear direction = more strict
                 * residual verdicts that self-heal with ct timeout). */
                clearConntrackMap = true;
                break;
            }
            default:
                break;
        }
    }
    if (clearDomainCache) {
        OHOS::NetManagerStandard::NetsysBpfNetFirewall::GetInstance()->ClearDomainCache();
    }
    if (clearConntrackMap) {
        if (OHOS::NetManagerStandard::NetsysBpfNetFirewall::GetInstance()->ClearConntrackMap() !=
            NETFIREWALL_SUCCESS) {
            NETNATIVE_LOGE("DnsParamCache::ClearFirewallRules: clear ct map failed");
        }
    }
    for (int32_t userId : dnsSyncUsers) {
        OHOS::NetManagerStandard::NetsysBpfNetFirewall::GetInstance()->NotifyDnsRuleDnsChanged(userId);
    }
    return 0;
}

int32_t DnsParamCache::SetFirewallCurrentUserId(int32_t userId)
{
    currentUserId_ = userId;
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    ClearAllDnsCache();
    return 0;
}

void DnsParamCache::ClearAllDnsCache()
{
    NETNATIVE_LOGI("ClearAllDnsCache");
    for (auto it = serverConfigMap_.begin(); it != serverConfigMap_.end(); it++) {
        it->second.GetCache().Clear();
        it->second.ClearNodataCache();
        it->second.ClearIpv6UidBlackList();
    }
}
#endif

void DnsParamCache::GetDumpInfo(std::string &info)
{
    std::string dnsData;
    static const std::string TAB = "  ";
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    std::for_each(serverConfigMap_.begin(), serverConfigMap_.end(), [&dnsData](const auto &serverConfig) {
        dnsData.append(TAB + "NetId: " + std::to_string(serverConfig.second.GetNetId()) + "\n");
        dnsData.append(TAB + "TimeoutMsec: " + std::to_string(serverConfig.second.GetTimeoutMsec()) + "\n");
        dnsData.append(TAB + "RetryCount: " + std::to_string(serverConfig.second.GetRetryCount()) + "\n");
        dnsData.append(TAB + "Servers:");
        GetVectorData(serverConfig.second.GetServers(), dnsData);
        dnsData.append(TAB + "Domains:");
        GetVectorData(serverConfig.second.GetDomains(), dnsData);
    });
    info.append(dnsData);
}

int32_t DnsParamCache::SetUserDefinedServerFlag(uint16_t netId, bool flag)
{
    NETNATIVE_LOGI("DnsParamCache::SetUserDefinedServerFlag, netid:%{public}d, flag:%{public}d,", netId, flag);

    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    // select_domains
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        NETNATIVE_LOGE("DnsParamCache::SetUserDefinedServerFlag failed, netid is non-existent");
        return -ENOENT;
    }
    it->second.SetUserDefinedServerFlag(flag);
    return 0;
}

int32_t DnsParamCache::GetUserDefinedServerFlag(uint16_t netId, bool &flag)
{
    if (netId == 0) {
        netId = defaultNetId_;
        NETNATIVE_LOG_D("defaultNetId_ = [%{public}u]", netId);
    }
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("GetUserDefinedServerFlag failed: netid is not have netid:%{public}d,", netId);
        return -ENOENT;
    }
    flag = it->second.IsUserDefinedServer();
    return 0;
}

int32_t DnsParamCache::GetUserDefinedVpnServerFlag(uint32_t uid, bool &flag)
{
    std::lock_guard<ffrt::mutex> uidLock(uidRangeMutex_);
    if (vpnNetId_.empty()) {
        return -1;
    }

    for (auto mem : vpnUidRanges_) {
        if (static_cast<int64_t>(uid) >= mem.begin_ && static_cast<int64_t>(uid) <= mem.end_) {
            NETNATIVE_LOG_D("is vpn hap");
            std::lock_guard<ffrt::mutex> lock(cacheMutex_);
            auto it = serverConfigMap_.find(mem.netId_);
            if (it == serverConfigMap_.end()) {
                NETNATIVE_LOG_D("vpn get Config failed: not have vpnnetid:%{public}d,", mem.netId_);
                continue;
            }
            flag = it->second.IsUserDefinedServer();
            return 0;
        }
    }
    return -1;
}

int32_t DnsParamCache::GetUserDefinedServerFlag(uint16_t netId, bool &flag, uint32_t uid)
{
    if (netId == 0) {
        netId = defaultNetId_;
        NETNATIVE_LOG_D("defaultNetId_ = [%{public}u]", netId);
    }

    if (GetUserDefinedVpnServerFlag(uid, flag) != 0) {
        return GetUserDefinedServerFlag(netId, flag);
    }

    return 0;
}

bool DnsParamCache::IsUseVpnDns(uint32_t uid)
{
    std::lock_guard<ffrt::mutex> uidLock(uidRangeMutex_);
    for (auto mem : vpnUidRanges_) {
        if (static_cast<int64_t>(uid) >= mem.begin_ && static_cast<int64_t>(uid) <= mem.end_) {
            std::lock_guard<ffrt::mutex> lock(cacheMutex_);
            auto it = serverConfigMap_.find(mem.netId_);
            if (it == serverConfigMap_.end()) {
                continue;
            }
            return true;
        }
    }
    return false;
}

int32_t DnsParamCache::FlushDnsCache(uint16_t netId)
{
    if (netId == 0) {
        netId = defaultNetId_;
        NETNATIVE_LOG_D("defaultNetId_ = [%{public}u]", netId);
    }
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("FlushDnsCache failed: netid is non-existent netid:%{public}d,", netId);
        return -ENOENT;
    }
    it->second.GetCache().Clear();
    it->second.ClearNodataCache();
    it->second.ClearIpv6UidBlackList();
    return 0;
}

int32_t DnsParamCache::FlushAllDnsCache()
{
    /* Firewall rule/default changes must not be bypassed by allow-era cached
     * answers (the cache2 query path serves hits without egress
     * re-adjudication). Reset the same per-netId state as FlushDnsCache,
     * for every configured netId at once. */
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    int32_t flushed = 0;
    for (auto &entry : serverConfigMap_) {
        entry.second.GetCache().Clear();
        entry.second.ClearNodataCache();
        entry.second.ClearIpv6UidBlackList();
        ++flushed;
    }
    return flushed;
}

void DnsParamCache::SetNodataCache(uint16_t netId, uint32_t uid, const std::string &hostName)
{
    if (netId == 0) {
        netId = defaultNetId_;
    }
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("SetNodataCache failed: netid is not have netid:%{public}d,", netId);
        return;
    }
    NETNATIVE_LOGI("SetNodataCache netid:%{public}d", netId);
    it->second.SetNodataCache(MakeCacheKey(uid, hostName));
}

bool DnsParamCache::IsInNodataCache(uint16_t netId, uint32_t uid, const std::string &hostName)
{
    if (netId == 0) {
        netId = defaultNetId_;
    }
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("IsInNodataCache failed: netid is not have netid:%{public}d,", netId);
        return false;
    }
    bool enable = it->second.IsInNodataCache(MakeCacheKey(uid, hostName));
    if (enable) {
        NETNATIVE_LOGI("IsInNodataCache netid:%{public}d", netId);
    }
    return enable;
}

void DnsParamCache::SetIpv6UidBlackList(std::vector<int32_t> &netIds, uint32_t uid)
{
    if (netIds.empty()) {
        return;
    }
 
    std::lock_guard<ffrt::mutex> cacheLock(cacheMutex_);
    for (auto& netId : netIds) {
        if (netId == 0) {
            netId = static_cast<int32_t>(defaultNetId_);
        }
 
        auto it = serverConfigMap_.find(netId);
        if (it == serverConfigMap_.end()) {
            DNS_CONFIG_PRINT("SetIpv6UidBlackList failed: is not have netid:%{public}d,", netId);
            continue;
        }
        NETNATIVE_LOGI("SetIpv6UidBlackList netid:%{public}d, uid:%{public}d", netId, uid);
        it->second.SetIpv6UidBlackList(uid);
    }
}
 
bool DnsParamCache::IsInIpv6UidBlackList(uint16_t netId, uint32_t uid)
{
    if (netId == 0) {
        netId = defaultNetId_;
    }
 
    std::lock_guard<ffrt::mutex> cacheLock(cacheMutex_);
    auto it = serverConfigMap_.find(netId);
    if (it == serverConfigMap_.end()) {
        DNS_CONFIG_PRINT("IsInIpv6UidBlackList failed: is not have netid:%{public}d,", netId);
        return false;
    }
    bool enable = it->second.IsInIpv6UidBlackList(uid);
    if (enable) {
        NETNATIVE_LOGI("IsInIpv6UidBlackList netid:%{public}d, uid:%{public}d", netId, uid);
    }
    return enable;
}

bool DnsParamCache::IsInSkipIpv6UidPerHost(uint16_t netId, uint32_t uid, const std::string &hostName)
{
    if (netId == 0) {
        netId = defaultNetId_;
    }
    // Shortcut on the hot DNS query path: if no preset domain is configured there is no need to
    // open the BPF map at all
    {
        std::lock_guard<ffrt::mutex> lock(presetDomainsMutex_);
        if (presetDomains_.empty()) {
            return false;
        }
        if (!IsPresetDomainLocked(uid, hostName)) {
            return false;
        }
    }
    // 仅适用于 wifi 和蜂窝网络
    OHOS::NetManagerStandard::BpfMapper<net_index, net_interface_name_id> netIdAndIfaceMap(
        OHOS::NetManagerStandard::NET_INDEX_AND_IFACE_MAP_PATH, BPF_ANY);
    if (netIdAndIfaceMap.IsValid()) {
        net_interface_name_id bearType = NETWORK_BEARER_TYPE_INITIAL;
        net_index key = static_cast<net_index>(netId);
        if (netIdAndIfaceMap.Read(key, bearType) == 0 &&
            bearType != NETWORK_BEARER_TYPE_WIFI && bearType != NETWORK_BEARER_TYPE_CELLULAR) {
            NETNATIVE_LOGI("IsInSkipIpv6UidPerHost not wifi or cellular, netId:%{public}d, bearType:%{public}u",
                netId, bearType);
            return false;
        }
    }
    NETNATIVE_LOGI("IsInSkipIpv6UidPerHost hit, netId:%{public}d, uid:%{public}u", netId, uid);
    return true;
}

void DnsParamCache::SyncDnsResultToBpfMap(uint32_t uid, const std::string &hostName,
                                          const std::vector<std::string> &ipAddresses)
{
    if (ipAddresses.empty()) {
        return;
    }
    std::string host = GetBareHostName(hostName);
    // The preset write and the shared-IP eviction are two sides of the same DNS result, so they
    // are decided under a single presetDomainsMutex_ acquisition in a fixed order:
    // 1) preset for this uid   -> write its IPs (never treated as a shared collision);
    // 2) preset for another uid -> nothing (the map is global, so neither this uid's write nor a collision);
    // 3) not preset for any uid -> evict IPs shared with non-preset hostnames.
    std::lock_guard<ffrt::mutex> guard(presetDomainsMutex_);
    if (IsPresetDomainLocked(uid, host)) {
        NETNATIVE_LOG_D("SyncDnsResultToBpfMap preset domain hit, uid:%{public}u", uid);
        WritePresetDomainIps(ipAddresses);
        return;
    }
    if (presetDomains_.empty() || IsPresetDomainForAnyUidLocked(host)) {
        return;
    }
    RemoveSharedPresetDomainIpsLocked(ipAddresses);
}

int32_t DnsParamCache::WritePresetDomainIps(const std::vector<std::string> &ipAddresses)
{
    // Convert and deduplicate first: non-IPv4 (e.g. IPv6) is not supported by the map, if nothing
    // is convertible there is no need to open the map at all
    std::set<uint32_t> ipKeys;
    for (const auto &ip : ipAddresses) {
        struct in_addr addr;
        if (inet_pton(AF_INET, ip.c_str(), &addr) != 1) {
            continue;
        }
        // Locking contract: the caller holds presetDomainsMutex_, so the conflict set read
        // here cannot race with SyncDnsResultToBpfMap or SetPresetDomains. IPs already
        // evicted as shared (a non-preset hostname resolved to the same address, e.g. a common
        // CDN node) must not re-enter the map, otherwise a non-preset mini-game's sockets would
        // match again on the next cache-hit re-sync
        if (sharedPresetConflictIps_.count(addr.s_addr) != 0) {
            continue;
        }
        ipKeys.emplace(addr.s_addr);
    }
    if (ipKeys.empty()) {
        return 0;
    }

    // Create IP exists mapper
    OHOS::NetManagerStandard::BpfMapper<dns_ip_to_domain_key, dns_ip_exists_value> ipExistsMap(
        OHOS::NetManagerStandard::DNS_IP_TO_DOMAIN_MAP_PATH, BPF_ANY);
    if (!ipExistsMap.IsValid()) {
        NETNATIVE_LOGE("WritePresetDomainIps: ipExistsMap is not valid");
        return -1;
    }

    // Write IP to map, key is in network byte order
    for (const auto &ipKey : ipKeys) {
        dns_ip_to_domain_key key = {};
        key.ipAddr = ipKey;

        // Simple value: just a flag to prove the key exists
        dns_ip_exists_value value = {};
        value.flag = 1;

        ipExistsMap.Write(key, value, BPF_ANY);
    }
    return 0;
}

void DnsParamCache::ClearPresetDomainIps()
{
    // Create IP exists mapper
    OHOS::NetManagerStandard::BpfMapper<dns_ip_to_domain_key, dns_ip_exists_value> ipExistsMap(
        OHOS::NetManagerStandard::DNS_IP_TO_DOMAIN_MAP_PATH, BPF_ANY);
    if (!ipExistsMap.IsValid()) {
        NETNATIVE_LOGE("ClearPresetDomainIps: ipExistsMap is not valid");
        return;
    }

    auto keys = ipExistsMap.GetAllKeys();
    int32_t clearNum = 0;
    for (const auto &key : keys) {
        if (ipExistsMap.Delete(key) == 0) {
            clearNum++;
        } else {
            NETNATIVE_LOGE("ClearPresetDomainIps: failed to delete IP mapping, errno:%{public}d", errno);
        }
    }
    NETNATIVE_LOGI("ClearPresetDomainIps total:%{public}zu cleared:%{public}d", keys.size(), clearNum);
}

bool DnsParamCache::IsPresetDomainForAnyUidLocked(const std::string &hostName) const
{
    // dns_ip_to_domain_map is global (not per uid), so preset eligibility must not be judged by
    // the querying uid alone: a host preset for another uid keeps its write path in
    // SyncDnsResultToBpfMap and must never be treated as collision evidence. Trim the host once
    // instead of copying it on every uid lookup.
    std::string host = TrimHostName(hostName);
    for (const auto &entry : presetDomains_) {
        if (MatchPresetDomainLocked(entry.second, host)) {
            return true;
        }
    }
    return false;
}

int32_t DnsParamCache::RemoveSharedPresetDomainIpsLocked(const std::vector<std::string> &ipAddresses)
{
    // Convert first, mirroring WritePresetDomainIps: non-IPv4 is never in the map
    std::set<uint32_t> ipKeys;
    for (const auto &ip : ipAddresses) {
        struct in_addr addr;
        if (inet_pton(AF_INET, ip.c_str(), &addr) != 1) {
            continue;
        }
        ipKeys.emplace(addr.s_addr);
    }
    if (ipKeys.empty()) {
        return 0;
    }

    OHOS::NetManagerStandard::BpfMapper<dns_ip_to_domain_key, dns_ip_exists_value> ipExistsMap(
        OHOS::NetManagerStandard::DNS_IP_TO_DOMAIN_MAP_PATH, BPF_ANY);
    if (!ipExistsMap.IsValid()) {
        NETNATIVE_LOGE("RemoveSharedPresetDomainIpsLocked: ipExistsMap is not valid");
        return -1;
    }

    // A non-preset hostname resolving to an IP that is currently in dns_ip_to_domain_map proves
    // the IP sits on a shared node (common CDN). The BPF side matches by IP only, so such an IP
    // cannot distinguish which mini-game a socket belongs to and would let non-whitelisted
    // mini-games trigger cloud acceleration: evict it and remember the conflict so later preset
    // writes (including cache-hit re-syncs) refuse it
    int32_t evictedNum = 0;
    for (const auto &ipKey : ipKeys) {
        dns_ip_to_domain_key key = {};
        key.ipAddr = ipKey;
        dns_ip_exists_value value = {};
        if (ipExistsMap.Read(key, value) != 0) {
            continue;
        }
        if (ipExistsMap.Delete(key) == 0) {
            sharedPresetConflictIps_.insert(ipKey);
            evictedNum++;
        } else {
            NETNATIVE_LOGE("RemoveSharedPresetDomainIpsLocked: failed to delete IP mapping, errno:%{public}d", errno);
        }
    }
    if (evictedNum > 0) {
        NETNATIVE_LOGI("RemoveSharedPresetDomainIpsLocked evicted shared CDN ip, num:%{public}d", evictedNum);
    }
    return evictedNum;
}

bool DnsParamCache::IsPresetCacheKey(const std::string &cacheKey) const
{
    // Cache key format is MakeCacheKey(uid, hostName) = "<uid>|<hostName>", where hostName is the
    // decorated resolv cache key "host serv ai_family ai_flags ai_protocol ai_socktype" (MakeKey in
    // netsys_client.c), so the decoration must be stripped before preset domain matching, otherwise
    // the purge never matches any real entry
    size_t delim = cacheKey.find('|');
    if (delim == std::string::npos || delim == 0) {
        return false;
    }
    uint32_t uid = 0;
    for (size_t i = 0; i < delim; ++i) {
        if (cacheKey[i] < '0' || cacheKey[i] > '9') {
            return false;
        }
        uid = uid * DECIMAL_BASE + static_cast<uint32_t>(cacheKey[i] - '0');
    }
    std::string hostName = GetBareHostName(cacheKey.substr(delim + 1));
    return IsPresetDomainLocked(uid, hostName);
}

void DnsParamCache::ClearPresetDomainDnsCache()
{
    // Caller holds presetDomainsMutex_, lock order is presetDomainsMutex_ -> cacheMutex_ (no
    // reverse nesting exists anywhere else)
    std::lock_guard<ffrt::mutex> guard(cacheMutex_);
    int32_t clearNum = 0;
    for (auto &netIter : serverConfigMap_) {
        clearNum += static_cast<int32_t>(netIter.second.GetCache().RemoveIf(
            [this](const std::string &cacheKey) { return IsPresetCacheKey(cacheKey); }));
    }
    NETNATIVE_LOGI("ClearPresetDomainDnsCache cleared:%{public}d", clearNum);
}
} // namespace OHOS::nmd
