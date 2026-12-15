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

#include "set_app_net_access_policy_context.h"

#include "napi_constant.h"
#include "napi_utils.h"
#include "netmanager_base_log.h"

namespace OHOS {
namespace NetManagerStandard {
SetAppNetAccessPolicyContext::SetAppNetAccessPolicyContext(napi_env env, std::shared_ptr<EventManager>& manager)
    : BaseContext(env, manager)
{
    SetReleaseVersion(API_VERSION_26);
}

void SetAppNetAccessPolicyContext::ParseParams(napi_value *params, size_t paramsCount)
{
    if (!CheckParamsType(GetEnv(), params, paramsCount)) {
        NETMANAGER_BASE_LOGE("check params type failed");
        SetNeedThrowException(true);
        SetErrorCode(NETMANAGER_ERR_PARAMETER_ERROR);
        return;
    }

    policy_.allowWiFi = NapiUtils::GetBooleanProperty(GetEnv(), params[ARG_INDEX_0], "allowWiFi");
    policy_.allowCellular = NapiUtils::GetBooleanProperty(GetEnv(), params[ARG_INDEX_0], "allowCellular");

    SetParseOK(true);
}

bool SetAppNetAccessPolicyContext::CheckParamsType(napi_env env, napi_value *params, size_t paramsCount)
{
    if (paramsCount != PARAM_JUST_OPTIONS) {
        return false;
    }
    if (NapiUtils::GetValueType(env, params[ARG_INDEX_0]) != napi_object) {
        return false;
    }
    if (!NapiUtils::HasNamedProperty(env, params[ARG_INDEX_0], "allowWiFi") ||
        !NapiUtils::HasNamedProperty(env, params[ARG_INDEX_0], "allowCellular")) {
        return false;
    }
    napi_value wifiValue = NapiUtils::GetNamedProperty(env, params[ARG_INDEX_0], "allowWiFi");
    napi_value cellularValue = NapiUtils::GetNamedProperty(env, params[ARG_INDEX_0], "allowCellular");
    return NapiUtils::GetValueType(env, wifiValue) == napi_boolean &&
           NapiUtils::GetValueType(env, cellularValue) == napi_boolean;
}
} // namespace NetManagerStandard
} // namespace OHOS
