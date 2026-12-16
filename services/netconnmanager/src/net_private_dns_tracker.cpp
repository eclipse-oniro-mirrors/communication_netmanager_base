/*
 * Copyright (c) 2024 Huawei Device Co., Ltd.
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

#include "net_private_dns_tracker.h"

#include "net_datashare_utils.h"
#include "net_manager_constants.h"
#include "net_mgr_log_wrapper.h"
#include "uri.h"

namespace OHOS {
namespace NetManagerStandard {
namespace {
constexpr const char *PRIVATE_DNS_SETTINGS_URI =
    "datashare:///com.ohos.settingsdata/entry/settingsdata/SETTINGSDATA?Proxy=true";
constexpr const char *KEY_PRIVATE_DNS_MODE = "private_dns_mode";
constexpr const char *KEY_PRIVATE_DNS_SPECIFIER = "private_dns_specifier";
constexpr int32_t PRIVATE_DNS_SETTINGS_OK = 0;
constexpr int32_t PRIVATE_DNS_SETTINGS_MODE_QUERY_FAILED = -1;
constexpr int32_t PRIVATE_DNS_SETTINGS_SPECIFIER_QUERY_FAILED = -2;

int32_t ParseMode(const std::string &value)
{
    if (value == "off") {
        return PRIVATE_DNS_MODE_OFF;
    }
    if ((value == "auto") || (value == "automatic") || (value == "opportunistic")) {
        return PRIVATE_DNS_MODE_AUTO;
    }
    if ((value == "strict") || (value == "hostname")) {
        return PRIVATE_DNS_MODE_STRICT;
    }
    int32_t mode = 0;
    auto result = std::from_chars(value.data(), value.data() + value.size(), mode);
    if ((result.ec != std::errc()) || (result.ptr != value.data() + value.size())) {
        return PRIVATE_DNS_MODE_OFF;
    }
    if ((mode < PRIVATE_DNS_MODE_OFF) || (mode > PRIVATE_DNS_MODE_STRICT)) {
        return PRIVATE_DNS_MODE_OFF;
    }
    return mode;
}
} // namespace

int32_t NetPrivateDnsTracker::ReadFromSettingsData(int32_t &mode, std::string &hostName)
{
    mode = PRIVATE_DNS_MODE_OFF;
    hostName.clear();
    auto dataShareHelperUtils = std::make_unique<NetDataShareHelperUtils>();
    Uri modeUri(PRIVATE_DNS_SETTINGS_URI);
    std::string modeValue;
    int32_t ret = dataShareHelperUtils->Query(modeUri, KEY_PRIVATE_DNS_MODE, modeValue);
    if (ret != NETMANAGER_SUCCESS) {
        NETMGR_LOG_W("Query private dns mode failed, ret=%{public}d.", ret);
        return PRIVATE_DNS_SETTINGS_MODE_QUERY_FAILED;
    }
    mode = ParseMode(modeValue);
    Uri hostUri(PRIVATE_DNS_SETTINGS_URI);
    std::string hostValue;
    ret = dataShareHelperUtils->Query(hostUri, KEY_PRIVATE_DNS_SPECIFIER, hostValue);
    if (ret != NETMANAGER_SUCCESS) {
        // A failed query is not "no specifier configured": keep the caller's previous settings
        // instead of downgrading strict mode to auto.
        NETMGR_LOG_W("Query private dns specifier failed, ret=%{public}d.", ret);
        return PRIVATE_DNS_SETTINGS_SPECIFIER_QUERY_FAILED;
    }
    hostName = hostValue;
    if (!hostName.empty() && !IsValidPrivateDnsHostName(hostName)) {
        NETMGR_LOG_W("Private dns hostname is invalid, ignore it.");
        hostName.clear();
    }
    if ((mode == PRIVATE_DNS_MODE_STRICT) && hostName.empty()) {
        NETMGR_LOG_W("Private dns strict mode without hostname, use auto mode.");
        mode = PRIVATE_DNS_MODE_AUTO;
    }
    if (mode == PRIVATE_DNS_MODE_OFF) {
        hostName.clear();
    }
    return PRIVATE_DNS_SETTINGS_OK;
}

} // namespace NetManagerStandard
} // namespace OHOS
