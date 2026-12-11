/*
 * Copyright (c) 2025 Huawei Device Co., Ltd.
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

#include <string>

#include "net_datashare_utils.h"
#include "net_manager_constants.h"
#include "net_private_dns_tracker.h"
#include "netmanager_base_test_security.h"
#include "uri.h"

namespace OHOS {
namespace NetManagerStandard {
namespace {
using namespace testing::ext;

constexpr const char *PRIVATE_DNS_SETTINGS_URI =
    "datashare:///com.ohos.settingsdata/entry/settingsdata/SETTINGSDATA?Proxy=true";
constexpr const char *KEY_PRIVATE_DNS_MODE = "private_dns_mode";
constexpr const char *KEY_PRIVATE_DNS_SPECIFIER = "private_dns_specifier";

struct SettingSnapshot {
    std::string key;
    bool existed = false;
    std::string value;
};

SettingSnapshot SaveSetting(const std::string &key)
{
    SettingSnapshot snapshot;
    snapshot.key = key;
    NetDataShareHelperUtils utils;
    Uri uri(PRIVATE_DNS_SETTINGS_URI);
    std::string value;
    if (utils.Query(uri, key, value) == NETMANAGER_SUCCESS) {
        snapshot.existed = true;
        snapshot.value = value;
    }
    return snapshot;
}

void RestoreSetting(const SettingSnapshot &snapshot)
{
    NetDataShareHelperUtils utils;
    Uri uri(PRIVATE_DNS_SETTINGS_URI);
    if (snapshot.existed) {
        utils.Update(uri, snapshot.key, snapshot.value);
    } else {
        utils.Delete(uri, snapshot.key);
    }
}

// Saves private_dns_mode / private_dns_specifier at construction and restores
// the original state at destruction so that other test cases are not polluted.
class PrivateDnsSettingsScope {
public:
    PrivateDnsSettingsScope()
        : modeSnapshot_(SaveSetting(KEY_PRIVATE_DNS_MODE)),
          specifierSnapshot_(SaveSetting(KEY_PRIVATE_DNS_SPECIFIER))
    {}

    ~PrivateDnsSettingsScope()
    {
        RestoreSetting(modeSnapshot_);
        RestoreSetting(specifierSnapshot_);
    }

private:
    SettingSnapshot modeSnapshot_;
    SettingSnapshot specifierSnapshot_;
};

// Writes a settings value and verifies it can be read back. Returns false when
// DataShare / settingsdata is not available in the current test environment.
bool SetSetting(const std::string &key, const std::string &value)
{
    NetDataShareHelperUtils utils;
    Uri uri(PRIVATE_DNS_SETTINGS_URI);
    if (utils.Update(uri, key, value) != NETMANAGER_SUCCESS) {
        return false;
    }
    std::string readBack;
    return utils.Query(uri, key, readBack) == NETMANAGER_SUCCESS;
}

bool ClearSetting(const std::string &key)
{
    NetDataShareHelperUtils utils;
    Uri uri(PRIVATE_DNS_SETTINGS_URI);
    utils.Delete(uri, key);
    std::string readBack;
    return utils.Query(uri, key, readBack) != NETMANAGER_SUCCESS;
}
}

class NetPrivateDnsTrackerTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
};

void NetPrivateDnsTrackerTest::SetUpTestCase() {}

void NetPrivateDnsTrackerTest::TearDownTestCase() {}

void NetPrivateDnsTrackerTest::SetUp() {}

void NetPrivateDnsTrackerTest::TearDown() {}

/**
 * @tc.name  : ReadFromSettingsDataShouldFallbackToOffWhenDataShareUnavailable
 * @tc.number: NetPrivateDnsTrackerTest_001
 * @tc.desc  : ReadFromSettingsData resets both outputs to the safe default (mode OFF, empty host)
 *             before querying. When DataShare is unavailable the query fails and the dirty values
 *             passed by the caller must not leak out.
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataShouldFallbackToOffWhenDataShareUnavailable, TestSize.Level1)
{
    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_STRICT;
    std::string hostName = "dot.example.com";
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_OFF);
    EXPECT_TRUE(hostName.empty());
}

/**
 * @tc.name  : ReadFromSettingsDataShouldClearDirtyAutoHostWhenDataShareUnavailable
 * @tc.number: NetPrivateDnsTrackerTest_002
 * @tc.desc  : Same fallback contract as _001 but starting from AUTO with a stale host. The host
 *             must still be cleared because the query failed before any specifier was read.
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataShouldClearDirtyAutoHostWhenDataShareUnavailable,
    TestSize.Level1)
{
    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_AUTO;
    std::string hostName = "dot.example.com";
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_OFF);
    EXPECT_TRUE(hostName.empty());
}

/**
 * @tc.name  : ReadFromSettingsDataOffShouldClearValidHost
 * @tc.number: NetPrivateDnsTrackerTest_003
 * @tc.desc  : mode "off" maps to OFF (line 35) and the OFF branch (lines 84-85) must clear an
 *             otherwise valid hostname read from settingsdata.
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataOffShouldClearValidHost, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_MODE, "off")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip off-mode case.";
    }
    SetSetting(KEY_PRIVATE_DNS_SPECIFIER, "dot.example.com");

    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_STRICT;
    std::string hostName = "stale.example.com";
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_OFF);
    EXPECT_TRUE(hostName.empty());
}

/**
 * @tc.name  : ReadFromSettingsDataAutoShouldKeepValidHost
 * @tc.number: NetPrivateDnsTrackerTest_004
 * @tc.desc  : mode "auto" maps to AUTO (line 38 first alternative) and a valid specifier is kept.
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataAutoShouldKeepValidHost, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_MODE, "auto")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip auto-mode case.";
    }
    SetSetting(KEY_PRIVATE_DNS_SPECIFIER, "dot.example.com");

    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_OFF;
    std::string hostName;
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_AUTO);
    EXPECT_EQ(hostName, "dot.example.com");
}

/**
 * @tc.name  : ReadFromSettingsDataAutoAliasesShouldMapToAuto
 * @tc.number: NetPrivateDnsTrackerTest_005
 * @tc.desc  : "automatic" and "opportunistic" also map to AUTO (line 38 second and third
 *             alternatives), each keeping a valid specifier.
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataAutoAliasesShouldMapToAuto, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_MODE, "automatic")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip auto-alias case.";
    }
    SetSetting(KEY_PRIVATE_DNS_SPECIFIER, "dot.example.com");
    NetPrivateDnsTracker tracker;

    int32_t mode = PRIVATE_DNS_MODE_OFF;
    std::string hostName;
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_AUTO);
    EXPECT_EQ(hostName, "dot.example.com");

    SetSetting(KEY_PRIVATE_DNS_MODE, "opportunistic");
    int32_t aliasMode = PRIVATE_DNS_MODE_OFF;
    std::string aliasHost;
    tracker.ReadFromSettingsData(aliasMode, aliasHost);
    EXPECT_EQ(aliasMode, PRIVATE_DNS_MODE_AUTO);
    EXPECT_EQ(aliasHost, "dot.example.com");
}

/**
 * @tc.name  : ReadFromSettingsDataStrictShouldKeepValidHost
 * @tc.number: NetPrivateDnsTrackerTest_006
 * @tc.desc  : mode "strict" maps to STRICT (line 41) and a valid specifier keeps STRICT
 *             (line 80 strict-with-empty-host branch is false because host is not empty).
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataStrictShouldKeepValidHost, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_MODE, "strict")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip strict-mode case.";
    }
    SetSetting(KEY_PRIVATE_DNS_SPECIFIER, "dot.example.com");

    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_OFF;
    std::string hostName;
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_STRICT);
    EXPECT_EQ(hostName, "dot.example.com");
}

/**
 * @tc.name  : ReadFromSettingsDataHostnameAliasShouldMapToStrict
 * @tc.number: NetPrivateDnsTrackerTest_007
 * @tc.desc  : "hostname" maps to STRICT (line 41 second alternative) and keeps a valid specifier.
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataHostnameAliasShouldMapToStrict, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_MODE, "hostname")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip hostname-alias case.";
    }
    SetSetting(KEY_PRIVATE_DNS_SPECIFIER, "dot.example.com");

    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_OFF;
    std::string hostName;
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_STRICT);
    EXPECT_EQ(hostName, "dot.example.com");
}

/**
 * @tc.name  : ReadFromSettingsDataStrictWithoutSpecifierShouldFallbackToAuto
 * @tc.number: NetPrivateDnsTrackerTest_008
 * @tc.desc  : When the specifier key is absent the host query fails (lines 71-73), leaving an
 *             empty host; STRICT + empty host then falls back to AUTO (lines 80-82).
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataStrictWithoutSpecifierShouldFallbackToAuto, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_MODE, "strict")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip strict-no-host case.";
    }
    ClearSetting(KEY_PRIVATE_DNS_SPECIFIER);

    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_OFF;
    std::string hostName = "stale.example.com";
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_AUTO);
    EXPECT_TRUE(hostName.empty());
}

/**
 * @tc.name  : ReadFromSettingsDataStrictWithInvalidHostShouldFallbackToAuto
 * @tc.number: NetPrivateDnsTrackerTest_009
 * @tc.desc  : An invalid specifier is rejected by IsValidPrivateDnsHostName (lines 76-78) and
 *             cleared; STRICT + empty host then falls back to AUTO (lines 80-82).
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataStrictWithInvalidHostShouldFallbackToAuto, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_MODE, "strict")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip strict-invalid-host case.";
    }
    SetSetting(KEY_PRIVATE_DNS_SPECIFIER, "bad host!");

    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_OFF;
    std::string hostName;
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_AUTO);
    EXPECT_TRUE(hostName.empty());
}

/**
 * @tc.name  : ReadFromSettingsDataInvalidHostShouldBeClearedInAutoMode
 * @tc.number: NetPrivateDnsTrackerTest_010
 * @tc.desc  : In AUTO mode an invalid specifier is still cleared (lines 76-78) while the mode
 *             stays AUTO (line 80 false, line 84 false).
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataInvalidHostShouldBeClearedInAutoMode, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_MODE, "auto")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip auto-invalid-host case.";
    }
    SetSetting(KEY_PRIVATE_DNS_SPECIFIER, "bad host!");

    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_OFF;
    std::string hostName;
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_AUTO);
    EXPECT_TRUE(hostName.empty());
}

/**
 * @tc.name  : ReadFromSettingsDataNumericModeShouldMapToEnum
 * @tc.number: NetPrivateDnsTrackerTest_011
 * @tc.desc  : Numeric strings are parsed by std::from_chars (line 45). "2"/"3" map to AUTO/STRICT
 *             (line 49 false, line 52); "0"/"9" are out of range and fall back to OFF
 *             (line 49 true in both directions, line 50), and OFF clears the host (lines 84-85).
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataNumericModeShouldMapToEnum, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_SPECIFIER, "dot.example.com")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip numeric-mode case.";
    }
    NetPrivateDnsTracker tracker;

    SetSetting(KEY_PRIVATE_DNS_MODE, "2");
    int32_t autoMode = PRIVATE_DNS_MODE_OFF;
    std::string autoHost;
    tracker.ReadFromSettingsData(autoMode, autoHost);
    EXPECT_EQ(autoMode, PRIVATE_DNS_MODE_AUTO);
    EXPECT_EQ(autoHost, "dot.example.com");

    SetSetting(KEY_PRIVATE_DNS_MODE, "3");
    int32_t strictMode = PRIVATE_DNS_MODE_OFF;
    std::string strictHost;
    tracker.ReadFromSettingsData(strictMode, strictHost);
    EXPECT_EQ(strictMode, PRIVATE_DNS_MODE_STRICT);
    EXPECT_EQ(strictHost, "dot.example.com");

    SetSetting(KEY_PRIVATE_DNS_MODE, "0");
    int32_t lowMode = PRIVATE_DNS_MODE_STRICT;
    std::string lowHost;
    tracker.ReadFromSettingsData(lowMode, lowHost);
    EXPECT_EQ(lowMode, PRIVATE_DNS_MODE_OFF);
    EXPECT_TRUE(lowHost.empty());

    SetSetting(KEY_PRIVATE_DNS_MODE, "9");
    int32_t highMode = PRIVATE_DNS_MODE_STRICT;
    std::string highHost;
    tracker.ReadFromSettingsData(highMode, highHost);
    EXPECT_EQ(highMode, PRIVATE_DNS_MODE_OFF);
    EXPECT_TRUE(highHost.empty());
}

/**
 * @tc.name  : ReadFromSettingsDataNonNumericModeShouldFallbackToOff
 * @tc.number: NetPrivateDnsTrackerTest_012
 * @tc.desc  : A non-numeric mode makes std::from_chars fail with an error code (line 46 first
 *             alternative true), falling back to OFF (line 47) and clearing the host (84-85).
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataNonNumericModeShouldFallbackToOff, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_MODE, "abc")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip non-numeric-mode case.";
    }
    SetSetting(KEY_PRIVATE_DNS_SPECIFIER, "dot.example.com");

    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_STRICT;
    std::string hostName = "stale.example.com";
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_OFF);
    EXPECT_TRUE(hostName.empty());
}

/**
 * @tc.name  : ReadFromSettingsDataTrailingGarbageModeShouldFallbackToOff
 * @tc.number: NetPrivateDnsTrackerTest_013
 * @tc.desc  : A partially numeric mode parses a valid number but does not consume the whole
 *             string (line 46 second alternative true), falling back to OFF (line 47).
 */
HWTEST_F(NetPrivateDnsTrackerTest, ReadFromSettingsDataTrailingGarbageModeShouldFallbackToOff, TestSize.Level1)
{
    NetManagerBaseAccessToken token;
    PrivateDnsSettingsScope scope;
    if (!SetSetting(KEY_PRIVATE_DNS_MODE, "2x")) {
        GTEST_SKIP() << "SettingsData is unavailable, skip trailing-garbage case.";
    }
    SetSetting(KEY_PRIVATE_DNS_SPECIFIER, "dot.example.com");

    NetPrivateDnsTracker tracker;
    int32_t mode = PRIVATE_DNS_MODE_STRICT;
    std::string hostName = "stale.example.com";
    tracker.ReadFromSettingsData(mode, hostName);
    EXPECT_EQ(mode, PRIVATE_DNS_MODE_OFF);
    EXPECT_TRUE(hostName.empty());
}

} // namespace NetManagerStandard
} // namespace OHOS
