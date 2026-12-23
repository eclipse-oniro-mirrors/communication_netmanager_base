/*
* Copyright (c) 2024 Huawei Device Co., Ltd. All rights reserved.

* The netsys.c is dual licensed: you can use it either under the terms of
* the GPL V2, or the 3-Clause BSD license, at your option.
* See the LICENSE file in the root of this repository for complete details.
*/

#include <linux/bpf.h>
#include <linux/if_packet.h>
#include <linux/if.h>
#include <linux/if_ether.h>
#include <linux/string.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>

#include "bpf_helpers.h"
#include "bpf_def.h"

#ifdef FEATURE_NET_FIREWALL_ENABLE
#include "netfirewall/netfirewall.h"
#endif //FEATURE_NET_FIREWALL_ENABLE

#define SEC(NAME) __attribute__((section(NAME), used))

#ifdef SUPPORT_EBPF_MEM_MIN
static const int32_t APP_STATS_MAP_SIZE = 200;
static const int32_t APP_STATS_MAP_SIZE_MIN = 1;
static const int32_t IFACE_STATS_MAP_SIZE = 64;
static const int32_t IFACE_NAME_MAP_SIZE = 200;
static const int32_t IFACE_NAME_MAP_SIZE_MIN = 1;
static const int32_t OH_SOCK_PERMISSION_MAP_SIZE = 200;
static const int32_t BROKER_SOCK_PERMISSION_MAP_SIZE = 1;
static const int32_t UID_ACCESS_POLICY_ARRAY_SIZE = 1000;
static const int32_t NET_NS_MAP_SIZE = 2000;
#else
static const int32_t APP_STATS_MAP_SIZE = 5000;
static const int32_t APP_STATS_MAP_SIZE_MIN = 5000;
static const int32_t IFACE_STATS_MAP_SIZE = 1000;
static const int32_t IFACE_NAME_MAP_SIZE = 1000;
static const int32_t IFACE_NAME_MAP_SIZE_MIN = 1000;
static const int32_t OH_SOCK_PERMISSION_MAP_SIZE = 1000;
static const int32_t BROKER_SOCK_PERMISSION_MAP_SIZE = 1000;
static const int32_t UID_ACCESS_POLICY_ARRAY_SIZE = 65535;
static const int32_t NET_NS_MAP_SIZE = 5000;
#endif
static const int32_t TRAFFIC_INCREASE_MAP_SIZE = 9;
static const uint32_t TRAFFIC_NOTIFY_TYPE = 3;

// network stats begin
bpf_map_def SEC("maps") iface_stats_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(uint64_t),
    .value_size = sizeof(iface_stats_value),
    .max_entries = IFACE_STATS_MAP_SIZE,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

bpf_map_def SEC("maps") app_uid_stats_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(uint64_t),
    .value_size = sizeof(app_uid_stats_value),
    .max_entries = APP_STATS_MAP_SIZE,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

bpf_map_def SEC("maps") sock_netns_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(sock_netns_key),
    .value_size = sizeof(sock_netns_value),
    .max_entries = NET_NS_MAP_SIZE,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

bpf_map_def SEC("maps") app_uid_sim_stats_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(app_uid_sim_stats_key),
    .value_size = sizeof(app_uid_sim_stats_value),
    .max_entries = APP_STATS_MAP_SIZE,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

bpf_map_def SEC("maps") app_uid_if_stats_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(app_uid_if_stats_key),
    .value_size = sizeof(app_uid_if_stats_value),
    .max_entries = IFACE_NAME_MAP_SIZE,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

bpf_map_def SEC("maps") app_cookie_stats_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(socket_cookie_stats_key),
    .value_size = sizeof(app_cookie_stats_value),
    .max_entries = IFACE_NAME_MAP_SIZE_MIN,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

// 1. 建立一个可用限额map
bpf_map_def SEC("maps") limits_stats_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(traffic_notify_flag),
    .value_size = sizeof(traffic_value),
    .max_entries = TRAFFIC_INCREASE_MAP_SIZE, // slot0:0-monthly limit 1-monthly mark 2-daily mark;slot1: 3 4 5
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

// 2. 建立一个增量map
bpf_map_def SEC("maps") increment_stats_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(uint64_t),
    .value_size = sizeof(traffic_value),
    .max_entries = TRAFFIC_INCREASE_MAP_SIZE,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

// 3. 网卡index
bpf_map_def SEC("maps") ifindex_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(uint8_t),
    .value_size = sizeof(uint64_t),
    .max_entries = 20,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

bpf_map_def SEC("maps") net_stats_ringbuf_map = {
    .type = BPF_MAP_TYPE_RINGBUF,
    .max_entries = 256 * 1024 /* 256 KB */,
};

