/*
 * Copyright (C) 2025 Huawei Device Co., Ltd.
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

#include "common_mock_netmanager_permission.h"
#include "net_mgr_log_wrapper.h"
#include "netmanager_base_permission.h"

namespace OHOS {
namespace NetManagerStandard {

namespace {
bool g_mockCheckPermissionResult = true;
bool g_mockEdmPolicyPermissionResult = true;
bool g_mockNetSysInternalPermissionResult = true;
} // namespace

void SetMockCheckPermissionResult(bool result)
{
    g_mockCheckPermissionResult = result;
}

void SetMockEdmPolicyPermissionResult(bool result)
{
    g_mockEdmPolicyPermissionResult = result;
}

void SetMockNetSysInternalPermissionResult(bool result)
{
    g_mockNetSysInternalPermissionResult = result;
}

bool NetManagerPermission::CheckPermissionWithCache(const std::string &permissionName)
{
    NETMGR_LOG_D("permissionName: %{public}s", permissionName.c_str());
    return g_mockCheckPermissionResult;
}

bool NetManagerPermission::CheckPermission(const std::string &permissionName)
{
    NETMGR_LOG_D("permissionName: %{public}s", permissionName.c_str());
    if (permissionName == Permission::MANAGE_EDM_POLICY) {
        return g_mockEdmPolicyPermissionResult;
    }
    return g_mockCheckPermissionResult;
}

bool NetManagerPermission::IsSystemCaller()
{
    NETMGR_LOG_D("Is conn caller.");
    return true;
}

bool NetManagerPermission::CheckNetSysInternalPermission(const std::string &permissionName)
{
    NETMGR_LOG_D("permissionName: %{public}s", permissionName.c_str());
    return g_mockNetSysInternalPermissionResult;
}

bool NetManagerPermission::CheckUidPermission(const std::vector<uint32_t> &allowedUids)
{
    NETMGR_LOG_D("allowedUids size: %{public}zu", allowedUids.size());
    return true;
}

} // namespace NetManagerStandard
} // namespace OHOS