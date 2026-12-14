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

#ifndef NETSYS_DNS_PARAM_CACHE_H
#define NETSYS_DNS_PARAM_CACHE_H

#include <atomic>
#include <iostream>
#include <list>
#include <map>
#include <set>
#include <vector>
#include <mutex>
#include <string>
#include <arpa/inet.h>

#include "net_manager_constants.h"

#include "ffrt.h"
#include "rwlock.h"
#include "dns_resolv_config.h"
#include "netnative_log_wrapper.h"
#include "uid_range.h"
#include "bpf_path.h"
#include "bpf_def.h"
#include "bpf_mapper.h"
#ifdef FEATURE_NET_FIREWALL_ENABLE
#include "netfirewall_parcel.h"
#include "i_netfirewall_callback.h"
#include "suffix_match_trie.h"
#include <unordered_map>
#endif

namespace OHOS::nmd {
#ifdef FEATURE_NET_FIREWALL_ENABLE
using namespace OHOS::NetManagerStandard;
#endif

/* System parameter carrying the backup/public DNS server appended to the
 * resolver config by DnsResolvListenInternal::AddPublicDnsServers on BOTH
 * branches (base chain and RULE_DNS substitution). Single shared
 * definition on purpose: the app-facing config builder and the firewall
 * authorization face (DnsParamCache::GetAuthorizedDnsServers) must read
 * the SAME parameter — the resolver can hand musl the public server on
 * either branch, so if the authorization face did not recognize it too,
 * the DNS gate would destroy every fallback query to it (default-deny +
 * domain allow resolves fail for fresh names). */
static constexpr char PUBLIC_DNS_SERVER[] = "persist.sys.netsysnative_dns_servers_backup";

class DnsParamCache {
public:
    ~DnsParamCache() = default;

    static DnsParamCache &GetInstance();

    // for net_conn_service
    int32_t SetResolverConfig(uint16_t netId, uint16_t baseTimeoutMsec, uint8_t retryCount,
                              const std::vector<std::string> &servers, const std::vector<std::string> &domains);

    int32_t SetPrivateDnsConfig(int32_t mode, const std::string &hostName);

    int32_t GetPrivateDnsConfig(int32_t &mode, std::string &hostName) const;

    int32_t CreateCacheForNet(uint16_t netId, bool isVpnNet = false);

    void SetDefaultNetwork(int32_t netId);

    // for client
    void SetDnsCache(uint16_t netId, uint32_t uid, const std::string &hostName, const AddrInfo &addrInfo);

    void SetDnsCache(uint16_t netId, uint32_t uid, const std::string &hostName, const AddrInfoWithTtl &addrInfo);

    void SetCacheDelayed(uint16_t netId, uint32_t uid, const std::string &hostName);

    std::vector<AddrInfo> GetDnsCache(uint16_t netId, uint32_t uid, const std::string &hostName);

    int32_t GetResolverConfig(uint16_t netId, std::vector<std::string> &servers, std::vector<std::string> &domains,
                              uint16_t &baseTimeoutMsec, uint8_t &retryCount);

    int32_t GetResolverConfig(uint16_t netId, uint32_t uid, std::vector<std::string> &servers,
                              std::vector<std::string> &domains, uint16_t &baseTimeoutMsec, uint8_t &retryCount);

    /* Base resolver config for one netId — NO VPN chain — with the
     * RULE_DNS substitution keyed on the EXPLICIT appUid (no cross-request
     * state: the former singleton callingUid_ raced concurrent resolver
     * requests and leaked one request's uid into the next). appUid = 0
     * means system identity: only wildcard (appUid=0) rules can
     * substitute. The resolver listen path uses this for explicit-netId
     * queries; the has-uid GetResolverConfig above uses it as the
     * VPN-miss fallback. */
    int32_t GetResolverConfigForApp(uint16_t netId, uint32_t appUid, std::vector<std::string> &servers,
                                    std::vector<std::string> &domains, uint16_t &baseTimeoutMsec,
                                    uint8_t &retryCount);

