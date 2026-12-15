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

#ifndef NETMANAGER_BASE_STATS_GETUIDSTATSBYBEARTYPE_CONTEXT_H
#define NETMANAGER_BASE_STATS_GETUIDSTATSBYBEARTYPE_CONTEXT_H

#include <cstddef>
#include <cstdint>
#include <unordered_map>

#include <napi/native_api.h>

#include "base_context.h"

namespace OHOS {
namespace NetManagerStandard {
class GetUidStatsByBearTypeContext final : public BaseContext {
public:
    GetUidStatsByBearTypeContext() = delete;
    explicit GetUidStatsByBearTypeContext(napi_env env, std::shared_ptr<EventManager>& manager);
    void ParseParams(napi_value *params, size_t paramsCount);

    uint32_t uid_ = 0;
    std::unordered_map<uint32_t, uint64_t> statsByBearType_;

private:
    bool CheckParamsType(napi_value *params, size_t paramsCount);
};
} // namespace NetManagerStandard
} // namespace OHOS
#endif // NETMANAGER_BASE_STATS_GETUIDSTATSBYBEARTYPE_CONTEXT_H
