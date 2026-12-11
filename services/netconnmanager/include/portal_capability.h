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

#ifndef PORTAL_CAPABILITY_H
#define PORTAL_CAPABILITY_H

#include <string>

#include "net_link_info.h"

namespace OHOS {
namespace NetManagerStandard {
/*
 * Portal capability negotiation protocol (multi-device no-sense auth).
 * Single source of truth for the wire format:
 *  - the probe request announces negotiation via the `Portal-fastAuth: 1` header;
 *  - the portal answers inside an HTML-embedded
 *    `<script type="application/json" id="portal-fastAuth-data">{...}</script>` block;
 *  - the parsed capability is forwarded to detection-result consumers as
 *    `<portal redirect url>\r\nPortal-Capability: {json}`.
 */
constexpr const char *PORTAL_FAST_AUTH_HEADER = "Portal-fastAuth";
constexpr const char *PORTAL_FAST_AUTH_VALUE = "1";
constexpr const char *PORTAL_FAST_AUTH_DATA_ID = "portal-fastAuth-data";
constexpr const char *PORTAL_CAPABILITY_TAIL = "\r\nPortal-Capability: ";
constexpr size_t MAX_PORTAL_CAPABILITY_JSON_SIZE = 1024 * 1024;
constexpr int32_t MAX_DEVICES_PER_ACCOUNT_LIMIT = 8;
constexpr size_t MAX_ATOMIC_SERVICE_URL_LEN = 1024;

/*
 * Parse the portal capability JSON from a probe response body. Returns false
 * when the fastAuth script tag is absent or its content is not a valid
 * capability object, so a normal portal keeps its default behavior.
 */
bool ParsePortalCapability(const std::string &body, PortalCapability &capability);

/* Serialize a capability back to the notification-tail JSON form. */
std::string BuildPortalCapabilityJson(const PortalCapability &capability);
} // namespace NetManagerStandard
} // namespace OHOS
#endif // PORTAL_CAPABILITY_H
