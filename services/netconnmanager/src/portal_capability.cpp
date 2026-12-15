/*
 * Copyright (C) 2026 Huawei Device Co., Ltd.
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

#include "portal_capability.h"

#include "cJSON.h"
#include "net_mgr_log_wrapper.h"
#include "netmanager_base_common_utils.h"

namespace OHOS {
namespace NetManagerStandard {
namespace {
constexpr const char *HTTPS_PREFIX = "https://";
constexpr size_t HTTPS_PREFIX_LEN = 8;

std::string ExtractPortalCapabilityJson(const std::string &body)
{
    auto idPos = body.find(PORTAL_FAST_AUTH_DATA_ID);
    if (idPos == std::string::npos) {
        return "";
    }
    auto tagEnd = body.find('>', idPos);
    auto jsonStart = body.find('{', tagEnd == std::string::npos ? idPos : tagEnd);
    if (jsonStart == std::string::npos) {
        return "";
    }
    /* Brace-balanced scan: the first object whose braces cancel out is the
     * capability segment, immune to junk containing '{'/'}' before or after
     * it. Braces inside JSON string literals must not affect the counter,
     * so string literals (with '\' escape handling) are skipped as a unit. */
    int32_t depth = 0;
    bool inString = false;
    for (size_t i = jsonStart; i < body.size(); ++i) {
        char c = body[i];
        if (inString) {
            if (c == '\\') {
                ++i;
                continue;
            }
            inString = (c != '"');
            continue;
        }
        if (c == '"') {
            inString = true;
        } else if (c == '{') {
            ++depth;
        } else if (c == '}') {
            --depth;
            if (depth == 0) {
                return body.substr(jsonStart, i - jsonStart + 1);
            }
        }
    }
    return "";
}
} // namespace

bool ParsePortalCapability(const std::string &body, PortalCapability &capability)
{
    /* 能力协商分支：能力 JSON 由门户页以 HTML 内嵌
     * <script type="application/json" id="portal-fastAuth-data"> 标签下发，
     * Body 整体为 HTML，按标签提取内部 {..} 段解析；
     * 标签不存在（正常 portal 拦截页均不含此协议标签）或内容不合法时视为
     * 该 portal 不支持能力协商，静默返回 false 保证正常 portal 原逻辑不受影响。 */
    std::string json = ExtractPortalCapabilityJson(body);
    if (json.empty() || json.size() > MAX_PORTAL_CAPABILITY_JSON_SIZE) {
        return false;
    }
    cJSON *root = cJSON_Parse(json.c_str());
    if (root == nullptr) {
        return false;
    }
    cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
    if (!cJSON_IsObject(data)) {
        cJSON_Delete(root);
        return false;
    }
    cJSON *multiDevice = cJSON_GetObjectItemCaseSensitive(data, "multiDeviceNoAuth");
    cJSON *maxDevices = cJSON_GetObjectItemCaseSensitive(data, "maxDevicesPerAccount");
    cJSON *authByAtomic = cJSON_GetObjectItemCaseSensitive(data, "authByAtomicService");
    cJSON *atomicUrl = cJSON_GetObjectItemCaseSensitive(data, "atomicServiceUrl");
    if (multiDevice == nullptr && maxDevices == nullptr && authByAtomic == nullptr && atomicUrl == nullptr) {
        cJSON_Delete(root);
        return false;
    }
    capability.multiDeviceNoAuth = cJSON_IsTrue(multiDevice) != 0;
    capability.maxDevicesPerAccount = cJSON_IsNumber(maxDevices) ? maxDevices->valueint : 0;
    if (capability.maxDevicesPerAccount < 0) {
        capability.maxDevicesPerAccount = 0;
    }
    if (capability.maxDevicesPerAccount > MAX_DEVICES_PER_ACCOUNT_LIMIT) {
        capability.maxDevicesPerAccount = MAX_DEVICES_PER_ACCOUNT_LIMIT;
    }
    capability.authByAtomicService = cJSON_IsTrue(authByAtomic) != 0;
    if (cJSON_IsString(atomicUrl) && atomicUrl->valuestring != nullptr) {
        std::string atomicUrlStr = atomicUrl->valuestring;
        std::string loweredUrl = CommonUtils::ToLower(atomicUrlStr);
        bool isHttps =
            loweredUrl.size() > HTTPS_PREFIX_LEN && loweredUrl.compare(0, HTTPS_PREFIX_LEN, HTTPS_PREFIX) == 0;
        if (isHttps && atomicUrlStr.size() <= MAX_ATOMIC_SERVICE_URL_LEN) {
            capability.atomicServiceUrl = atomicUrlStr;
        }
    }
    cJSON_Delete(root);
    NETMGR_LOG_D("Parse portal capability, support:[%{public}d], maxDevices:[%{public}d], atomic:[%{public}d]",
                 capability.multiDeviceNoAuth, capability.maxDevicesPerAccount, capability.authByAtomicService);
    return true;
}

std::string BuildPortalCapabilityJson(const PortalCapability &capability)
{
    cJSON *root = cJSON_CreateObject();
    if (root == nullptr) {
        return "";
    }
    cJSON_AddBoolToObject(root, "multiDeviceNoAuth", capability.multiDeviceNoAuth ? 1 : 0);
    cJSON_AddNumberToObject(root, "maxDevicesPerAccount", capability.maxDevicesPerAccount);
    cJSON_AddBoolToObject(root, "authByAtomicService", capability.authByAtomicService ? 1 : 0);
    if (!capability.atomicServiceUrl.empty()) {
        cJSON_AddStringToObject(root, "atomicServiceUrl", capability.atomicServiceUrl.c_str());
    }
    char *printed = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (printed == nullptr) {
        return "";
    }
    std::string json = printed;
    cJSON_free(printed);
    return json;
}
} // namespace NetManagerStandard
} // namespace OHOS
