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

#include <gtest/gtest.h>

#include <linux/bpf.h>

#include <algorithm>
#include <cstdint>
#include <vector>

extern "C" {
void WmTestSetSkbLoadBytes(long (*fn)(const void *, __u32, void *, __u32));
void WmTestSetMapLookupElem(void *(*fn)(void *, const void *));
void WmTestSetL4CsumReplace(long (*fn)(struct __sk_buff *, __u32, __u64, __u64, __u64));
void WmTestSetSkbStoreBytes(long (*fn)(struct __sk_buff *, __u32, const void *, __u32, __u64));
int WmTestL4Offset(struct __sk_buff *skb, __u32 *l4Offset);
// watermark_egress is the BPF program name used by SEC("classifier/watermark_egress"),
// so keep the symbol while exposing it under a CamelCase declaration to the test.
int WatermarkEgress(struct __sk_buff *skb) asm("watermark_egress");
}

using namespace testing::ext;

namespace {
// Ether types
constexpr uint16_t ETH_TYPE_IP = 0x0800;
constexpr uint16_t ETH_TYPE_IPV6 = 0x86DD;
constexpr uint16_t ETH_TYPE_ARP = 0x0806;
constexpr uint16_t ETH_TYPE_8021Q = 0x8100;
constexpr uint16_t ETH_TYPE_8021AD = 0x88A8;
constexpr uint16_t ETH_TYPE_QINQ = 0x9100;

// IP protocol numbers
constexpr uint8_t IP_PROTO_TCP = 6;
constexpr uint8_t IP_PROTO_UDP = 17;
constexpr uint8_t IP_PROTO_HOPOPTS = 0;
constexpr uint8_t IP_PROTO_ROUTING = 43;
constexpr uint8_t IP_PROTO_FRAGMENT = 44;
constexpr uint8_t IP_PROTO_DSTOPTS = 60;

// Header geometry
constexpr uint32_t ETH_ADDR_LEN = 12;
constexpr uint32_t ETH_HLEN = 14;
constexpr uint32_t VLAN_TAG_LEN = 4;
constexpr uint32_t IPV4_HDR_MIN = 20;
constexpr uint32_t IPV4_MAX_HDR_LEN = 60;
constexpr uint32_t IPV4_ADDR_LEN = 8;
constexpr uint32_t IPV6_HDR_LEN = 40;
constexpr uint32_t IPV6_FIRST_WORD_LEN = 6;
constexpr uint32_t IPV6_PREFIX_WITH_NEXT_HDR = 7;
// IPv6 byte 0 carries version(4bit)=6 in the high nibble, the classifier rejects any other value
constexpr uint8_t IPV6_VERSION_BYTE = 0x60;
constexpr uint32_t EXT_HDR_UNIT = 8;
constexpr uint32_t EXT_HDR_HEADER_LEN = 2;
constexpr uint8_t EXT_HDR_LEN_ONE = 1;
constexpr uint32_t TCP_HDR_MIN = 20;
constexpr uint32_t TCP_WORD_OFFSET = 12;
constexpr uint32_t TCP_CSUM_OFFSET = 16;
constexpr uint32_t TCP_SEQ_ACK_LEN = 8;
constexpr uint32_t TCP_TAIL_LEN = 6;
constexpr uint32_t BYTES_PER_WORD = 4;
constexpr uint32_t BYTE_BITS = 8;
constexpr uint16_t BYTE_MASK = 0xFF;

// IPv4 header fields
constexpr uint8_t IPV4_VERSION = 4;
constexpr uint8_t IPV4_VERSION_SHIFT = 4;
constexpr uint8_t IPV4_IHL_MASK = 0x0F;
constexpr uint8_t IPV4_BASE_IHL = 5;
constexpr uint8_t IPV4_MAX_IHL = 15;
constexpr uint8_t IPV4_BAD_VERSION = 6;
constexpr uint8_t IPV4_TTL = 64;
constexpr uint16_t IPV4_DF_FLAGS = 0x4000;
constexpr uint16_t IPV4_MF_FLAGS = 0x2000;
constexpr uint16_t IPV4_FRAGMENT_OFFSET = 0x0001;

// Packet payload constants
constexpr uint16_t TCP_SRC_PORT = 12345;
constexpr uint16_t TCP_DST_PORT = 80;
constexpr uint8_t TCP_ACK_FLAG = 0x10;
constexpr uint8_t TCP_RESERVED_BYTE = 0x50;
constexpr uint8_t TCP_RESERVED_BYTE_MARK_3 = 0x56;
constexpr uint8_t TCP_RESERVED_BYTE_MARK_7 = 0x5E;
constexpr __u64 TCP_WORD_PLAIN = 0x1050;
constexpr __u64 TCP_WORD_MARK_3 = 0x1056;
constexpr __u64 TCP_WORD_MARK_7 = 0x105E;
constexpr uint32_t ARP_PAYLOAD_LEN = 40;
constexpr uint32_t MAX_VLAN_TAGS = 2;
constexpr uint32_t MAX_EXT_HDRS = 4;

// Watermark map values
constexpr __u32 MARK_DISABLED = 8;
constexpr __u32 MARK_CLEAR = 0;
constexpr __u32 MARK_TEST = 3;
constexpr __u32 MARK_VLAN = 7;
constexpr __u32 MARK_OUT_OF_RANGE = 100;

// bpf_skb_load_bytes call sequence inside watermark_egress for a plain IPv4/TCP packet:
// ether type, then ver/ihl, fragment offset and protocol, then the TCP reserved word.
constexpr int32_t TCP_WORD_LOAD_STEP = 5;
// WatermarkL4Offset reads the ether type first, then the IP header fields.
constexpr int32_t IPV4_VERSION_LOAD_STEP = 2;
constexpr int32_t IPV6_VERSION_LOAD_STEP = 2;
constexpr int32_t IPV6_NEXT_HDR_LOAD_STEP = 3;
// Number of bpf_skb_load_bytes calls each parse path performs: the ether type alone for a packet that
// is neither IPv4 nor IPv6, the ether type plus the three IPv4 header fields, and the ether type plus
// the IPv6 version, next header and first extension header field.
constexpr int32_t ETH_TYPE_ONLY_LOAD_CALLS = 1;
constexpr int32_t IPV4_L4_OFFSET_LOAD_CALLS = 4;
constexpr int32_t IPV6_EXT_HDR_LOAD_CALLS = 4;
// VLAN adds one inner ether type read on top of the ether type itself.
constexpr int32_t VLAN_ETH_TYPE_LOAD_CALLS = 2;
// watermark_l4_offset returns -1 on parse failure. watermark_egress returns TC_ACT_OK both when it
// stamps a packet and when it skips one; use a constant instead of a magic number in assertions.
constexpr int32_t K_PARSE_FAILED = -1;
constexpr int32_t K_TC_ACT_OK = 0;
constexpr int32_t K_TC_ACT_SHOT = 2;

std::vector<uint8_t> g_packet;
__u32 g_mark = MARK_DISABLED;
bool g_markNull = false;
int32_t g_loadCalls = 0;
int32_t g_failLoadAt = 0;
int32_t g_csumCalls = 0;
__u64 g_csumFrom = 0;
__u64 g_csumTo = 0;
__u32 g_csumOffset = 0;
long g_csumRet = 0;
int32_t g_storeCalls = 0;
__u32 g_storeOffset = 0;
__u16 g_storeWord = 0;
long g_storeRet = 0;
// optional per-call results; an empty sequence falls back to g_storeRet
std::vector<long> g_storeRetSeq;
size_t g_storeRetIndex = 0;

long MockLoadBytes(const void *skb, __u32 offset, void *to, __u32 len)
{
    (void)skb;
    ++g_loadCalls;
    if (g_failLoadAt > 0 && g_loadCalls == g_failLoadAt) {
        return -1;
    }
    if (static_cast<size_t>(offset) + len > g_packet.size()) {
        return -1;
    }
    const uint8_t *src = g_packet.data() + offset;
    std::copy_n(src, len, static_cast<uint8_t *>(to));
    return 0;
}

void *MockLookupElem(void *map, const void *key)
{
    (void)map;
    (void)key;
    return g_markNull ? nullptr : static_cast<void *>(&g_mark);
}

long MockCsumReplace(struct __sk_buff *skb, __u32 offset, __u64 from, __u64 to, __u64 flags)
{
    (void)skb;
    (void)flags;
    ++g_csumCalls;
    g_csumFrom = from;
    g_csumTo = to;
    g_csumOffset = offset;
    return g_csumRet;
}

long MockStoreBytes(struct __sk_buff *skb, __u32 offset, const void *from, __u32 len, __u64 flags)
{
    (void)skb;
    (void)flags;
    ++g_storeCalls;
    g_storeOffset = offset;
    long ret = g_storeRet;
    if (g_storeRetIndex < g_storeRetSeq.size()) {
        ret = g_storeRetSeq[g_storeRetIndex];
    }
    ++g_storeRetIndex;
    if (ret == 0) {
        // Mirror the kernel bpf_skb_store_bytes bounds check: an out-of-range offset must fail the
        // case instead of writing past the mock packet buffer.
        if (static_cast<size_t>(offset) + len > g_packet.size()) {
            return -1;
        }
        // Only a write the mock actually accepted may update the observed word, otherwise a failed
        // or out-of-range store would still look like it landed.
        if (len == sizeof(g_storeWord)) {
            g_storeWord = *static_cast<const __u16 *>(from);
        }
        const uint8_t *src = static_cast<const uint8_t *>(from);
        std::copy_n(src, len, g_packet.begin() + offset);
    }
    return ret;
}

void Push16(std::vector<uint8_t> &pkt, uint16_t value)
{
    pkt.push_back(static_cast<uint8_t>(value >> BYTE_BITS));
    pkt.push_back(static_cast<uint8_t>(value & BYTE_MASK));
}

void AppendEthHeader(std::vector<uint8_t> &pkt, uint16_t ethType)
{
    pkt.insert(pkt.end(), ETH_ADDR_LEN, 0);
    Push16(pkt, ethType);
}

void AppendVlanTag(std::vector<uint8_t> &pkt, uint16_t innerType)
{
    Push16(pkt, 0); // TCI
    Push16(pkt, innerType);
}

void AppendIpv4Header(std::vector<uint8_t> &pkt, uint8_t ihl, uint8_t protocol, uint16_t flagsAndOffset)
{
    pkt.push_back(static_cast<uint8_t>((IPV4_VERSION << IPV4_VERSION_SHIFT) | (ihl & IPV4_IHL_MASK)));
    pkt.push_back(0);
    Push16(pkt, 0);
    Push16(pkt, 0);
    Push16(pkt, flagsAndOffset); // byte6/7: flags + fragment offset in network order
    pkt.push_back(IPV4_TTL);
    pkt.push_back(protocol);
    Push16(pkt, 0);
    pkt.insert(pkt.end(), IPV4_ADDR_LEN, 0);
    if (ihl > IPV4_BASE_IHL) {
        pkt.insert(pkt.end(), (ihl - IPV4_BASE_IHL) * BYTES_PER_WORD, 0);
    }
}

void AppendIpv6Header(std::vector<uint8_t> &pkt, uint8_t nextHeader)
{
    const size_t headerStart = pkt.size();
    constexpr uint32_t payloadLen = 0;
    constexpr uint32_t firstWord =
        (static_cast<uint32_t>(IPV6_VERSION_BYTE) << ((BYTES_PER_WORD - 1) * BYTE_BITS)) | payloadLen;
    for (uint32_t i = 0; i < BYTES_PER_WORD; ++i) {
        const uint32_t shift = (BYTES_PER_WORD - i - 1) * BYTE_BITS;
        pkt.push_back(static_cast<uint8_t>((firstWord >> shift) & BYTE_MASK));
    }
    pkt.insert(pkt.end(), IPV6_FIRST_WORD_LEN - BYTES_PER_WORD, 0);
    pkt.push_back(nextHeader);
    pkt.insert(pkt.end(), IPV6_HDR_LEN - IPV6_PREFIX_WITH_NEXT_HDR, 0);
    EXPECT_EQ(pkt.size(), headerStart + IPV6_HDR_LEN);
}

void AppendExtHeader(std::vector<uint8_t> &pkt, uint8_t nextHeader, uint8_t extLen)
{
    pkt.push_back(nextHeader);
    pkt.push_back(extLen);
    pkt.insert(pkt.end(), (extLen + 1) * EXT_HDR_UNIT - EXT_HDR_HEADER_LEN, 0);
}

void AppendTcpHeader(std::vector<uint8_t> &pkt, uint8_t reservedByte)
{
    Push16(pkt, TCP_SRC_PORT);
    Push16(pkt, TCP_DST_PORT);
    pkt.insert(pkt.end(), TCP_SEQ_ACK_LEN, 0);
    pkt.push_back(reservedByte);
    pkt.push_back(TCP_ACK_FLAG);
    pkt.insert(pkt.end(), TCP_TAIL_LEN, 0);
}

std::vector<uint8_t> MakeIpv4TcpPacket(uint8_t reservedByte)
{
    std::vector<uint8_t> pkt;
    AppendEthHeader(pkt, ETH_TYPE_IP);
    AppendIpv4Header(pkt, IPV4_BASE_IHL, IP_PROTO_TCP, 0);
    AppendTcpHeader(pkt, reservedByte);
    return pkt;
}

class WatermarkNetsysTest : public testing::Test {
protected:
    void SetUp() override
    {
        g_packet.clear();
        g_mark = MARK_DISABLED;
        g_markNull = false;
        g_loadCalls = 0;
        g_failLoadAt = 0;
        g_csumCalls = 0;
        g_csumFrom = 0;
        g_csumTo = 0;
        g_csumOffset = 0;
        g_csumRet = 0;
        g_storeCalls = 0;
        g_storeOffset = 0;
        g_storeWord = 0;
        g_storeRet = 0;
        g_storeRetSeq.clear();
        g_storeRetIndex = 0;
        WmTestSetSkbLoadBytes(MockLoadBytes);
        WmTestSetMapLookupElem(MockLookupElem);
        WmTestSetL4CsumReplace(MockCsumReplace);
        WmTestSetSkbStoreBytes(MockStoreBytes);
    }

