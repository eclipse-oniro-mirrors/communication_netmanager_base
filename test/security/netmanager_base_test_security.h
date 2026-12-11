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

#ifndef NETMANAGER_BASE_TEST_SECURITY_H
#define NETMANAGER_BASE_TEST_SECURITY_H

#include "accesstoken_kit.h"

namespace OHOS {
namespace NetManagerStandard {
class NetManagerBaseAccessToken {
public:
    NetManagerBaseAccessToken();
    ~NetManagerBaseAccessToken();
    // True when this process holds a valid elevated token (hap token or native token fallback).
    // False when the device denies both channels; token-dependent cases should be skipped.
    bool IsValid() const
    {
        return validToken_;
    }

private:
    Security::AccessToken::AccessTokenID currentID_ = 0;
    Security::AccessToken::AccessTokenID accessID_ = 0;
    bool validToken_ = false;
    bool isNativeToken_ = false;
};

class NetManagerBaseNotSystemToken {
public:
    NetManagerBaseNotSystemToken();
    ~NetManagerBaseNotSystemToken();

private:
    Security::AccessToken::AccessTokenID currentID_ = 0;
    Security::AccessToken::AccessTokenID accessID_ = 0;
};

class NetManagerBaseNoPermissionToken {
public:
    NetManagerBaseNoPermissionToken();
    ~NetManagerBaseNoPermissionToken();

private:
    Security::AccessToken::AccessTokenID currentID_ = 0;
    Security::AccessToken::AccessTokenID accessID_ = 0;
};

class NetManagerBaseDataShareToken {
public:
    NetManagerBaseDataShareToken();
    ~NetManagerBaseDataShareToken();
    // True when this process holds a valid elevated token (hap token or native token fallback).
    bool IsValid() const
    {
        return validToken_;
    }

private:
    Security::AccessToken::AccessTokenID currentID_ = 0;
    Security::AccessToken::AccessTokenID accessID_ = 0;
    bool validToken_ = false;
    bool isNativeToken_ = false;
};
} // namespace NetManagerStandard
} // namespace OHOS

// Controlled-skip guard for token-dependent cases: when the device policy denies both the hap
// token and the native token, the case is reported as skipped (not failed) with an explicit
// reason, so the suite never fails bare due to the test environment.
#define NETMGR_TEST_REQUIRE_TOKEN(token)                                                                  \
    do {                                                                                                  \
        if (!(token).IsValid()) {                                                                         \
            GTEST_SKIP() << "test token elevation unavailable on this device (AllocHapToken and native "  \
                            "token both denied); run on a device that allows test elevation";             \
        }                                                                                                 \
    } while (0)
#endif // NETMANAGER_BASE_TEST_SECURITY_H