    /* The BASE resolver chain only — the union of every
     * configured network's server set (default network first), WITHOUT the
     * RULE_DNS per-app substitution. Unit-test surface for the base part of
     * the authorization set; the authorization face consumes the union in
     * GetAuthorizedDnsServers (firewall section below). */
    int32_t GetBaseDnsServers(std::vector<std::string> &servers);

    /* Public backup DNS server (system parameter PUBLIC_DNS_SERVER) — the
     * tail entry AddPublicDnsServers appends to the resolver config on
     * BOTH branches (base chain and RULE_DNS substitution). Single read
     * point shared by the app face (dns_resolv_listen shaping) and the
     * authorization face (GetAuthorizedDnsServers): the two must read the
     * SAME parameter or the DNS gate destroys fallback queries to the
     * public server. Returns "" when unconfigured. Deliberately NOT
     * firewall-gated: the resolver-config tail entry exists with or
     * without the firewall feature. */
    static std::string GetPublicDnsBackupServer();

    int32_t GetDefaultNetwork() const;

    void GetDumpInfo(std::string &info);

    int32_t DestroyNetworkCache(uint16_t netId, bool isVpnNet = false);

    bool IsIpv6Enable(uint16_t netId);

    bool IsIpv6Enable(uint16_t netId, uint32_t uid);

    void EnableIpv6(uint16_t netId, bool enable = true);

    bool IsIpv4Enable(uint16_t netId);

    bool IsIpv4Enable(uint16_t netId, uint32_t uid);

    void EnableIpv4(uint16_t netId);
    int32_t SetNetworkDnsFamilyCapability(uint16_t netId, bool ipv4Enable, bool ipv6Enable);
    void SetClatDnsEnableIpv4(int32_t netId, bool enable);

    int32_t AddUidRange(uint32_t netId, const std::vector<NetManagerStandard::UidRange> &uidRanges);

    int32_t DelUidRange(uint32_t netId, const std::vector<NetManagerStandard::UidRange> &uidRanges);

    bool IsVpnOpen();

    bool IsVpnUid(uint32_t uid);

#ifdef FEATURE_NET_FIREWALL_ENABLE
    int32_t SetFirewallCurrentUserId(int32_t userId);

    void ClearAllDnsCache();

    int32_t SetFirewallRules(NetFirewallRuleType type, const std::vector<sptr<NetFirewallBaseRule>> &ruleList,
                             bool isFinish);

    int32_t ClearFirewallRules(NetFirewallRuleType type);

    /* Authorization-plane server set for ONE user — exactly the UNION of
     * every app's resolver-facing server set (the DNS_SERVER map is
     * userId-granular, per-app equality is impossible):
     *  - RULE_DNS servers (primaryDns/standbyDns) of every rule of that
     *    user, per-app AND wildcard keys alike;
     *  - the BASE resolver chain (default network first, see
     *    GetBaseDnsServers) ONLY while some app of the user can still
     *    reach it — i.e. no usable WILDCARD (appUid key 0) rule exists;
     *    a usable wildcard substitutes EVERY app (GetDnsServersByAppUid
     *    falls back to key 0), so the base chain is excluded entirely;
     *  - the public backup server from PUBLIC_DNS_SERVER (appended to the
     *    resolver config by AddPublicDnsServers on BOTH branches), last.
     * The BPF DNS_SERVER map sync consumes this: under default-deny the
     * gate destroys every query to a server outside this face. Base-first
     * ordering (when the base segment is present) is contractual — the
     * DNS_SERVER_MAX_PER_USER truncation in BuildDnsServerKeys must never
     * displace a default-network resolver in favor of a rule/public
     * server. Per-user keying keeps user A's rule servers from
     * authorizing user B's traffic. */
    int32_t GetAuthorizedDnsServers(int32_t userId, std::vector<std::string> &servers);
#endif
    int32_t SetUserDefinedServerFlag(uint16_t netId, bool flag);

    int32_t GetUserDefinedServerFlag(uint16_t netId, bool &flag);

    int32_t GetUserDefinedServerFlag(uint16_t netId, bool &flag, uint32_t uid);

    bool IsUseVpnDns(uint32_t uid);

    int32_t FlushDnsCache(uint16_t netId);