    int32_t RunL4Offset(__u32 &offset)
    {
        __sk_buff skb = {};
        skb.len = g_packet.size();
        offset = 0;
        return WmTestL4Offset(&skb, &offset);
    }

    int32_t RunEgress()
    {
        __sk_buff skb = {};
        skb.len = g_packet.size();
        return WatermarkEgress(&skb);
    }
};

HWTEST_F(WatermarkNetsysTest, LoadEthTypeFailTest001, TestSize.Level1)
{
    g_failLoadAt = 1;
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
    EXPECT_EQ(offset, 0u);
    EXPECT_EQ(g_loadCalls, ETH_TYPE_ONLY_LOAD_CALLS);
}

HWTEST_F(WatermarkNetsysTest, Ipv4TcpTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), 0);
    EXPECT_EQ(offset, ETH_HLEN + IPV4_HDR_MIN);
    // ether type, ver/ihl, fragment offset and protocol: a plain IPv4/TCP packet skips nothing else
    EXPECT_EQ(g_loadCalls, IPV4_L4_OFFSET_LOAD_CALLS);
}

HWTEST_F(WatermarkNetsysTest, SingleVlanTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_8021Q);
    AppendVlanTag(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_BASE_IHL, IP_PROTO_TCP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), 0);
    EXPECT_EQ(offset, ETH_HLEN + VLAN_TAG_LEN + IPV4_HDR_MIN);
}

