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

// Unit-test only translation unit: includes netsys.c with the C frontend so the
// watermark internals stay testable without changing production visibility.
#include <linux/types.h>

// __wsum is a kernel-internal type that userspace linux/types.h does not provide,
// while the real BPF build environment defines it through the kernel headers.
typedef __u32 __wsum;

// Watermark tests never exercise the netfirewall programs, so skip that section and
// avoid pulling in its extra kernel headers in this test-only translation unit.
#ifdef FEATURE_NET_FIREWALL_ENABLE
#undef FEATURE_NET_FIREWALL_ENABLE
#endif

#include "netsys.c"

void WmTestSetSkbLoadBytes(long (*fn)(const void *, __u32, void *, __u32))
{
    bpf_skb_load_bytes = fn;
}

void WmTestSetMapLookupElem(void *(*fn)(void *, const void *))
{
    bpf_map_lookup_elem = fn;
}

void WmTestSetL4CsumReplace(long (*fn)(struct __sk_buff *, __u32, __u64, __u64, __u64))
{
    bpf_l4_csum_replace = fn;
}

void WmTestSetSkbStoreBytes(long (*fn)(struct __sk_buff *, __u32, const void *, __u32, __u64))
{
    bpf_skb_store_bytes = fn;
}

int WmTestL4Offset(struct __sk_buff *skb, __u32 *l4Offset)
{
    return watermark_l4_offset(skb, l4Offset);
}