    /* Flush every netId's DNS answer/nodata/ipv6-uid state at once.
     * Used after firewall rule/default mutations so allow-era cached
     * answers cannot bypass a freshly set deny (cache2 hits serve without
     * egress re-adjudication). Returns the number of flushed netIds. */
    int32_t FlushAllDnsCache();

    // NODATA cache methods
    void SetNodataCache(uint16_t netId, uint32_t uid, const std::string &hostName);
    bool IsInNodataCache(uint16_t netId, uint32_t uid, const std::string &hostName);

    // ipv6 uid black list methods
    void SetIpv6UidBlackList(std::vector<int32_t> &netIds, uint32_t uid);
    bool IsInIpv6UidBlackList(uint16_t netId, uint32_t uid);
    // IsInSkipIpv6UidPerHost
    bool IsInSkipIpv6UidPerHost(uint16_t netId, uint32_t uid, const std::string &hostName);
    // preset domain cache methods
    void SetPresetDomains(const std::map<uint32_t, std::vector<std::string>> &domains);
    std::map<uint32_t, std::vector<std::string>> GetPresetDomains() const;
    bool IsPresetDomain(uint32_t uid, const std::string &hostName) const;
    // A preset domain must be non-empty, no longer than DNS_DOMAIN_NAME_SIZE,
    // and consist of letters, digits, '.' and '-' only
    static bool IsValidPresetDomain(const std::string &domain);

private:
    enum class IpFamily : uint8_t {
        IPv4,
        IPv6,
    };

    static bool IsIpFamilyEnable(DnsResolvConfig &config, IpFamily family);

    bool IsIpFamilyEnable(uint16_t netId, IpFamily family);

    bool IsIpFamilyEnable(uint16_t netId, uint32_t uid, IpFamily family);

    DnsParamCache();

    mutable std::mutex privateDnsMutex_;
    int32_t privateDnsMode_ = NetManagerStandard::PRIVATE_DNS_MODE_OFF;
    std::string privateDnsServerName_;

    static std::string MakeCacheKey(uint32_t uid, const std::string &hostName)
    {
        return std::to_string(uid) + "|" + hostName;
    }

    void SetDnsCacheCommon(uint16_t netId, uint32_t uid, const std::string &hostName,
                           const AddrInfo &addrInfo, uint32_t ttl);

    // Locking contract: the caller must hold presetDomainsMutex_ (reads shared presetDomains_
    // without taking the mutex itself)
    bool IsPresetDomainLocked(uint32_t uid, const std::string &hostName) const;

    // Single-lock entry for one DNS result: the preset write and the shared-IP eviction are two
    // sides of the same result and must be decided in this order under one presetDomainsMutex_
    // acquisition (preset-for-this-uid -> write, preset-for-another-uid -> nothing, else evict)
    void SyncDnsResultToBpfMap(uint32_t uid, const std::string &hostName, const std::vector<std::string> &ipAddresses);

    int32_t WritePresetDomainIps(const std::vector<std::string> &ipAddresses);

    static void ClearPresetDomainIps();

    // Locking contract: the caller must hold presetDomainsMutex_. Returns true when the host
    // is preset for at least one configured uid (dns_ip_to_domain_map is global, so preset
    // eligibility must not be judged by the querying uid alone)
    bool IsPresetDomainForAnyUidLocked(const std::string &hostName) const;

    // Locking contract: the caller must hold presetDomainsMutex_. Deletes the given IPs from
    // dns_ip_to_domain_map when present and records them in sharedPresetConflictIps_
    int32_t RemoveSharedPresetDomainIpsLocked(const std::vector<std::string> &ipAddresses);

    // Match an already trimmed host against one uid's preset domain list, without copying it again
    static bool MatchPresetDomainLocked(const std::vector<std::string> &domains, const std::string &bareHost);

    // Trim the trailing NUL added by the resolv client and the optional FQDN trailing dot
    static std::string TrimHostName(const std::string &hostName);

    bool IsPresetCacheKey(const std::string &cacheKey) const;

    void ClearPresetDomainDnsCache();

    std::vector<NetManagerStandard::UidRange> vpnUidRanges_;