HWTEST_F(WatermarkNetsysTest, DoubleVlanTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_8021AD);
    AppendVlanTag(g_packet, ETH_TYPE_QINQ);
    AppendVlanTag(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_BASE_IHL, IP_PROTO_TCP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), 0);
    EXPECT_EQ(offset, ETH_HLEN + MAX_VLAN_TAGS * VLAN_TAG_LEN + IPV4_HDR_MIN);
}

HWTEST_F(WatermarkNetsysTest, TripleVlanRejectedTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_8021Q);
    AppendVlanTag(g_packet, ETH_TYPE_8021Q);
    AppendVlanTag(g_packet, ETH_TYPE_8021Q);
    AppendVlanTag(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_BASE_IHL, IP_PROTO_TCP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
}

HWTEST_F(WatermarkNetsysTest, VlanInnerLoadFailTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_8021Q);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
    EXPECT_EQ(offset, 0u);
    EXPECT_EQ(g_loadCalls, VLAN_ETH_TYPE_LOAD_CALLS);
}

HWTEST_F(WatermarkNetsysTest, Ipv4BadVersionTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    g_packet[ETH_HLEN] = static_cast<uint8_t>((IPV4_BAD_VERSION << IPV4_VERSION_SHIFT) | IPV4_BASE_IHL);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
    EXPECT_EQ(offset, 0u);
    EXPECT_EQ(g_loadCalls, IPV4_L4_OFFSET_LOAD_CALLS);
}