bpf_map_def SEC("maps") net_status_map = {
    .type =BPF_MAP_TYPE_HASH,
    .key_size = sizeof(uint8_t),
    .value_size = sizeof(uint8_t),
    .max_entries = 3,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

bpf_map_def SEC("maps") net_wlan1_map = {
    .type =BPF_MAP_TYPE_HASH,
    .key_size = sizeof(uint8_t),
    .value_size = sizeof(uint64_t),
    .max_entries = 1,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

static inline __u8 socket_ringbuf_net_stats_event_submit(__u8 flag)
{
    uint8_t *e;
    e = bpf_ringbuf_reserve(&net_stats_ringbuf_map, sizeof(uint8_t), 0);
    if (e) {
        *e = flag;
        bpf_ringbuf_submit(e, 0);
        return 1;
    }
    return 0;
}

/*
 * Single per-program read of skb->family (full rationale in
 * netfirewall_l4_parse.h above is_ipv4_format): the value is threaded to every
 * consumer as a __u32 scalar — the stats helpers below and the firewall chain
 * both take it as their first parameter. Do NOT read skb->family anywhere
 * else in this file: clang CSEs &skb->family across inlined readers, the
 * resulting ctx+88 pointer spills under register pressure, and the BPF
 * verifier rejects its reload-dereference (program load fails with EACCES).
 */
static inline __u32 skb_family(const struct __sk_buff *skb)
{
    return skb->family;
}

/* Per-GSO-segment transport overhead: the inner IP+transport header is
 * carried by every additional segment. 0 for families without one.
 * Self-contained clamp: gso_segs may read 0 (non-GSO paths leave the
 * field unset), the 0th segment carries no extra header — clamp to 1
 * here so (packages - 1) can never wrap the __u32 multiply, whatever
 * the caller passes (the clamp used to live in get_data_len and was
 * moved in with the split so the contract travels with the helper).
 * Split out of get_data_len so each inline stays within the 10-line
 * inline budget (G.FUD.06). */
static inline __u32 get_transport_len(__u32 family, __u32 packages)
{
    packages = (packages < 1) ? 1 : packages;
    __u32 header = 0;
    if (family == AF_INET) {
        header = IPV4_HEADER_LENGTH + TRANSFER_HEADER_LENGTH;
    }
    if (family == AF_INET6) {
        header = IPV6_HEADER_LENGTH + TRANSFER_HEADER_LENGTH;
    }
    return header * (packages - 1);
}

static inline __u32 get_data_len(__u32 family, struct __sk_buff *skb)
{
    __u32 length = skb->len + get_transport_len(family, skb->gso_segs);
    if (skb->vlan_present == 1) {
        length += VLAN_HEADER_LENGTH;
    }
    return length;
}

static traffic_value update_new_incre_value(uint64_t ifindex, __u32 len)
{
    traffic_value *old_value = bpf_map_lookup_elem(&increment_stats_map, &ifindex);
    if (old_value == NULL) {
        traffic_value newValue = 0;
        bpf_map_update_elem(&increment_stats_map, &ifindex, &newValue, BPF_NOEXIST);
        old_value = bpf_map_lookup_elem(&increment_stats_map, &ifindex);
    }

    if (old_value != NULL) {
        *old_value = (*old_value) + len;
        bpf_map_update_elem(&increment_stats_map, &ifindex, old_value, BPF_ANY);
        return *old_value;
    }
    return 0;
}

static traffic_notify_flag is_exceed_daily_mark(uint32_t slotId, traffic_value used_value)
{
    traffic_notify_flag daily_mark = slotId * TRAFFIC_NOTIFY_TYPE + 2; // 2: DAILY_MARK
    traffic_value *day_mark_avai = bpf_map_lookup_elem(&limits_stats_map, &daily_mark);

    traffic_value max_value = UINT64_MAX;
    if (day_mark_avai == NULL) {
        bpf_map_update_elem(&limits_stats_map, &daily_mark, &max_value, BPF_NOEXIST);
        day_mark_avai = bpf_map_lookup_elem(&limits_stats_map, &daily_mark);
    }
    if (day_mark_avai != NULL && used_value > *day_mark_avai) {
        bpf_map_update_elem(&limits_stats_map, &daily_mark, &max_value, BPF_ANY);
        return daily_mark;
    }
    return UINT8_MAX;
}

static traffic_notify_flag is_exceed_mothly_mark(uint32_t slotId, traffic_value used_value)
{
    traffic_notify_flag monthly_mark = slotId * TRAFFIC_NOTIFY_TYPE + 1; // 1: MONTHLY_MARK
    traffic_value *monthly_mark_avai = bpf_map_lookup_elem(&limits_stats_map, &monthly_mark);

    traffic_value max_value = UINT64_MAX;
    if (monthly_mark_avai == NULL) {
        bpf_map_update_elem(&limits_stats_map, &monthly_mark, &max_value, BPF_NOEXIST);
        monthly_mark_avai = bpf_map_lookup_elem(&limits_stats_map, &monthly_mark);
    }
    if (monthly_mark_avai != NULL && used_value > *monthly_mark_avai) {
        bpf_map_update_elem(&limits_stats_map, &monthly_mark, &max_value, BPF_ANY);
        return monthly_mark;
    }
    return UINT8_MAX;
}

static traffic_notify_flag is_exceed_mothly_limit(uint32_t slotId, traffic_value used_value)
{
    traffic_notify_flag monthly_limit = slotId * TRAFFIC_NOTIFY_TYPE + 0; // 0: MONTHLY_LIMIT
    traffic_value *monthly_limit_avai = bpf_map_lookup_elem(&limits_stats_map, &monthly_limit);

    traffic_value max_value = UINT64_MAX;
    if (monthly_limit_avai == NULL) {
        bpf_map_update_elem(&limits_stats_map, &monthly_limit, &max_value, BPF_NOEXIST);
        monthly_limit_avai = bpf_map_lookup_elem(&limits_stats_map, &monthly_limit);
    }
    if (monthly_limit_avai != NULL && used_value > *monthly_limit_avai) {
        bpf_map_update_elem(&limits_stats_map, &monthly_limit, &max_value, BPF_ANY);
        return monthly_limit;
    }
    return UINT8_MAX;
}

static void process_traffic_notify(struct __sk_buff *skb, uint64_t ifindex)
{
    uint8_t slot0 = 0;
    uint8_t slot1 = 1;
    uint8_t curSlotId = UINT8_MAX;
    uint64_t *cur_rmnet_ifindex = bpf_map_lookup_elem(&ifindex_map, &slot0);
    if (cur_rmnet_ifindex == NULL || *cur_rmnet_ifindex != ifindex) {
        cur_rmnet_ifindex = bpf_map_lookup_elem(&ifindex_map, &slot1);
        if (cur_rmnet_ifindex == NULL || *cur_rmnet_ifindex != ifindex) {
            return;
        } else {
            curSlotId = slot1;
        }
    } else {
        curSlotId = slot0;
    }
 
    traffic_value used_value = update_new_incre_value(ifindex, skb->len);
    if (used_value == 0) {
        return;
    }
    traffic_notify_flag flag = is_exceed_mothly_limit(curSlotId, used_value);
    if (flag == UINT8_MAX) {
        flag = is_exceed_mothly_mark(curSlotId, used_value);
        if (flag == UINT8_MAX) {
            flag = is_exceed_daily_mark(curSlotId, used_value);
        }
    }
    if (flag != UINT8_MAX) {
        socket_ringbuf_net_stats_event_submit(flag);
    }
}

SEC("socket/iface/stats")
int socket_iface_stats(struct __sk_buff *skb)
{
    if (skb == NULL) {
        return 1;
    }

    if (skb->pkt_type == PACKET_LOOPBACK) {
        return 1;
    }

    uint64_t ifindex = skb->ifindex;
    iface_stats_value *value_if = bpf_map_lookup_elem(&iface_stats_map, &ifindex);
    if (value_if == NULL) {
        iface_stats_value newValue = {};
        bpf_map_update_elem(&iface_stats_map, &ifindex, &newValue, BPF_NOEXIST);
        value_if = bpf_map_lookup_elem(&iface_stats_map, &ifindex);
    }

    if (skb->pkt_type == PACKET_OUTGOING) {
        if (value_if != NULL) {
            __sync_fetch_and_add(&value_if->txPackets, 1);
            __sync_fetch_and_add(&value_if->txBytes, skb->len);
        }
    } else {
        if (value_if != NULL) {
            __sync_fetch_and_add(&value_if->rxPackets, 1);
            __sync_fetch_and_add(&value_if->rxBytes, skb->len);
        }
    }

    process_traffic_notify(skb, ifindex);
    return 1;
}

bpf_map_def SEC("maps") app_uid_access_policy_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(app_uid_key),
    .value_size = sizeof(uid_access_policy_value),
    .max_entries = UID_ACCESS_POLICY_ARRAY_SIZE,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

bpf_map_def SEC("maps") broker_uid_access_policy_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(app_uid_key),
    .value_size = sizeof(app_uid_key),
    .max_entries = APP_STATS_MAP_SIZE_MIN,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

bpf_map_def SEC("maps") net_index_and_iface_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(net_index),
    .value_size = sizeof(net_interface_name_id),
    .max_entries = 5,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

bpf_map_def SEC("maps") ifindex_and_net_type_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(if_index),
    .value_size = sizeof(net_interface_name_id),
    .max_entries = 5,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

static inline net_bear_type_map_value check_socket_fwmark(__u32 mark)
{
    __u8 explicitlySelected = (mark >> 16) & (0x1);
    net_bear_type_map_value net_bear_mark_type = NETWORK_BEARER_TYPE_INITIAL;
    // explicitlySelected == 1 means the socket fwmark is set
    if (explicitlySelected == 1) {
        void *ifaceC_map_ptr = &net_index_and_iface_map;
        __u16 TmpnetId = mark & (0x0000FFFF);
        net_interface_name_id *ifaceC = bpf_map_lookup_elem(ifaceC_map_ptr, &TmpnetId);
        // ifaceC == NULL, default bear type (*net_bear_type) is used.
        if (ifaceC != NULL) {
            net_bear_mark_type = *ifaceC;
        }
    }
    return net_bear_mark_type;
}

static inline net_bear_type_map_value check_socket_bound_dev_if(__u32 ifIndex)
{
    net_bear_type_map_value net_bear_mark_type = NETWORK_BEARER_TYPE_INITIAL;
    void *ifnet_map_ptr = &ifindex_and_net_type_map;
    net_interface_name_id *ifaceC = bpf_map_lookup_elem(ifnet_map_ptr, &ifIndex);
    if (ifaceC != NULL) {
        net_bear_mark_type = *ifaceC;
    }
    return net_bear_mark_type;
}

static inline net_bear_type_map_value check_socket_select_net(struct bpf_sock *sk)
{
    net_bear_type_map_value net_bear_mark_type = NETWORK_BEARER_TYPE_INITIAL;
    if (sk == NULL) {
        return net_bear_mark_type;
    }
    net_bear_mark_type = check_socket_fwmark(sk->mark);
    net_bear_type_map_value net_bear_bound_type = check_socket_bound_dev_if(sk->bound_dev_if);
    if (net_bear_bound_type != NETWORK_BEARER_TYPE_INITIAL) {
        net_bear_mark_type = net_bear_bound_type;
    }
    return net_bear_mark_type;
}

bpf_map_def SEC("maps") net_bear_type_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(net_bear_id_key),
    .value_size = sizeof(net_bear_type_map_value),
    .max_entries = IFACE_NAME_MAP_SIZE,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

static inline __u8 check_network_policy(net_bear_type_map_value net_bear_mark_type,
                                        uid_access_policy_value *netAccessPolicyValue)
{
    if (((net_bear_mark_type == NETWORK_BEARER_TYPE_WIFI) && (!netAccessPolicyValue->wifiPolicy)) ||
        ((net_bear_mark_type == NETWORK_BEARER_TYPE_CELLULAR) && (!netAccessPolicyValue->cellularPolicy))) {
        return 0;
    } else if (net_bear_mark_type != NETWORK_BEARER_TYPE_INITIAL) {
        return 1;
    }
    if (((netAccessPolicyValue->netIfIndex == NETWORK_BEARER_TYPE_WIFI) && (!netAccessPolicyValue->wifiPolicy)) ||
        ((netAccessPolicyValue->netIfIndex == NETWORK_BEARER_TYPE_CELLULAR) &&
        (!netAccessPolicyValue->cellularPolicy))) {
        return 0;
    }
    if (netAccessPolicyValue->netIfIndex == NETWORK_BEARER_TYPE_INITIAL) {
        void *net_bear_map_ptr = &net_bear_type_map;
        net_bear_id_key net_bear_id = DEFAULT_NETWORK_BEARER_MAP_KEY;
        net_bear_type_map_value *net_bear_type = bpf_map_lookup_elem(net_bear_map_ptr, &net_bear_id);
        if (net_bear_type == NULL) {
            return 1;
        }

        if (((*net_bear_type == NETWORK_BEARER_TYPE_CELLULAR)) && (!netAccessPolicyValue->cellularPolicy)) {
            return 0;
        }
        if (((*net_bear_type == NETWORK_BEARER_TYPE_WIFI)) && (!netAccessPolicyValue->wifiPolicy)) {
            return 0;
        }
    }
    return 1;
}

static inline __u64 check_broker_policy(uint64_t uid)
{
    if (uid < SIM_UID_MIN) {
        return uid;
    }
    uint64_t network_access_uid = uid;
    void *broker_map_ptr = &broker_uid_access_policy_map;
    app_uid_key *broker_uid_key = (app_uid_key *)&uid;
    app_uid_key *broker_uid_value = bpf_map_lookup_elem(broker_map_ptr, broker_uid_key);
    if (broker_uid_value != NULL) {
        network_access_uid = *broker_uid_value;
        return network_access_uid;
    } else {
        __u32 broker_default_uid = DEFAULT_BROKER_UID_KEY;
        app_uid_key *broker_default_value = bpf_map_lookup_elem(broker_map_ptr, &broker_default_uid);
        if (broker_default_value != NULL && uid > SIM_UID_MIN && uid < SIM_UID_MAX) {
            network_access_uid = *broker_default_value;
            bpf_map_update_elem(broker_map_ptr, broker_uid_key, broker_default_value, BPF_NOEXIST);
        }
    }
    return network_access_uid;
}

static inline __u32 filter_sim_stats(__u32 ipv4)
{
    if (IS_MATCHED_IP(ipv4, WLAN_IPv4) || IS_MATCHED_IP(ipv4, CELLULAR_IPv4) || IS_MATCHED_IP(ipv4, CELLULAR_IPv42)) {
        return 1;
    }
    return 0;
}

static inline __u32 get_iface_type(__u32 ipv4)
{
    if (IS_MATCHED_IP(ipv4, WLAN_IPv4)) {
        return IFACE_TYPE_WIFI;
    }
    if (IS_MATCHED_IP(ipv4, CELLULAR_IPv4) || IS_MATCHED_IP(ipv4, CELLULAR_IPv42)) {
        return IFACE_TYPE_CELLULAR;
    }
    return 0;
}

static __u32 rgm_stats_rx_count(__u32 family, struct __sk_buff *skb, __u64 sock_uid)
{
    __u32 ip = 0;
    if (family == AF_INET && filter_sim_stats(skb->local_ip4) == 1) {
        ip = skb->local_ip4;
    } else if (family == AF_INET6 && filter_sim_stats(skb->local_ip6[3]) == 1) { // 3: the last 32 bit
        ip = skb->local_ip6[3]; // 3: the last 32 bit
    }
    if (ip != 0) {
        app_uid_sim_stats_key key_sim = {.uId = sock_uid, .ifIndex = skb->ifindex,
                                         .ifType = get_iface_type(ip)};
        app_uid_sim_stats_value *value_uid_sim = bpf_map_lookup_elem(&app_uid_sim_stats_map, &key_sim);
        if (value_uid_sim == NULL) {
            app_uid_sim_stats_value newValue = {};
            bpf_map_update_elem(&app_uid_sim_stats_map, &key_sim, &newValue, BPF_NOEXIST);
            value_uid_sim = bpf_map_lookup_elem(&app_uid_sim_stats_map, &key_sim);
        }
        if (value_uid_sim != NULL) {
            __sync_fetch_and_add(&value_uid_sim->rxPackets, 1);
            __sync_fetch_and_add(&value_uid_sim->rxBytes, get_data_len(family, skb));
        }
    }
    return 0;
}

static __u32 rgm_stats_tx_count(__u32 family, struct __sk_buff *skb, __u64 sock_uid)
{
    __u32 ip = 0;
    if (family == AF_INET && filter_sim_stats(skb->local_ip4) == 1) {
        ip = skb->local_ip4;
    } else if (family == AF_INET6 && filter_sim_stats(skb->local_ip6[3]) == 1) { // 3: the last 32 bit
        ip = skb->local_ip6[3]; // 3: the last 32 bit
    }
    if (ip != 0) {
        app_uid_sim_stats_key key_sim = {.uId = sock_uid, .ifIndex = skb->ifindex,
                                         .ifType = get_iface_type(ip)};
        app_uid_sim_stats_value *value_uid_sim = bpf_map_lookup_elem(&app_uid_sim_stats_map, &key_sim);
        if (value_uid_sim == NULL) {
            app_uid_sim_stats_value newValue = {};
            bpf_map_update_elem(&app_uid_sim_stats_map, &key_sim, &newValue, BPF_NOEXIST);
            value_uid_sim = bpf_map_lookup_elem(&app_uid_sim_stats_map, &key_sim);
        }
        if (value_uid_sim != NULL) {
            __sync_fetch_and_add(&value_uid_sim->txPackets, 1);
            __sync_fetch_and_add(&value_uid_sim->txBytes, get_data_len(family, skb));
        }
    }
    return 0;
}

/* ===== cgroup_skb hooks: firewall dual-attach split =====
 * fw-on splits each direction into TWO attached programs (fw-off keeps
 * the single stats-only program):
 *   - the dns program (cgroup_skb/uid/{in,e}gress_dns) attaches FIRST
 *     (section order = source order = attach order) and runs the DNS
 *     chain as bpf-to-bpf subprograms — the subprogram boundary is a
 *     ~100x state-space saver (13.5k insns measured vs >1M with the
 *     chain inlined). A tail call is NOT an option for the handoff:
 *     the HongMeng kernel runs BPF interpreted and rejects programs
 *     mixing bpf_tail_call with bpf-to-bpf calls.
 *   - the main program attaches second and runs the policy chain +
 *     stats tail.
 * Both attach with BPF_F_ALLOW_MULTI; the kernel ANDs the verdicts, so
 * a DNS DROP is final under either early-exit or run-all semantics (the
 * run-all stats/ct side effects for DNS-dropped packets are the
 * accepted, documented deviation). The per-domain gate and the staged
 * query record cross the program boundary via per-CPU scratch maps. */

static __always_inline int do_stats_ingress(__u32 family, struct __sk_buff *skb)
{
    if (skb->pkt_type == PACKET_LOOPBACK) {
        return 1;
    }
    uint64_t sock_uid = bpf_get_socket_uid(skb);
    sock_netns_key key_sock_netns1 = sock_uid;
    sock_netns_value *value_sock_netns1 = bpf_map_lookup_elem(&sock_netns_map, &key_sock_netns1);
    sock_netns_key key_sock_netns2 = SOCK_COOKIE_ID_NULL;
    sock_netns_value *value_sock_netns2 = bpf_map_lookup_elem(&sock_netns_map, &key_sock_netns2);
    uint64_t network_access_uid = sock_uid;
    if (value_sock_netns1 != NULL && value_sock_netns2 != NULL && *value_sock_netns1 != *value_sock_netns2) {
        network_access_uid = check_broker_policy(sock_uid);
    }

    uid_access_policy_value *netAccessPolicyValue =
        bpf_map_lookup_elem(&app_uid_access_policy_map, &network_access_uid);
    if (netAccessPolicyValue != NULL) {
        net_bear_type_map_value net_bear_mark_type = check_socket_fwmark(skb->mark);
        net_bear_type_map_value net_bear_bound_type = check_socket_bound_dev_if(skb->ifindex);
        if (net_bear_bound_type != NETWORK_BEARER_TYPE_INITIAL) {
            net_bear_mark_type = net_bear_bound_type;
        }
        if (check_network_policy(net_bear_mark_type, netAccessPolicyValue) == 0) {
            return 0;
        }
    }
    app_uid_stats_value *value = bpf_map_lookup_elem(&app_uid_stats_map, &sock_uid);
    if (value == NULL) {
        app_uid_stats_value newValue = {};
        bpf_map_update_elem(&app_uid_stats_map, &sock_uid, &newValue, BPF_NOEXIST);
        value = bpf_map_lookup_elem(&app_uid_stats_map, &sock_uid);
    }
    if (value != NULL) {
        __sync_fetch_and_add(&value->rxPackets, 1);
        __sync_fetch_and_add(&value->rxBytes, skb->len);
    }
    socket_cookie_stats_key sock_cookie = bpf_get_socket_cookie(skb);
    app_cookie_stats_value *value_cookie = bpf_map_lookup_elem(&app_cookie_stats_map, &sock_cookie);
    if (value_cookie == NULL) {
        app_cookie_stats_value newValue = {};
        bpf_map_update_elem(&app_cookie_stats_map, &sock_cookie, &newValue, BPF_NOEXIST);
        value_cookie = bpf_map_lookup_elem(&app_cookie_stats_map, &sock_cookie);
    }
    if (value_cookie != NULL) {
        __sync_fetch_and_add(&value_cookie->rxPackets, 1);
        __sync_fetch_and_add(&value_cookie->rxBytes, skb->len);
    }

    if (value_sock_netns1 != NULL && value_sock_netns2 != NULL && *value_sock_netns1 == *value_sock_netns2) {
        app_uid_if_stats_key key = {.uId = sock_uid, .ifIndex = skb->ifindex};
        app_uid_if_stats_value *value_uid_if = bpf_map_lookup_elem(&app_uid_if_stats_map, &key);
        if (value_uid_if == NULL) {
            app_uid_if_stats_value newValue = {};
            bpf_map_update_elem(&app_uid_if_stats_map, &key, &newValue, BPF_NOEXIST);
            value_uid_if = bpf_map_lookup_elem(&app_uid_if_stats_map, &key);
        }
        if (value_uid_if != NULL) {
            __sync_fetch_and_add(&value_uid_if->rxPackets, 1);
            __sync_fetch_and_add(&value_uid_if->rxBytes, get_data_len(family, skb));
        }
    } else {
        rgm_stats_rx_count(family, skb, sock_uid);
    }
    return 1;
}

#ifdef FEATURE_NET_FIREWALL_ENABLE
/* Ingress policy chain + stats, running in the attached main program
 * (the only caller). */
static __always_inline int do_ingress_main(__u32 family, struct __sk_buff *skb)
{
    if (fw_policy_after_ingress(family, skb) != SK_PASS) {
        return SK_DROP;
    }
    return do_stats_ingress(family, skb);
}
#endif // FEATURE_NET_FIREWALL_ENABLE

#ifdef FEATURE_NET_FIREWALL_ENABLE
/* DNS program for ingress, attached to the same cgroup BEFORE the main
 * program (section order = source order = attach order): runs the DNS
 * chain — kept as bpf-to-bpf subprograms, the ~100x state-space saver
 * that fits the verifier budget (13.5k insns measured vs >1M with the
 * chain inlined) — and short-circuits denied DNS with its own verdict.
 * A tail call is NOT an option for the handoff to the policy chain: the
 * HongMeng kernel runs BPF interpreted and rejects programs mixing
 * bpf_tail_call with bpf-to-bpf calls. The handoff is the attach-time
 * multi-program verdict instead: both programs attach with
 * BPF_F_ALLOW_MULTI and the kernel ANDs the verdicts, so a DNS DROP is
 * final under either early-exit or run-all semantics. */
SEC("cgroup_skb/uid/ingress_dns")
int bpf_cgroup_skb_ingress_dns(struct __sk_buff *skb)
{
    if (skb == NULL) {
        return SK_PASS;
    }
    __u32 family = skb_family(skb);
    /* No gate context on ingress — see fw_policy_after_ingress. A deny
     * verdict never staged a query record, so no flush is needed on the
     * DROP path (pre-split behavior: the hook-side flush with
     * passed=false was a no-op here). */
    if (match_dns_query(family, skb, INGRESS, NULL) == SK_DROP) {
        return dns_sniff_drop(family, skb, INGRESS);
    }
    return SK_PASS;
}
#endif // FEATURE_NET_FIREWALL_ENABLE

SEC("cgroup_skb/uid/ingress")
int bpf_cgroup_skb_uid_ingress(struct __sk_buff *skb)
{
    if (skb == NULL) {
        return 1;
    }
    /* Single per-program family read — see skb_family() above. */
    __u32 family = skb_family(skb);
#ifdef FEATURE_NET_FIREWALL_ENABLE
    /* Second attachment (the dns program above runs first): policy
     * chain + stats. If the kernel runs all attached programs instead
     * of early-exiting on the dns program's DROP, this program also
     * sees DNS-dropped packets — its stats/ct side effects for them are
     * the accepted, documented deviation (final verdict still DROP). */
    return do_ingress_main(family, skb);
#else
    return do_stats_ingress(family, skb);
#endif
}

static __always_inline int do_stats_egress(__u32 family, struct __sk_buff *skb)
{
    if (skb->pkt_type == PACKET_LOOPBACK) {
        return 1;
    }
    uint64_t sock_uid = bpf_get_socket_uid(skb);
    sock_netns_key key_sock_netns1 = sock_uid;
    sock_netns_value *value_sock_netns1 = bpf_map_lookup_elem(&sock_netns_map, &key_sock_netns1);
    sock_netns_key key_sock_netns2 = SOCK_COOKIE_ID_NULL;
    sock_netns_value *value_sock_netns2 = bpf_map_lookup_elem(&sock_netns_map, &key_sock_netns2);
    uint64_t network_access_uid = sock_uid;
    if (value_sock_netns1 != NULL && value_sock_netns2 != NULL && *value_sock_netns1 != *value_sock_netns2) {
        network_access_uid = check_broker_policy(sock_uid);
    }
    uid_access_policy_value *netAccessPolicyValue =
        bpf_map_lookup_elem(&app_uid_access_policy_map, &network_access_uid);
    if (netAccessPolicyValue != NULL) {
        net_bear_type_map_value net_bear_mark_type = check_socket_fwmark(skb->mark);
        net_bear_type_map_value net_bear_bound_type = check_socket_bound_dev_if(skb->ifindex);
        if (net_bear_bound_type != NETWORK_BEARER_TYPE_INITIAL) {
            net_bear_mark_type = net_bear_bound_type;
        }
        if (check_network_policy(net_bear_mark_type, netAccessPolicyValue) == 0) {
            return 0;
        }
    }

    app_uid_stats_value *value = bpf_map_lookup_elem(&app_uid_stats_map, &sock_uid);
    if (value == NULL) {
        app_uid_stats_value newValue = {};
        bpf_map_update_elem(&app_uid_stats_map, &sock_uid, &newValue, BPF_NOEXIST);
        value = bpf_map_lookup_elem(&app_uid_stats_map, &sock_uid);
    }
    if (value != NULL) {
        __sync_fetch_and_add(&value->txPackets, 1);
        __sync_fetch_and_add(&value->txBytes, skb->len);
    }
    socket_cookie_stats_key sock_cookie = bpf_get_socket_cookie(skb);
    app_cookie_stats_value *value_cookie = bpf_map_lookup_elem(&app_cookie_stats_map, &sock_cookie);
    if (value_cookie == NULL) {
        app_cookie_stats_value newValue = {};
        bpf_map_update_elem(&app_cookie_stats_map, &sock_cookie, &newValue, BPF_NOEXIST);
        value_cookie = bpf_map_lookup_elem(&app_cookie_stats_map, &sock_cookie);
    }
    if (value_cookie != NULL) {
        __sync_fetch_and_add(&value_cookie->txPackets, 1);
        __sync_fetch_and_add(&value_cookie->txBytes, skb->len);
    }

    if (value_sock_netns1 != NULL && value_sock_netns2 != NULL && *value_sock_netns1 == *value_sock_netns2) {
        app_uid_if_stats_key key = {.uId = sock_uid, .ifIndex = skb->ifindex};
        app_uid_if_stats_value *value_uid_if = bpf_map_lookup_elem(&app_uid_if_stats_map, &key);
        if (value_uid_if == NULL) {
            app_uid_if_stats_value newValue = {};
            bpf_map_update_elem(&app_uid_if_stats_map, &key, &newValue, BPF_NOEXIST);
            value_uid_if = bpf_map_lookup_elem(&app_uid_if_stats_map, &key);
        }
        if (value_uid_if != NULL) {
            __sync_fetch_and_add(&value_uid_if->txPackets, 1);
            __sync_fetch_and_add(&value_uid_if->txBytes, get_data_len(family, skb));
        }
    } else {
        rgm_stats_tx_count(family, skb, sock_uid);
    }
    return 1;
}

#ifdef FEATURE_NET_FIREWALL_ENABLE
/* Full egress continuation: policy chain (gate ctx from the dns program
 * for DNS packets), record flush at the verdict point, then the stats
 * tail. Runs in the attached main program (the only caller). */
static __always_inline int do_egress_main(__u32 family, struct __sk_buff *skb, const struct dns_gate_ctx *gate)
{
    enum sk_action fw_act = fw_policy_after_egress(family, skb, gate);
    /* C9 §5.3: the DNS query record flush point. It sits AFTER the policy
     * call (the final verdict is known here without restructuring the multi-
     * return policy chain) and BEFORE the loopback early return inside the
     * stats tail, so loopback-delivered queries also flush. Queries that end
     * up DROPped never write a record — a forged "response" for a blocked
     * query cannot learn. */
    flush_dns_query_record(skb, fw_act == SK_PASS);
    if (fw_act != SK_PASS) {
        return SK_DROP;
    }
    return do_stats_egress(family, skb);
}
#endif // FEATURE_NET_FIREWALL_ENABLE

#ifdef FEATURE_NET_FIREWALL_ENABLE
/* DNS program for egress — attached BEFORE the main program (runs
 * first); see the ingress dns program for the dual-attach rationale. */
SEC("cgroup_skb/uid/egress_dns")
int bpf_cgroup_skb_egress_dns(struct __sk_buff *skb)
{
    if (skb == NULL) {
        return SK_PASS;
    }
    __u32 family = skb_family(skb);
    /* Gate ctx transport to the policy program: the per-domain verdict
     * for an egress query crosses the program boundary through the
     * per-CPU scratch map (separate attachments share the same CPU and
     * the same packet; BPF programs are non-preemptible). Cleared every
     * run BEFORE the chain: the chain writes it only for a parseable
     * egress query, so without this clear a stale slot from the previous
     * DNS packet would leak into the policy program. */
    __u32 zero = 0;
    struct dns_gate_ctx *gate = bpf_map_lookup_elem(&DNS_GATE_SCRATCH_MAP, &zero);
    if (gate != NULL) {
        __builtin_memset(gate, 0, sizeof(*gate));
    }
    if (match_dns_query(family, skb, EGRESS, gate) == SK_DROP) {
        /* A deny verdict never staged a record; kept for exact parity
         * with the pre-split hook (no-op). */
        flush_dns_query_record(skb, false);
        return dns_sniff_drop(family, skb, EGRESS);
    }
    return SK_PASS;
}
#endif // FEATURE_NET_FIREWALL_ENABLE

SEC("cgroup_skb/uid/egress")
int bpf_cgroup_skb_uid_egress(struct __sk_buff *skb)
{
    if (skb == NULL) {
        return 1;
    }
    /* Single per-program family read — see skb_family() above. */
    __u32 family = skb_family(skb);
#ifdef FEATURE_NET_FIREWALL_ENABLE
    /* Second attachment — see the ingress main program for the
     * dual-attach semantics. The gate ctx was staged by the egress dns
     * program above (attached first, runs first on the same CPU/packet);
     * a failed lookup keeps the gate closed (fail-closed for the release
     * hatch). */
    __u32 zero = 0;
    struct dns_gate_ctx *gate = bpf_map_lookup_elem(&DNS_GATE_SCRATCH_MAP, &zero);
    return do_egress_main(family, skb, gate);
#else
    return do_stats_egress(family, skb);
#endif
}
// network stats end

// internet permission begin
bpf_map_def SEC("maps") oh_sock_permission_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(sock_permission_key),
    .value_size = sizeof(sock_permission_value),
    .max_entries = OH_SOCK_PERMISSION_MAP_SIZE,
};

bpf_map_def SEC("maps") broker_sock_permission_map = {
    .type = BPF_MAP_TYPE_HASH,
    .key_size = sizeof(sock_permission_key),
    .value_size = sizeof(sock_permission_value),
    .max_entries = BROKER_SOCK_PERMISSION_MAP_SIZE,
};

SEC("cgroup_sock/inet_create_socket")
int inet_create_socket(struct bpf_sock *sk)
{
    __u64 uid_gid = bpf_get_current_uid_gid();
    sock_netns_key key_sock_netns1 = uid_gid & 0x00000000FFFFFFFF;
    sock_netns_value value_sock_netns1 = bpf_get_netns_cookie(sk);
    bpf_map_update_elem(&sock_netns_map, &key_sock_netns1, &value_sock_netns1, BPF_NOEXIST);
    sock_netns_key key_sock_netns2 = SOCK_COOKIE_ID_NULL;
    sock_netns_value value_sock_netns2 = bpf_get_netns_cookie(NULL);
    bpf_map_update_elem(&sock_netns_map, &key_sock_netns2, &value_sock_netns2, BPF_NOEXIST);

    void *map_ptr = &oh_sock_permission_map;
    if (bpf_get_netns_cookie(sk) != bpf_get_netns_cookie(NULL)) {
        map_ptr = &broker_sock_permission_map;
    }

    __u32 uid = (__u32)(uid_gid & 0x00000000FFFFFFFF);
    sock_permission_value *value = bpf_map_lookup_elem(map_ptr, &uid);
    // value == NULL means that the process attached to this uid is not a hap process which started by appspawn
    // it is a native process, native process should have this permission
    if (value == NULL) {
        return 1;
    }
    // *value == 0 means no permission
    if (*value == 0) {
        return 0;
    }
    return 1;
}

SEC("cgroup_sock/inet_release_socket")
int inet_release_socket(struct bpf_sock *sk)
{
    sock_netns_key key_sock_netns = bpf_get_socket_cookie(sk);
    bpf_map_delete_elem(&sock_netns_map, &key_sock_netns);

    socket_cookie_stats_key key_sock_cookie = bpf_get_socket_cookie(sk);
    bpf_map_delete_elem(&app_cookie_stats_map, &key_sock_cookie);
    return 1;
}
// internet permission end

bpf_map_def SEC("maps") ringbuf_map = {
    .type = BPF_MAP_TYPE_RINGBUF,
    .max_entries = 256 * 1024 /* 256 KB */,
};

static inline __u8 socket_check_network_policy(net_bear_type_map_value net_bear_mark_type,
    net_bear_type_map_value *net_bear_type, uid_access_policy_value *value)
{
    if (((net_bear_mark_type == NETWORK_BEARER_TYPE_WIFI) && (!value->wifiPolicy)) ||
        ((net_bear_mark_type == NETWORK_BEARER_TYPE_CELLULAR) && (!value->cellularPolicy))) {
        return 0;
    } else if (net_bear_mark_type != NETWORK_BEARER_TYPE_INITIAL) {
        return 1;
    }
    if (((*net_bear_type == NETWORK_BEARER_TYPE_WIFI) && (!value->wifiPolicy)) ||
        ((*net_bear_type == NETWORK_BEARER_TYPE_CELLULAR) && (!value->cellularPolicy))) {
        return 0;
    }
    return 1;
}

static inline __u8 socket_ringbuf_event_submit(__u32 uid)
{
    uint32_t *e;
    e = bpf_ringbuf_reserve(&ringbuf_map, sizeof(*e), 0);
    if (e) {
        *e = uid;
        bpf_ringbuf_submit(e, 0);
        return 1;
    }
    return 0;
}

SEC("cgroup_addr/bind4")
static int inet_check_bind4(struct bpf_sock_addr *ctx)
{
    void *map_ptr = &app_uid_access_policy_map;
    __u64 uid_gid = bpf_get_current_uid_gid();
    __u32 uid = (__u32)(uid_gid & 0x00000000FFFFFFFF);
    if (bpf_get_netns_cookie(ctx) != bpf_get_netns_cookie(NULL)) {
        uid = check_broker_policy(uid);
    }

    uid_access_policy_value *value = bpf_map_lookup_elem(map_ptr, &uid);
    // value == NULL means that the process attached to this uid is not a hap process which has a default configuration
    if (value == NULL) {
        return 1;
    }

    void *net_bear_map_ptr = &net_bear_type_map;
    net_bear_id_key net_bear_id = DEFAULT_NETWORK_BEARER_MAP_KEY;
    net_bear_type_map_value *net_bear_type = bpf_map_lookup_elem(net_bear_map_ptr, &net_bear_id);
    if (net_bear_type == NULL) {
        return 1;
    }

    struct bpf_sock *sk = ctx->sk;
    net_bear_type_map_value net_bear_mark_type = check_socket_select_net(sk);
    if (socket_check_network_policy(net_bear_mark_type, net_bear_type, value) == 0) {
        if (value->diagAckFlag) {
            return 0;
        }

        // the policy configuration needs to be reconfirmed or the network bearer changes
        if (value->configSetFromFlag) {
            if (socket_ringbuf_event_submit(uid) != 0) {
                value->diagAckFlag = 1;
            }
        }
        value->netIfIndex = *net_bear_type;
        bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
        return 0;
    }

    value->netIfIndex = *net_bear_type;
    bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
    return 1;
}

SEC("cgroup_addr/bind6")
static int inet_check_bind6(struct bpf_sock_addr *ctx)
{
    void *map_ptr = &app_uid_access_policy_map;
    __u64 uid_gid = bpf_get_current_uid_gid();
    __u32 uid = (__u32)(uid_gid & 0x00000000FFFFFFFF);
    if (bpf_get_netns_cookie(ctx) != bpf_get_netns_cookie(NULL)) {
        uid = check_broker_policy(uid);
    }

    uid_access_policy_value *value = bpf_map_lookup_elem(map_ptr, &uid);
    // value == NULL means that the process attached to this uid is not a hap process which has a default configuration
    if (value == NULL) {
        return 1;
    }

    void *net_bear_map_ptr = &net_bear_type_map;
    net_bear_id_key net_bear_id = DEFAULT_NETWORK_BEARER_MAP_KEY;
    net_bear_type_map_value *net_bear_type = bpf_map_lookup_elem(net_bear_map_ptr, &net_bear_id);
    if (net_bear_type == NULL) {
        return 1;
    }

    struct bpf_sock *sk = ctx->sk;
    net_bear_type_map_value net_bear_mark_type = check_socket_select_net(sk);
    if (socket_check_network_policy(net_bear_mark_type, net_bear_type, value) == 0) {
        if (value->diagAckFlag) {
            return 0;
        }

        // the policy configuration needs to be reconfirmed or the network bearer changes
        if (value->configSetFromFlag) {
            if (socket_ringbuf_event_submit(uid) != 0) {
                value->diagAckFlag = 1;
            }
        }
        value->netIfIndex = *net_bear_type;
        bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
        return 0;
    }

    value->netIfIndex = *net_bear_type;
    bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
    return 1;
}

SEC("cgroup_addr/connect4")
static int inet_check_connect4(struct bpf_sock_addr *ctx)
{
    void *map_ptr = &app_uid_access_policy_map;
    __u64 uid_gid = bpf_get_current_uid_gid();
    __u32 uid = (__u32)(uid_gid & 0x00000000FFFFFFFF);
    if (bpf_get_netns_cookie(ctx) != bpf_get_netns_cookie(NULL)) {
        uid = check_broker_policy(uid);
    }

    uid_access_policy_value *value = bpf_map_lookup_elem(map_ptr, &uid);
    // value == NULL means that the process attached to this uid is not a hap process which has a default configuration
    if (value == NULL) {
        return 1;
    }

    void *net_bear_map_ptr = &net_bear_type_map;
    net_bear_id_key net_bear_id = DEFAULT_NETWORK_BEARER_MAP_KEY;
    net_bear_type_map_value *net_bear_type = bpf_map_lookup_elem(net_bear_map_ptr, &net_bear_id);
    if (net_bear_type == NULL) {
        return 1;
    }

    struct bpf_sock *sk = ctx->sk;
    net_bear_type_map_value net_bear_mark_type = check_socket_select_net(sk);
    if (socket_check_network_policy(net_bear_mark_type, net_bear_type, value) == 0) {
        if (value->diagAckFlag) {
            return 0;
        }

        // the policy configuration needs to be reconfirmed or the network bearer changes
        if (value->configSetFromFlag) {
            if (socket_ringbuf_event_submit(uid) != 0) {
                value->diagAckFlag = 1;
            }
        }
        value->netIfIndex = *net_bear_type;
        bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
        return 0;
    }

    value->netIfIndex = *net_bear_type;
    bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
    return 1;
}


SEC("cgroup_addr/connect6")
static int inet_check_connect6(struct bpf_sock_addr *ctx)
{
    void *map_ptr = &app_uid_access_policy_map;
    __u64 uid_gid = bpf_get_current_uid_gid();
    __u32 uid = (__u32)(uid_gid & 0x00000000FFFFFFFF);
    if (bpf_get_netns_cookie(ctx) != bpf_get_netns_cookie(NULL)) {
        uid = check_broker_policy(uid);
    }

    uid_access_policy_value *value = bpf_map_lookup_elem(map_ptr, &uid);
    // value == NULL means that the process attached to this uid is not a hap process which has a default configuration
    if (value == NULL) {
        return 1;
    }

    void *net_bear_map_ptr = &net_bear_type_map;
    net_bear_id_key net_bear_id = DEFAULT_NETWORK_BEARER_MAP_KEY;
    net_bear_type_map_value *net_bear_type = bpf_map_lookup_elem(net_bear_map_ptr, &net_bear_id);
    if (net_bear_type == NULL) {
        return 1;
    }

    struct bpf_sock *sk = ctx->sk;
    net_bear_type_map_value net_bear_mark_type = check_socket_select_net(sk);
    if (socket_check_network_policy(net_bear_mark_type, net_bear_type, value) == 0) {
        if (value->diagAckFlag) {
            return 0;
        }

        // the policy configuration needs to be reconfirmed or the network bearer changes
        if (value->configSetFromFlag) {
            if (socket_ringbuf_event_submit(uid) != 0) {
                value->diagAckFlag = 1;
            }
        }
        value->netIfIndex = *net_bear_type;
        bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
        return 0;
    }

    value->netIfIndex = *net_bear_type;
    bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
    return 1;
}

SEC("cgroup_addr/sendmsg4")
static int inet_check_sendmsg4(struct bpf_sock_addr *ctx)
{
    void *map_ptr = &app_uid_access_policy_map;
    __u64 uid_gid = bpf_get_current_uid_gid();
    __u32 uid = (__u32)(uid_gid & 0x00000000FFFFFFFF);
    if (bpf_get_netns_cookie(ctx) != bpf_get_netns_cookie(NULL)) {
        uid = check_broker_policy(uid);
    }

    uid_access_policy_value *value = bpf_map_lookup_elem(map_ptr, &uid);
    // value == NULL means that the process attached to this uid is not a hap process which has a default configuration
    if (value == NULL) {
        return 1;
    }

    void *net_bear_map_ptr = &net_bear_type_map;
    net_bear_id_key net_bear_id = DEFAULT_NETWORK_BEARER_MAP_KEY;
    net_bear_type_map_value *net_bear_type = bpf_map_lookup_elem(net_bear_map_ptr, &net_bear_id);
    if (net_bear_type == NULL) {
        return 1;
    }

    struct bpf_sock *sk = ctx->sk;
    net_bear_type_map_value net_bear_mark_type = check_socket_select_net(sk);
    if (socket_check_network_policy(net_bear_mark_type, net_bear_type, value) == 0) {
        if (value->diagAckFlag) {
            return 0;
        }

        // the policy configuration needs to be reconfirmed or the network bearer changes
        if (value->configSetFromFlag) {
            if (socket_ringbuf_event_submit(uid) != 0) {
                value->diagAckFlag = 1;
            }
        }
        value->netIfIndex = *net_bear_type;
        bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
        return 0;
    }

    value->netIfIndex = *net_bear_type;
    bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
    return 1;
}

SEC("cgroup_addr/sendmsg6")
static int inet_check_sendmsg6(struct bpf_sock_addr *ctx)
{
    void *map_ptr = &app_uid_access_policy_map;
    __u64 uid_gid = bpf_get_current_uid_gid();
    __u32 uid = (__u32)(uid_gid & 0x00000000FFFFFFFF);
    if (bpf_get_netns_cookie(ctx) != bpf_get_netns_cookie(NULL)) {
        uid = check_broker_policy(uid);
    }

    uid_access_policy_value *value = bpf_map_lookup_elem(map_ptr, &uid);
    // value == NULL means that the process attached to this uid is not a hap process which has a default configuration
    if (value == NULL) {
        return 1;
    }

    void *net_bear_map_ptr = &net_bear_type_map;
    net_bear_id_key net_bear_id = DEFAULT_NETWORK_BEARER_MAP_KEY;
    net_bear_type_map_value *net_bear_type = bpf_map_lookup_elem(net_bear_map_ptr, &net_bear_id);
    if (net_bear_type == NULL) {
        return 1;
    }

    struct bpf_sock *sk = ctx->sk;
    net_bear_type_map_value net_bear_mark_type = check_socket_select_net(sk);
    if (socket_check_network_policy(net_bear_mark_type, net_bear_type, value) == 0) {
        if (value->diagAckFlag) {
            return 0;
        }

        // the policy configuration needs to be reconfirmed or the network bearer changes
        if (value->configSetFromFlag) {
            if (socket_ringbuf_event_submit(uid) != 0) {
                value->diagAckFlag = 1;
            }
        }
        value->netIfIndex = *net_bear_type;
        bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
        return 0;
    }

    value->netIfIndex = *net_bear_type;
    bpf_map_update_elem(map_ptr, &uid, value, BPF_NOEXIST);
    return 1;
}

// network watermark begin
// The watermark is a product specific feature: it is compiled in only when
// FEATURE_NETWORK_WATERMARK_ENABLE is set, otherwise no map / program is created at all.
#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
// protocol constants used by watermark, the header lengths in bpf_def.h are for traffic statistics
static const uint32_t WATERMARK_MAP_KEY = 0;
static const uint32_t WATERMARK_MAP_MAX_ENTRIES = 1;
// keep in sync with NetManagerStandard::NETWORK_WATER_MARK_MAX in net_manager_constants.h, this bpf
// C file cannot include the C++ header
static const uint32_t WATERMARK_VALUE_MAX = 7;
static const uint32_t WATERMARK_ETH_HLEN = 14;
static const uint32_t WATERMARK_ETH_TYPE_OFFSET = 12;
static const uint32_t WATERMARK_VLAN_TAG_LEN = 4;
static const uint32_t WATERMARK_VLAN_ETH_TYPE_OFFSET = 2;
static const uint32_t WATERMARK_ETH_P_IP = 0x0800;
static const uint32_t WATERMARK_ETH_P_IPV6 = 0x86DD;
static const uint32_t WATERMARK_ETH_P_8021Q = 0x8100;
static const uint32_t WATERMARK_ETH_P_8021AD = 0x88A8;
static const uint32_t WATERMARK_ETH_P_QINQ = 0x9100;
static const uint32_t WATERMARK_IPPROTO_HOPOPTS = 0;
static const uint32_t WATERMARK_IPPROTO_TCP = 6;
static const uint32_t WATERMARK_IPPROTO_ROUTING = 43;
static const uint32_t WATERMARK_IPPROTO_DSTOPTS = 60;
static const uint32_t WATERMARK_IPV4_HDR_MIN = 20;
static const uint32_t WATERMARK_IPV4_VERSION = 4;
static const uint32_t WATERMARK_IPV4_VERSION_SHIFT = 4;
static const uint32_t WATERMARK_IPV4_IHL_MASK = 0x0F;
static const uint32_t WATERMARK_IPV4_IHL_WORD_SHIFT = 2;
static const uint32_t WATERMARK_IPV4_FRAG_OFFSET_POS = 6;
static const uint32_t WATERMARK_IPV4_PROTOCOL_POS = 9;
static const uint32_t WATERMARK_IPV6_HDR_LEN = 40;
static const uint32_t WATERMARK_IPV6_NEXT_HDR_POS = 6;
static const uint32_t WATERMARK_IPV6_VERSION = 6;
static const uint32_t WATERMARK_IPV6_VERSION_SHIFT = 4;
static const uint32_t WATERMARK_EXT_HDR_LEN_POS = 1;
static const uint32_t WATERMARK_EXT_HDR_UNIT = 8;
static const uint32_t WATERMARK_TCP_HDR_MIN = 20;
static const uint32_t WATERMARK_TCP_WORD_OFFSET = 12;
static const uint32_t WATERMARK_TCP_CSUM_OFFSET = 16;
// bpf_skb_load_bytes copies raw bytes and the bpf target is little endian, so the u16 loaded
// from tcp byte 12/13 keeps byte12 in bit[7:0] and byte13 in bit[15:8]. byte12 is
// (data offset 4 bit | reserved 3 bit | ns 1 bit), so the reserved 3 bits are bit[3:1].
static const uint32_t WATERMARK_RESERVED_SHIFT = 1;
static const uint16_t WATERMARK_RESERVED_MASK = 0x000E;
// ipv4 byte6 keeps (reserved | df | mf) in bit[7:5] and the offset high 5 bit in bit[4:0],
// byte7 keeps the offset low 8 bit in bit[15:8], so only these bits form the fragment offset
static const uint16_t WATERMARK_IPV4_FRAG_OFFSET_MASK = 0xFF1F;
static const int32_t WATERMARK_TC_ACT_OK = 0;
// only used when even the rollback store fails: the packet would leave with new reserved bits but
// the old checksum, so it is dropped here instead of being sent with an inconsistent header.
// 2 is TC_ACT_SHOT of linux/pkt_cls.h, pinned locally because that header is not part of this
// build; it is a kernel ABI value, not a value this file may change.
static const int32_t WATERMARK_TC_ACT_SHOT = 2;
static const int32_t WATERMARK_MAX_EXT_HDRS = 4;
static const int32_t WATERMARK_MAX_VLAN_TAGS = 2;

static inline __u16 watermark_htons(__u16 value)
{
    return (__u16)(((value & 0xFF) << 8) | ((value >> 8) & 0xFF));
}

bpf_map_def SEC("maps") watermark_map = {
    .type = BPF_MAP_TYPE_PERCPU_ARRAY,
    .key_size = sizeof(__u32),
    .value_size = sizeof(__u32),
    .max_entries = WATERMARK_MAP_MAX_ENTRIES,
    .map_flags = 0,
    .inner_map_idx = 0,
    .numa_node = 0,
};

// Reads the initial ether type and skips 802.1Q / 802.1ad / qinq tags, returning the L3 offset.
static int watermark_vlan_l3_offset(struct __sk_buff *skb, __u16 *eth_type, __u32 *l3_offset)
{
    if (bpf_skb_load_bytes(skb, WATERMARK_ETH_TYPE_OFFSET, eth_type, sizeof(*eth_type)) < 0) {
        return -1;
    }

    *l3_offset = WATERMARK_ETH_HLEN;
#pragma unroll
    for (int i = 0; i < WATERMARK_MAX_VLAN_TAGS; i++) {
        if (*eth_type != watermark_htons(WATERMARK_ETH_P_8021Q) &&
            *eth_type != watermark_htons(WATERMARK_ETH_P_8021AD) &&
            *eth_type != watermark_htons(WATERMARK_ETH_P_QINQ)) {
            break;
        }
        if (bpf_skb_load_bytes(skb, *l3_offset + WATERMARK_VLAN_ETH_TYPE_OFFSET, eth_type, sizeof(*eth_type)) < 0) {
            return -1;
        }
        *l3_offset += WATERMARK_VLAN_TAG_LEN;
    }
    return 0;
}

static int watermark_ipv4_l4_offset(struct __sk_buff *skb, __u32 l3_offset, __u32 *l4_offset)
{
    __u8 ver_ihl = 0;
    __u8 protocol = 0;
    __u16 frag_off = 0;
    if (bpf_skb_load_bytes(skb, l3_offset, &ver_ihl, sizeof(ver_ihl)) < 0 ||
        bpf_skb_load_bytes(skb, l3_offset + WATERMARK_IPV4_FRAG_OFFSET_POS, &frag_off, sizeof(frag_off)) < 0 ||
        bpf_skb_load_bytes(skb, l3_offset + WATERMARK_IPV4_PROTOCOL_POS, &protocol, sizeof(protocol)) < 0) {
        return -1;
    }
    // fragmented packets after the first fragment do not carry a TCP header
    if ((ver_ihl >> WATERMARK_IPV4_VERSION_SHIFT) != WATERMARK_IPV4_VERSION || protocol != WATERMARK_IPPROTO_TCP ||
        (frag_off & WATERMARK_IPV4_FRAG_OFFSET_MASK) != 0) {
        return -1;
    }
    __u32 offset = l3_offset + ((((__u32)ver_ihl) & WATERMARK_IPV4_IHL_MASK) << WATERMARK_IPV4_IHL_WORD_SHIFT);
    if (offset < l3_offset + WATERMARK_IPV4_HDR_MIN) {
        return -1;
    }
    *l4_offset = offset;
    return 0;
}

static int watermark_ipv6_l4_offset(struct __sk_buff *skb, __u32 l3_offset, __u32 *l4_offset)
{
    __u8 version = 0;
    __u8 next_header = 0;
    if (bpf_skb_load_bytes(skb, l3_offset, &version, sizeof(version)) < 0) {
        return -1;
    }
    // the version nibble must be 6, otherwise this is not a real IPv6 header. This guards against
    // L3 interfaces (tun/ppp/rmnet) that have no ethernet header: the ether type read at offset 12
    // may coincidentally match 0x86DD from inside the payload, and without this check arbitrary
    // bytes would be parsed as a TCP header and rewritten. Checked before reading next_header so an
    // invalid packet is rejected with a single header load.
    if ((version >> WATERMARK_IPV6_VERSION_SHIFT) != WATERMARK_IPV6_VERSION) {
        return -1;
    }
    if (bpf_skb_load_bytes(skb, l3_offset + WATERMARK_IPV6_NEXT_HDR_POS, &next_header, sizeof(next_header)) < 0) {
        return -1;
    }
    __u32 offset = l3_offset + WATERMARK_IPV6_HDR_LEN;
#pragma unroll
    for (int i = 0; i < WATERMARK_MAX_EXT_HDRS; i++) {
        if (next_header == WATERMARK_IPPROTO_TCP) {
            break;
        }
        // fragment / AH / ESP: no stable TCP header position, skip
        if (next_header != WATERMARK_IPPROTO_HOPOPTS && next_header != WATERMARK_IPPROTO_ROUTING &&
            next_header != WATERMARK_IPPROTO_DSTOPTS) {
            return -1;
        }
        // HOPOPTS / ROUTING / DSTOPTS: length = (hdr_ext_len + 1) * 8
        __u8 ext_next = 0;
        __u8 ext_len = 0;
        if (bpf_skb_load_bytes(skb, offset, &ext_next, sizeof(ext_next)) < 0 ||
            bpf_skb_load_bytes(skb, offset + WATERMARK_EXT_HDR_LEN_POS, &ext_len, sizeof(ext_len)) < 0) {
            return -1;
        }
        offset += (((__u32)ext_len) + 1) * WATERMARK_EXT_HDR_UNIT;
        next_header = ext_next;
    }
    if (next_header != WATERMARK_IPPROTO_TCP) {
        return -1;
    }
    *l4_offset = offset;
    return 0;
}

static int watermark_l4_offset(struct __sk_buff *skb, __u32 *l4_offset)
{
    __u16 eth_type = 0;
    __u32 l3_offset = WATERMARK_ETH_HLEN;
    if (watermark_vlan_l3_offset(skb, &eth_type, &l3_offset) != 0) {
        return -1;
    }

    __u32 offset = 0;
    int ret = -1;
    if (eth_type == watermark_htons(WATERMARK_ETH_P_IP)) {
        ret = watermark_ipv4_l4_offset(skb, l3_offset, &offset);
    } else if (eth_type == watermark_htons(WATERMARK_ETH_P_IPV6)) {
        ret = watermark_ipv6_l4_offset(skb, l3_offset, &offset);
    }
    if (ret != 0 || skb->len < offset + WATERMARK_TCP_HDR_MIN) {
        return -1;
    }
    *l4_offset = offset;
    return 0;
}

// The program is attached to the egress of every L2 interface. Two behaviours are intentional and
// must be kept in mind:
// 1. L3 (no ethernet header) interfaces such as tun/ppp/rmnet are not supported: AttachAllInterfaces
//    skips them by the ARPHRD_ETHER check on /sys/class/net/<if>/type (fail-open when the type is not
//    readable), and the IPv4/IPv6 version nibble check is the second line of defence for any interface
//    that is still attached: the ether type read at offset 12 lands inside the IP payload and may
//    coincidentally match a valid ether type. Their traffic is passed through without any marking;
//    for a VPN this is the desired result, the inner TCP header is encrypted before it leaves the
//    device.
// 2. tc egress also sees forwarded packets, so packets of devices behind a hotspot / tethering are
//    stamped with this device's mark. The watermark protocol carries one mark per device, the
//    forwarding case is out of the current scope and is documented as such.
SEC("classifier/watermark_egress")
int watermark_egress(struct __sk_buff *skb)
{
    __u32 key = WATERMARK_MAP_KEY;
    __u32 *mark = bpf_map_lookup_elem(&watermark_map, &key);
    if (mark == NULL || *mark > WATERMARK_VALUE_MAX) {
        return WATERMARK_TC_ACT_OK;
    }

    __u32 l4_offset = 0;
    if (watermark_l4_offset(skb, &l4_offset) != 0) {
        return WATERMARK_TC_ACT_OK;
    }

    __u16 old_word = 0;
    if (bpf_skb_load_bytes(skb, l4_offset + WATERMARK_TCP_WORD_OFFSET, &old_word, sizeof(old_word)) < 0) {
        return WATERMARK_TC_ACT_OK;
    }
    // old_word / new_word stay in the raw byte domain of the packet, which is also what
    // bpf_l4_csum_replace expects, so do not convert them with watermark_htons here
    // *mark is already bounded by WATERMARK_VALUE_MAX, so it maps directly onto the reserved bits
    __u16 new_word = (__u16)((old_word & ~WATERMARK_RESERVED_MASK) |
        ((__u16)(*mark) << WATERMARK_RESERVED_SHIFT));
    if (new_word == old_word) {
        return WATERMARK_TC_ACT_OK;
    }

    // write the reserved bits first, then update the checksum. If the checksum update fails, roll
    // the header back so the packet never leaves with a checksum that does not match its content.
    if (bpf_skb_store_bytes(skb, l4_offset + WATERMARK_TCP_WORD_OFFSET, &new_word, sizeof(new_word), 0) < 0) {
        return WATERMARK_TC_ACT_OK;
    }
    // reserved bits are covered by the TCP checksum, keep it consistent
    if (bpf_l4_csum_replace(skb, l4_offset + WATERMARK_TCP_CSUM_OFFSET, old_word, new_word, sizeof(new_word)) < 0) {
        if (bpf_skb_store_bytes(skb, l4_offset + WATERMARK_TCP_WORD_OFFSET, &old_word, sizeof(old_word), 0) < 0) {
            // the rollback failed as well: never emit a half modified header (new reserved bits
            // with the old checksum), the receiver would drop it as corrupt anyway
            return WATERMARK_TC_ACT_SHOT;
        }
        return WATERMARK_TC_ACT_OK;
    }
    return WATERMARK_TC_ACT_OK;
}
#endif // FEATURE_NETWORK_WATERMARK_ENABLE
// network watermark end

char g_license[] SEC("license") = "GPL";