    std::list<int32_t> vpnNetId_;

    ffrt::mutex cacheMutex_;

    ffrt::mutex uidRangeMutex_;

    std::atomic_uint defaultNetId_;

    std::map<uint16_t, DnsResolvConfig> serverConfigMap_;

    static std::vector<std::string> SelectNameservers(const std::vector<std::string> &servers);

    std::vector<std::string> RemoveDuplicateNameservers(const std::vector<std::string> &servers);

    int32_t GetVpnResolverConfig(uint32_t uid, std::vector<std::string> &servers,
                                std::vector<std::string> &domains, uint16_t &baseTimeoutMsec,
                                uint8_t &retryCount);

    int32_t GetUserDefinedVpnServerFlag(uint32_t uid, bool &flag);

    /* Base-chain union builder (default network first, dedup) — caller must
     * hold cacheMutex_. Shared by GetBaseDnsServers and (as the leading
     * segment) GetAuthorizedDnsServers. */
    void AppendBaseDnsServersLocked(std::vector<std::string> &ordered, std::set<std::string> &seen);

    // preset domain cache
    std::map<uint32_t, std::vector<std::string>> presetDomains_;
    mutable ffrt::mutex presetDomainsMutex_;
    // IPv4 keys evicted from dns_ip_to_domain_map as shared with non-preset hostnames,
    // guarded by presetDomainsMutex_; cleared on every SetPresetDomains full replacement
    std::set<uint32_t> sharedPresetConflictIps_;
#ifdef FEATURE_NET_FIREWALL_ENABLE
    int32_t GetUserId(int32_t appUid);

    /* Single source of truth for the RULE_DNS semantics — the app face
     * (GetResolverConfigForApp → GetDnsServersByAppUid) and the
     * authorization face (GetAuthorizedDnsServers → this collector) must
     * answer "which servers can this identity's queries go to" with the
     * SAME rules or the DNS gate destroys legitimate queries. */

    /* One app's substitution: exact appUid key, then wildcard key 0,
     * filtered by the app's userId; a rule set with no usable server
     * reports "no substitution" (callers keep the base chain). */
    bool GetDnsServersByAppUid(int32_t appUid, std::vector<std::string> &servers);

    /* THE shared collection primitive of both faces: servers carried by
     * every rule of map key `key` belonging to `userId`, appended to
     * `servers`. Returns true iff at least one usable server was found
     * for this (key, userId). The app face calls it with the app's
     * exact key (then the wildcard key 0 on miss); the authorization
     * face calls it for every key of the map and on key 0 alone to
     * decide full substitution — one predicate, no lockstep comments
     * needed. Caller must hold cacheMutex_. */
    bool CollectDnsServersForKeyLocked(int32_t key, int32_t userId, std::vector<std::string> &servers);

    /* Every server ANY app of this user can be substituted to (all
     * appUid keys of the user plus the wildcard key), deduped into
     * ruleServers. fullySubstituted out-param: true iff a usable
     * WILDCARD (key 0) rule of this user exists — decided by the SAME
     * CollectDnsServersForKeyLocked(0, userId, ...) call the app face's
     * wildcard fallback uses, i.e. the exact predicate substituting a
     * rule-less app of this user. Caller must hold cacheMutex_. */
    void AppendUserRuleDnsServersLocked(int32_t userId, std::vector<std::string> &ruleServers,
                                        bool &fullySubstituted);

    int32_t SetFirewallDnsRules(const std::vector<sptr<NetFirewallDnsRule>> &ruleList);

    FirewallRuleAction GetFirewallRuleAction(int32_t appUid, const std::vector<sptr<NetFirewallDomainRule>> &rules);

    std::vector<sptr<NetFirewallDnsRule>> firewallDnsRules_;

    std::unordered_map<int32_t, std::vector<sptr<NetFirewallDnsRule>>> netFirewallDnsRuleMap_;

    std::atomic<int32_t> currentUserId_ = 0;

    std::vector<sptr<NetsysNative::INetFirewallCallback>> callbacks_;
#endif
};
} // namespace OHOS::nmd
#endif // NETSYS_DNS_PARAM_CACHE_H