HWTEST_F(WatermarkNetsysTest, Ipv4NonTcpTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_BASE_IHL, IP_PROTO_UDP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
}

HWTEST_F(WatermarkNetsysTest, Ipv4FragmentTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_BASE_IHL, IP_PROTO_TCP, IPV4_FRAGMENT_OFFSET);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
}

HWTEST_F(WatermarkNetsysTest, Ipv4DfAllowedTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_BASE_IHL, IP_PROTO_TCP, IPV4_DF_FLAGS);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), 0);
    EXPECT_EQ(offset, ETH_HLEN + IPV4_HDR_MIN);
}

HWTEST_F(WatermarkNetsysTest, Ipv4FirstFragmentMfTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_BASE_IHL, IP_PROTO_TCP, IPV4_MF_FLAGS);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), 0);
    EXPECT_EQ(offset, ETH_HLEN + IPV4_HDR_MIN);
}

HWTEST_F(WatermarkNetsysTest, Ipv4IhlTooSmallTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, 0, IP_PROTO_TCP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
}

HWTEST_F(WatermarkNetsysTest, Ipv4IhlMaxTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_MAX_IHL, IP_PROTO_TCP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), 0);
    EXPECT_EQ(offset, ETH_HLEN + IPV4_MAX_HDR_LEN);
}

