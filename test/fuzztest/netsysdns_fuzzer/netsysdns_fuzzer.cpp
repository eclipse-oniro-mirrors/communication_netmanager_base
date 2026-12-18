/*
 * Copyright (c) 2026 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "netsysdns_fuzzer.h"

#include "common_netsys_fuzzer_utils.h"
#include "netsys_ipc_interface_code.h"

namespace OHOS {
namespace NetsysNative {
namespace NetsysFuzzer {
namespace {
using Code = NetsysInterfaceCode;

void SetResolverConfigCmd(MessageParcel &parcel)
{
    parcel.WriteUint16(GetData<uint16_t>()); // netId
    parcel.WriteUint16(GetData<uint16_t>()); // baseTimeoutMsec
    parcel.WriteUint8(GetData<uint8_t>()); // retryCount
    int32_t serverSize = static_cast<int32_t>(GetData<uint32_t>() % MAX_VECTOR_LEN);
    parcel.WriteInt32(serverSize);
    for (int32_t i = 0; i < serverSize; i++) {
        parcel.WriteString(GetStringFromData()); // servers
    }
    int32_t domainSize = static_cast<int32_t>(GetData<uint32_t>() % MAX_VECTOR_LEN);
    parcel.WriteInt32(domainSize);
    for (int32_t i = 0; i < domainSize; i++) {
        parcel.WriteString(GetStringFromData()); // domains
    }
}

void GetResolverConfigCmd(MessageParcel &parcel)
{
    parcel.WriteUint16(GetData<uint16_t>()); // netId
}

void CreateNetworkCacheCmd(MessageParcel &parcel)
{
    parcel.WriteUint16(GetData<uint16_t>()); // netId
    parcel.WriteBool(GetData<uint32_t>() % CONVERT_NUMBER_TO_BOOL == 0); // isVpnNet
}

void DestroyNetworkCacheCmd(MessageParcel &parcel)
{
    parcel.WriteUint16(GetData<uint16_t>()); // netId
    parcel.WriteBool(GetData<uint32_t>() % CONVERT_NUMBER_TO_BOOL == 0); // isVpnNet
}

void FlushDnsCacheCmd(MessageParcel &parcel)
{
    parcel.WriteUint16(GetData<uint16_t>()); // netId
}

void GetAddrInfoCmd(MessageParcel &parcel)
{
    parcel.WriteString(GetStringFromData()); // hostName
    parcel.WriteString(GetStringFromData()); // serverName
    AddrInfo hints = {};
    hints.aiFlags = GetData<uint32_t>();
    hints.aiFamily = GetData<uint32_t>();
    hints.aiSockType = GetData<uint32_t>();
    hints.aiProtocol = GetData<uint32_t>();
    parcel.WriteRawData(&hints, sizeof(AddrInfo)); // hints
    parcel.WriteUint16(GetData<uint16_t>()); // netId
}

constexpr size_t PRIVATE_DNS_HOST_FUZZ_MAX_LEN = 1024;
constexpr size_t PRIVATE_DNS_HOST_FUZZ_LEN_RANGE = PRIVATE_DNS_HOST_FUZZ_MAX_LEN + 1;
constexpr size_t PRIVATE_DNS_HOST_FUZZ_OVER_LIMIT_LEN = 254;
constexpr size_t PRIVATE_DNS_HOST_FUZZ_CHARSET_LEN = 16;

constexpr uint8_t PRIVATE_DNS_SHAPE_EMPTY_PAYLOAD = 0;
constexpr uint8_t PRIVATE_DNS_SHAPE_MODE_ONLY = 1;
constexpr uint8_t PRIVATE_DNS_SHAPE_TRUNCATED_HOST = 2;
constexpr uint8_t PRIVATE_DNS_SHAPE_OVER_LIMIT_HOST = 3;
constexpr uint8_t PRIVATE_DNS_SHAPE_RANDOM_HOST = 4;
constexpr uint8_t PRIVATE_DNS_FUZZ_SHAPE_COUNT = 5;
static_assert(PRIVATE_DNS_SHAPE_RANDOM_HOST + 1 == PRIVATE_DNS_FUZZ_SHAPE_COUNT,
              "private dns fuzz shapes must stay contiguous");

constexpr uint16_t PRIVATE_DNS_TRUNCATED_DECLARED_MAX = 64;
constexpr int32_t PRIVATE_DNS_TRUNCATED_DECLARED_EXTRA = 2;
constexpr int32_t PRIVATE_DNS_TRUNCATED_RATIO = 2;

bool WritePrivateDnsMode(MessageParcel &parcel, uint8_t shape)
{
    if (shape == PRIVATE_DNS_SHAPE_EMPTY_PAYLOAD) {
        return false; // Empty payload: the stub's ReadInt32 fails.
    }
    parcel.WriteInt32(static_cast<int32_t>(GetData<uint32_t>())); // Any int32, including out-of-range modes.
    return true;
}

std::string GetPrivateDnsHostFromData()
{
    static const char charset[PRIVATE_DNS_HOST_FUZZ_CHARSET_LEN] = {
        'a', 'b', 'z', 'A', '0', '9', '-', '_',
        ':', '.', ' ', '\0', '\x7f', static_cast<char>(0x80), '.', '-'
    };
    size_t len = static_cast<size_t>(GetData<uint16_t>()) % PRIVATE_DNS_HOST_FUZZ_LEN_RANGE;
    std::string host;
    host.reserve(len);
    for (size_t i = 0; i < len; i++) {
        host.push_back(charset[GetData<uint8_t>() % PRIVATE_DNS_HOST_FUZZ_CHARSET_LEN]);
    }
    return host;
}

// Declared string length exceeds the bytes actually written, so the stub's ReadString fails.
void WriteTruncatedPrivateDnsHost(MessageParcel &parcel)
{
    int32_t declared = static_cast<int32_t>(GetData<uint16_t>() % PRIVATE_DNS_TRUNCATED_DECLARED_MAX) +
                       PRIVATE_DNS_TRUNCATED_DECLARED_EXTRA;
    int32_t actual = declared / PRIVATE_DNS_TRUNCATED_RATIO;
    std::string partial(static_cast<size_t>(actual), 'a');
    parcel.WriteInt32(declared);
    (void)parcel.WriteRawData(partial.data(), static_cast<size_t>(actual));
}

void WritePrivateDnsHost(MessageParcel &parcel, uint8_t shape)
{
    if (shape == PRIVATE_DNS_SHAPE_OVER_LIMIT_HOST) {
        parcel.WriteString(std::string(PRIVATE_DNS_HOST_FUZZ_OVER_LIMIT_LEN, 'a')); // Over the 253 limit.
        return;
    }
    parcel.WriteString(GetPrivateDnsHostFromData());
}

void SetPrivateDnsConfigCmd(MessageParcel &parcel)
{
    uint8_t shape = GetData<uint8_t>() % PRIVATE_DNS_FUZZ_SHAPE_COUNT;
    if (!WritePrivateDnsMode(parcel, shape)) {
        return;
    }
    if (shape == PRIVATE_DNS_SHAPE_MODE_ONLY) {
        return; // Mode only: the stub's ReadString fails.
    }
    if (shape == PRIVATE_DNS_SHAPE_TRUNCATED_HOST) {
        WriteTruncatedPrivateDnsHost(parcel);
        return;
    }
    WritePrivateDnsHost(parcel, shape);
}

struct CmdEntry {
    Code code;
    void (*writer)(MessageParcel &);
};

constexpr uint32_t TARGET_SIZE = 7;
const CmdEntry TARGETS[TARGET_SIZE] = {
    {Code::NETSYS_SET_RESOLVER_CONFIG, SetResolverConfigCmd},
    {Code::NETSYS_GET_RESOLVER_CONFIG, GetResolverConfigCmd},
    {Code::NETSYS_CREATE_NETWORK_CACHE, CreateNetworkCacheCmd},
    {Code::NETSYS_DESTROY_NETWORK_CACHE, DestroyNetworkCacheCmd},
    {Code::NETSYS_FLUSH_DNS_CACHE, FlushDnsCacheCmd},
    {Code::NETSYS_GET_ADDR_INFO, GetAddrInfoCmd},
    {Code::NETSYS_SET_PRIVATE_DNS_CONFIG, SetPrivateDnsConfigCmd},
};
} // namespace

void NetsysDnsFuzzTest(const uint8_t *data, size_t size)
{
    MessageParcel parcel;
    if (!IsValidFuzzData(data, size, parcel)) {
        return;
    }
    uint32_t index = GetData<uint8_t>() % TARGET_SIZE;
    TARGETS[index].writer(parcel);
    DispatchRequest(static_cast<uint32_t>(TARGETS[index].code), parcel);
}
} // namespace NetsysFuzzer
} // namespace NetsysNative
} // namespace OHOS

/* Fuzzer entry point */
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    OHOS::NetsysNative::NetsysFuzzer::NetsysDnsFuzzTest(data, size);
    return 0;
}