HWTEST_F(WatermarkNetsysTest, ShortPacketTcpHeaderTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_BASE_IHL, IP_PROTO_TCP, 0);
    g_packet.insert(g_packet.end(), TCP_HDR_MIN - 1, 0);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
}

HWTEST_F(WatermarkNetsysTest, Ipv6TcpTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IPV6);
    AppendIpv6Header(g_packet, IP_PROTO_TCP);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), 0);
    EXPECT_EQ(offset, ETH_HLEN + IPV6_HDR_LEN);
}

HWTEST_F(WatermarkNetsysTest, Ipv6BadVersionTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IPV6);
    AppendIpv6Header(g_packet, IP_PROTO_TCP);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    constexpr uint8_t badVersions[] = {0x00, 0x40, 0x70};
    for (uint8_t badVersion : badVersions) {
        g_packet[ETH_HLEN] = badVersion;
        g_loadCalls = 0;
        __u32 offset = 0;
        EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
        EXPECT_EQ(offset, 0u);
        // the version is rejected before next_header is read, so only eth type + version are loaded
        EXPECT_EQ(g_loadCalls, IPV6_VERSION_LOAD_STEP);
    }
}

HWTEST_F(WatermarkNetsysTest, Ipv6HopoptsTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IPV6);
    AppendIpv6Header(g_packet, IP_PROTO_HOPOPTS);
    AppendExtHeader(g_packet, IP_PROTO_TCP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), 0);
    EXPECT_EQ(offset, ETH_HLEN + IPV6_HDR_LEN + EXT_HDR_UNIT);
}

HWTEST_F(WatermarkNetsysTest, Ipv6TwoExtHeadersTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IPV6);
    AppendIpv6Header(g_packet, IP_PROTO_ROUTING);
    AppendExtHeader(g_packet, IP_PROTO_DSTOPTS, EXT_HDR_LEN_ONE);
    AppendExtHeader(g_packet, IP_PROTO_TCP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), 0);
    EXPECT_EQ(offset, ETH_HLEN + IPV6_HDR_LEN + (EXT_HDR_LEN_ONE + 1) * EXT_HDR_UNIT + EXT_HDR_UNIT);
}

HWTEST_F(WatermarkNetsysTest, Ipv6FourExtHeadersTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IPV6);
    AppendIpv6Header(g_packet, IP_PROTO_HOPOPTS);
    for (uint32_t i = 0; i < MAX_EXT_HDRS - 1; ++i) {
        AppendExtHeader(g_packet, IP_PROTO_HOPOPTS, 0);
    }
    AppendExtHeader(g_packet, IP_PROTO_TCP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), 0);
    EXPECT_EQ(offset, ETH_HLEN + IPV6_HDR_LEN + MAX_EXT_HDRS * EXT_HDR_UNIT);
}

HWTEST_F(WatermarkNetsysTest, Ipv6FiveExtHeadersTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IPV6);
    AppendIpv6Header(g_packet, IP_PROTO_HOPOPTS);
    for (uint32_t i = 0; i < MAX_EXT_HDRS; ++i) {
        AppendExtHeader(g_packet, IP_PROTO_HOPOPTS, 0);
    }
    AppendExtHeader(g_packet, IP_PROTO_TCP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
}

HWTEST_F(WatermarkNetsysTest, Ipv6FragmentTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IPV6);
    AppendIpv6Header(g_packet, IP_PROTO_FRAGMENT);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
}

HWTEST_F(WatermarkNetsysTest, Ipv6ExtLoadFailTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IPV6);
    AppendIpv6Header(g_packet, IP_PROTO_HOPOPTS);
    AppendExtHeader(g_packet, IP_PROTO_TCP, 0);
    g_failLoadAt = IPV6_EXT_HDR_LOAD_CALLS;
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
    EXPECT_EQ(offset, 0u);
    EXPECT_EQ(g_loadCalls, IPV6_EXT_HDR_LOAD_CALLS);
}

HWTEST_F(WatermarkNetsysTest, ArpPacketTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_ARP);
    g_packet.insert(g_packet.end(), ARP_PAYLOAD_LEN, 0);
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
    EXPECT_EQ(offset, 0u);
    EXPECT_EQ(g_loadCalls, ETH_TYPE_ONLY_LOAD_CALLS);
}

HWTEST_F(WatermarkNetsysTest, EgressMarkNullTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    g_markNull = true;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    EXPECT_EQ(g_csumCalls, 0);
    EXPECT_EQ(g_storeCalls, 0);
}

HWTEST_F(WatermarkNetsysTest, EgressMarkDisabledTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    g_mark = MARK_DISABLED;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    // Disabled mark bypasses the csum and store paths entirely.
    EXPECT_EQ(g_csumCalls, 0);
    EXPECT_EQ(g_storeCalls, 0);
}

HWTEST_F(WatermarkNetsysTest, EgressMarkOutOfRangeTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    g_mark = MARK_OUT_OF_RANGE;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    EXPECT_EQ(g_csumCalls, 0);
    EXPECT_EQ(g_storeCalls, 0);
}

HWTEST_F(WatermarkNetsysTest, EgressNonTcpNoopTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_BASE_IHL, IP_PROTO_UDP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    g_mark = MARK_TEST;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    // Non-TCP packets must leave the csum and store paths untouched.
    EXPECT_EQ(g_csumCalls, 0);
    EXPECT_EQ(g_storeCalls, 0);
}

HWTEST_F(WatermarkNetsysTest, EgressMarkZeroClearReservedTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE_MARK_7);
    g_mark = MARK_CLEAR;
    const __u32 l4 = ETH_HLEN + IPV4_HDR_MIN;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    EXPECT_EQ(g_packet[l4 + TCP_WORD_OFFSET], TCP_RESERVED_BYTE);
    EXPECT_EQ(g_csumCalls, 1);
    EXPECT_EQ(g_csumOffset, l4 + TCP_CSUM_OFFSET);
    EXPECT_EQ(g_csumFrom, TCP_WORD_MARK_7);
    EXPECT_EQ(g_csumTo, TCP_WORD_PLAIN);
    EXPECT_EQ(g_storeCalls, 1);
    EXPECT_EQ(g_storeOffset, l4 + TCP_WORD_OFFSET);
}

HWTEST_F(WatermarkNetsysTest, EgressMarkZeroNoopTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    g_mark = MARK_CLEAR;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    // The old_word already has no watermark bits set, so no mutation path runs.
    EXPECT_EQ(g_csumCalls, 0);
    EXPECT_EQ(g_storeCalls, 0);
}

HWTEST_F(WatermarkNetsysTest, EgressMarkThreeWriteTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    g_mark = MARK_TEST;
    const __u32 l4 = ETH_HLEN + IPV4_HDR_MIN;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    EXPECT_EQ(g_packet[l4 + TCP_WORD_OFFSET], TCP_RESERVED_BYTE_MARK_3);
    EXPECT_EQ(g_packet[l4 + TCP_WORD_OFFSET + 1], TCP_ACK_FLAG);
    EXPECT_EQ(g_csumFrom, TCP_WORD_PLAIN);
    EXPECT_EQ(g_csumTo, TCP_WORD_MARK_3);
    EXPECT_EQ(g_storeOffset, l4 + TCP_WORD_OFFSET);
}

HWTEST_F(WatermarkNetsysTest, EgressOldWordLoadFailTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    g_mark = MARK_TEST;
    g_failLoadAt = TCP_WORD_LOAD_STEP;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    EXPECT_EQ(g_csumCalls, 0);
    EXPECT_EQ(g_storeCalls, 0);
}

HWTEST_F(WatermarkNetsysTest, EgressCsumFailTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    g_mark = MARK_TEST;
    g_csumRet = K_PARSE_FAILED;
    const __u32 l4 = ETH_HLEN + IPV4_HDR_MIN;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    EXPECT_EQ(g_csumCalls, 1);
    // store runs before the checksum now: one write of new_word, then one rollback of old_word
    // when the checksum update fails, so the packet is left unchanged.
    EXPECT_EQ(g_storeCalls, 2);
    EXPECT_EQ(g_storeOffset, l4 + TCP_WORD_OFFSET);
    EXPECT_EQ(g_storeWord, TCP_WORD_PLAIN);
    EXPECT_EQ(g_packet[l4 + TCP_WORD_OFFSET], TCP_RESERVED_BYTE);
    EXPECT_EQ(g_packet[l4 + TCP_WORD_OFFSET + 1], TCP_ACK_FLAG);
}

HWTEST_F(WatermarkNetsysTest, EgressStoreFailTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    const std::vector<uint8_t> originalPacket = g_packet;
    g_mark = MARK_TEST;
    g_storeRet = K_PARSE_FAILED;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    // store runs first now; when it fails the checksum update is never reached, so neither the
    // TCP word nor the checksum field is modified and the packet leaves consistent.
    EXPECT_EQ(g_csumCalls, 0);
    EXPECT_EQ(g_storeCalls, 1);
    EXPECT_EQ(g_packet, originalPacket);
}

HWTEST_F(WatermarkNetsysTest, EgressCsumRollbackFailTest001, TestSize.Level1)
{
    // The first store writes new_word, then the checksum update fails and the rollback store of
    // old_word fails as well. Emitting the packet would leave the new reserved bits under the old
    // checksum, so the program must drop it instead of returning TC_ACT_OK.
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    g_mark = MARK_TEST;
    g_csumRet = K_PARSE_FAILED;
    g_storeRetSeq = {0, K_PARSE_FAILED};
    EXPECT_EQ(RunEgress(), K_TC_ACT_SHOT);
    EXPECT_EQ(g_csumCalls, 1);
    EXPECT_EQ(g_storeCalls, 2);
}

HWTEST_F(WatermarkNetsysTest, EgressMarkSevenVlanTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_8021Q);
    AppendVlanTag(g_packet, ETH_TYPE_IP);
    AppendIpv4Header(g_packet, IPV4_BASE_IHL, IP_PROTO_TCP, 0);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    g_mark = MARK_VLAN;
    const __u32 l4 = ETH_HLEN + VLAN_TAG_LEN + IPV4_HDR_MIN;
    EXPECT_EQ(RunEgress(), K_TC_ACT_OK);
    EXPECT_EQ(g_packet[l4 + TCP_WORD_OFFSET], TCP_RESERVED_BYTE_MARK_7);
    EXPECT_EQ(g_csumTo, TCP_WORD_MARK_7);
}

HWTEST_F(WatermarkNetsysTest, Ipv4HeaderLoadFailTest001, TestSize.Level1)
{
    g_packet = MakeIpv4TcpPacket(TCP_RESERVED_BYTE);
    g_failLoadAt = IPV4_VERSION_LOAD_STEP;
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
    EXPECT_EQ(offset, 0u);
    EXPECT_EQ(g_loadCalls, IPV4_VERSION_LOAD_STEP);
}

HWTEST_F(WatermarkNetsysTest, Ipv6NextHeaderLoadFailTest001, TestSize.Level1)
{
    AppendEthHeader(g_packet, ETH_TYPE_IPV6);
    AppendIpv6Header(g_packet, IP_PROTO_TCP);
    AppendTcpHeader(g_packet, TCP_RESERVED_BYTE);
    g_failLoadAt = IPV6_NEXT_HDR_LOAD_STEP;
    __u32 offset = 0;
    EXPECT_EQ(RunL4Offset(offset), K_PARSE_FAILED);
    EXPECT_EQ(offset, 0u);
    EXPECT_EQ(g_loadCalls, IPV6_NEXT_HDR_LOAD_STEP);
}
} // namespace
