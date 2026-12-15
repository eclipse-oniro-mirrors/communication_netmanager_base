
/*
 * Copyright (c) 2022-2024 Huawei Device Co., Ltd.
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

#include <ctime>
#include <net/if.h>
#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <sys/resource.h>
#include <unistd.h>

#ifdef GTEST_API_
#define private public
#define protected public
#endif

#include "bpf_loader.h"
#include "bpf_mapper.h"
#include "bpf_path.h"
#include "bpf_stats.h"

#include "net_stats_constants.h"
#include "net_all_capabilities.h"
#include "common_test_env_check.h"

namespace OHOS {
namespace NetManagerStandard {
static constexpr uint32_t TEST_UID1 = 10010;
static constexpr uint32_t TEST_UID2 = 10100;
static constexpr uint32_t TEST_UID_IF1 = 11001;
static constexpr uint32_t TEST_UID_IF2 = 11002;
static constexpr uint32_t TEST_UID_IF3 = 12;
static constexpr uint32_t TEST_BYTES0 = 11;
static constexpr uint32_t STATS_TYPE_INVALID_VALUE = 4;
static constexpr uint64_t TEST_COOKIE1 = 1;
static constexpr uint64_t TEST_NET_NS = 1;
static constexpr const char *TEST_IFACE_NAME_WLAN0 = "wlan0";
static constexpr const char *TEST_IFACE_NAME_LO = "lo";
static constexpr const char *TEST_IFACE_NAME_DUMMY0 = "dummy0";
static constexpr const char *BFP_NAME_NETSYS_PATH = "/system/etc/bpf/netsys.o";
static constexpr const char *TEST_BFP_NAME_NETSYS_PATH = "/data/netsys.o";
static constexpr const char *TEST_IFACE_NAME_RMNET0 = "rmnet0";
static constexpr const char *TEST_IFACE_NAME_RMNET1 = "rmnet1";
static constexpr const char *TEST_IFACE_NAME_RMNET2 = "rmnet2";
static constexpr const char *TEST_IFACE_NAME_RMNET3 = "rmnet3";

using namespace testing::ext;

class NetsysBpfStatsTest : public testing::Test {
public:
    static void SetUpTestCase();

    static void TearDownTestCase();

    void SetUp();

    void TearDown();

protected:
    NetsysBpfStatsTest() = default;
};
void NetsysBpfStatsTest::SetUpTestCase() {}

void NetsysBpfStatsTest::TearDownTestCase() {}

void NetsysBpfStatsTest::SetUp() {}

void NetsysBpfStatsTest::TearDown() {}

HWTEST_F(NetsysBpfStatsTest, GetTotalStats, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    uint64_t stats = 0;
    bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_RX_BYTES);
    EXPECT_GE(stats, 0);
    bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_RX_PACKETS);
    EXPECT_GE(stats, 0);
    bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_TX_BYTES);
    EXPECT_GE(stats, 0);
    bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_TX_PACKETS);
    EXPECT_GE(stats, 0);
}

HWTEST_F(NetsysBpfStatsTest, GetUidStats, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    uint64_t stats = 0;

    bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_UID1);
    EXPECT_GE(stats, 0);
    bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_RX_PACKETS, TEST_UID1);
    EXPECT_GE(stats, 0);
    bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_TX_BYTES, TEST_UID1);
    EXPECT_GE(stats, 0);
    bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_TX_PACKETS, TEST_UID1);
    EXPECT_GE(stats, 0);

    bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_UID2);
    EXPECT_GE(stats, 0);
    bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_RX_PACKETS, TEST_UID2);
    EXPECT_GE(stats, 0);
    bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_TX_BYTES, TEST_UID2);
    EXPECT_GE(stats, 0);
    bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_TX_PACKETS, TEST_UID2);
    EXPECT_GE(stats, 0);
}

HWTEST_F(NetsysBpfStatsTest, GetIfaceStats, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    uint64_t stats = 0;
    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_IFACE_NAME_WLAN0);
    EXPECT_GE(stats, 0);
    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_RX_PACKETS, TEST_IFACE_NAME_WLAN0);
    EXPECT_GE(stats, 0);
    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_TX_BYTES, TEST_IFACE_NAME_WLAN0);
    EXPECT_GE(stats, 0);
    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_TX_PACKETS, TEST_IFACE_NAME_WLAN0);
    EXPECT_GE(stats, 0);

    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_IFACE_NAME_LO);
    EXPECT_GE(stats, 0);
    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_RX_PACKETS, TEST_IFACE_NAME_LO);
    EXPECT_GE(stats, 0);
    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_TX_BYTES, TEST_IFACE_NAME_LO);
    EXPECT_GE(stats, 0);
    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_TX_PACKETS, TEST_IFACE_NAME_LO);
    EXPECT_GE(stats, 0);

    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_IFACE_NAME_DUMMY0);
    EXPECT_GE(stats, 0);
    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_RX_PACKETS, TEST_IFACE_NAME_DUMMY0);
    EXPECT_GE(stats, 0);
    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_TX_BYTES, TEST_IFACE_NAME_DUMMY0);
    EXPECT_GE(stats, 0);
    bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_TX_PACKETS, TEST_IFACE_NAME_DUMMY0);
    EXPECT_GE(stats, 0);
}

HWTEST_F(NetsysBpfStatsTest, GetAllStatsInfo, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    std::vector<OHOS::NetManagerStandard::NetStatsInfo> stats;
    bpfStats->GetAllStatsInfo(stats);
    EXPECT_GE(stats.size(), 0);
}

HWTEST_F(NetsysBpfStatsTest, LoadElf, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(BFP_NAME_NETSYS_PATH)) {
        GTEST_SKIP() << "LoadElf requires root and the netsys BPF ELF";
    }
    auto ret = OHOS::NetManagerStandard::LoadElf(TEST_BFP_NAME_NETSYS_PATH);
    EXPECT_GE(ret, NETSYS_SUCCESS);

    ret = OHOS::NetManagerStandard::LoadElf(BFP_NAME_NETSYS_PATH);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetsysBpfStatsTest, LoadAndUidStats, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(APP_UID_STATS_MAP_PATH)) {
        GTEST_SKIP() << "uid stats test requires root and the pinned netsys BPF maps";
    }
    BpfMapper<app_uid_stats_key, app_uid_stats_value> appUidStatsMap(APP_UID_STATS_MAP_PATH, BPF_ANY);
    EXPECT_TRUE(appUidStatsMap.IsValid());
    app_uid_stats_value value;
    value.rxBytes = TEST_BYTES0;
    value.rxPackets = TEST_BYTES0;
    value.txBytes = TEST_BYTES0;
    value.txPackets = TEST_BYTES0;
    auto ret = appUidStatsMap.Write(TEST_UID1, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    uint64_t stats = 0;
    EXPECT_EQ(bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_UID1), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_RX_PACKETS, TEST_UID1), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_TX_BYTES, TEST_UID1), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetUidStats(stats, StatsType::STATS_TYPE_TX_PACKETS, TEST_UID1), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);

    ret = appUidStatsMap.Delete(TEST_UID1);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    std::vector<app_uid_stats_key> keys;
    keys.emplace_back(TEST_UID1);
    keys.emplace_back(TEST_UID2);
    ret = appUidStatsMap.Clear(keys);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetsysBpfStatsTest, LoadAndIfaceStats, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(IFACE_STATS_MAP_PATH) ||
        !TestEnvCheck::HasInterface(TEST_IFACE_NAME_WLAN0)) {
        GTEST_SKIP() << "iface stats test requires root, the pinned netsys BPF maps and iface wlan0";
    }
    BpfMapper<iface_stats_key, iface_stats_value> ifaceStatsMap(IFACE_STATS_MAP_PATH, BPF_ANY);
    EXPECT_TRUE(ifaceStatsMap.IsValid());

    auto ifIndex = if_nametoindex(TEST_IFACE_NAME_WLAN0);

    auto keys = ifaceStatsMap.GetAllKeys();
    auto r = ifaceStatsMap.Clear(keys);
    EXPECT_EQ(r, NETSYS_SUCCESS);

    iface_stats_value ifaceStats = {0};
    ifaceStats.rxBytes = TEST_BYTES0;
    ifaceStats.rxPackets = TEST_BYTES0;
    ifaceStats.txBytes = TEST_BYTES0;
    ifaceStats.txPackets = TEST_BYTES0;
    auto ret = ifaceStatsMap.Write(ifIndex, ifaceStats, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    uint64_t stats = 0;
    EXPECT_EQ(bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_IFACE_NAME_WLAN0), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_RX_PACKETS, TEST_IFACE_NAME_WLAN0), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_TX_BYTES, TEST_IFACE_NAME_WLAN0), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetIfaceStats(stats, StatsType::STATS_TYPE_TX_PACKETS, TEST_IFACE_NAME_WLAN0), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);

    // The map is cleared before the write, but on a live device other whitelisted
    // interfaces can accumulate traffic concurrently, so the total is only guaranteed
    // to be at least the value written for wlan0.
    stats = 0;
    EXPECT_EQ(bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_RX_BYTES), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_RX_PACKETS), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_TX_BYTES), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_TX_PACKETS), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    // wlan0 为白名单内的在网接口，调用后应被记入历史缓存
    EXPECT_EQ(bpfStats->ifaceIndexSet_.count(ifIndex), 1);

    ret = ifaceStatsMap.Delete(ifIndex);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetsysBpfStatsTest, GetTotalStatsCountDeletedIface, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(IFACE_STATS_MAP_PATH)) {
        GTEST_SKIP() << "iface stats test requires root and the pinned netsys BPF maps";
    }
    BpfMapper<iface_stats_key, iface_stats_value> ifaceStatsMap(IFACE_STATS_MAP_PATH, BPF_ANY);
    EXPECT_TRUE(ifaceStatsMap.IsValid());

    auto keys = ifaceStatsMap.GetAllKeys();
    auto r = ifaceStatsMap.Clear(keys);
    EXPECT_EQ(r, NETSYS_SUCCESS);

    constexpr uint64_t fakeIfIndex = 999999;
    iface_stats_value fakeStats = {0};
    fakeStats.rxBytes = TEST_BYTES0;
    fakeStats.rxPackets = TEST_BYTES0;
    fakeStats.txBytes = TEST_BYTES0;
    fakeStats.txPackets = TEST_BYTES0;
    auto ret = ifaceStatsMap.Write(fakeIfIndex, fakeStats, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    constexpr uint64_t unknownIfIndex = 888888;
    ret = ifaceStatsMap.Write(unknownIfIndex, fakeStats, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    auto loIfIndex = if_nametoindex(TEST_IFACE_NAME_LO);
    iface_stats_value loStats = {0};
    loStats.rxBytes = TEST_BYTES0;
    loStats.rxPackets = TEST_BYTES0;
    loStats.txBytes = TEST_BYTES0;
    loStats.txPackets = TEST_BYTES0;
    ret = ifaceStatsMap.Write(loIfIndex, loStats, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    // 模拟曾为白名单接口后被注销的场景：历史缓存中已存在该 ifIndex，其流量应继续计入总量
    bpfStats->ifaceIndexSet_.insert(fakeIfIndex);
    // unknownIfIndex 为无历史的孤儿接口，应被过滤；lo 不在白名单内，应被过滤
    uint64_t stats = 0;
    EXPECT_EQ(bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_RX_BYTES), NETSYS_SUCCESS);
    EXPECT_GE(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_RX_PACKETS), NETSYS_SUCCESS);
    EXPECT_GE(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_TX_BYTES), NETSYS_SUCCESS);
    EXPECT_GE(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetTotalStats(stats, StatsType::STATS_TYPE_TX_PACKETS), NETSYS_SUCCESS);
    EXPECT_GE(stats, TEST_BYTES0);

    ret = ifaceStatsMap.Delete(fakeIfIndex);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
    ret = ifaceStatsMap.Delete(unknownIfIndex);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
    ret = ifaceStatsMap.Delete(loIfIndex);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetsysBpfStatsTest, LoadAndUidIfaceStats, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(APP_UID_IF_STATS_MAP_PATH)) {
        GTEST_SKIP() << "uid-iface stats test requires root and the pinned netsys BPF maps";
    }
    BpfMapper<app_uid_if_stats_key, app_uid_if_stats_value> uidIfaceStatsMap(APP_UID_IF_STATS_MAP_PATH, BPF_ANY);
    EXPECT_TRUE(uidIfaceStatsMap.IsValid());

    app_uid_if_stats_value value = {0};
    value.rxBytes = TEST_BYTES0;
    value.rxPackets = TEST_BYTES0;
    value.txBytes = TEST_BYTES0;
    value.txPackets = TEST_BYTES0;
    app_uid_if_stats_key key1 = {0};
    key1.ifIndex = TEST_UID_IF1;
    key1.uId = TEST_UID1;
    auto ret = uidIfaceStatsMap.Write(key1, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    app_uid_if_stats_key key2 = {0};
    key2.ifIndex = TEST_UID_IF2;
    key2.uId = TEST_UID2;
    ret = uidIfaceStatsMap.Write(key2, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    std::vector<OHOS::NetManagerStandard::NetStatsInfo> stats;
    EXPECT_EQ(bpfStats->GetAllStatsInfo(stats), NETSYS_SUCCESS);
}

HWTEST_F(NetsysBpfStatsTest, LoadAndCookieStats, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(APP_COOKIE_STATS_MAP_PATH)) {
        GTEST_SKIP() << "cookie stats test requires root and the pinned netsys BPF maps";
    }
    BpfMapper<socket_cookie_stats_key, app_cookie_stats_value> appCookieStatsMap(APP_COOKIE_STATS_MAP_PATH, BPF_ANY);
    EXPECT_TRUE(appCookieStatsMap.IsValid());
    app_cookie_stats_value value;
    value.rxBytes = TEST_BYTES0;
    value.rxPackets = TEST_BYTES0;
    value.txBytes = TEST_BYTES0;
    value.txPackets = TEST_BYTES0;
    auto ret = appCookieStatsMap.Write(TEST_COOKIE1, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    uint64_t stats = 0;
    EXPECT_EQ(bpfStats->GetCookieStats(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_COOKIE1), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetCookieStats(stats, StatsType::STATS_TYPE_RX_PACKETS, TEST_COOKIE1), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetCookieStats(stats, StatsType::STATS_TYPE_TX_BYTES, TEST_COOKIE1), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);
    EXPECT_EQ(bpfStats->GetCookieStats(stats, StatsType::STATS_TYPE_TX_PACKETS, TEST_COOKIE1), NETSYS_SUCCESS);
    EXPECT_EQ(stats, TEST_BYTES0);

    ret = appCookieStatsMap.Delete(TEST_COOKIE1);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    std::vector<socket_cookie_stats_key> keys;
    keys.emplace_back(TEST_COOKIE1);
    ret = appCookieStatsMap.Clear(keys);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetsysBpfStatsTest, DeleteStatsInfoTest001, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(APP_UID_IF_STATS_MAP_PATH)) {
        GTEST_SKIP() << "DeleteStatsInfo requires root and the pinned netsys BPF maps";
    }
    BpfMapper<app_uid_if_stats_key, app_uid_if_stats_value> uidIfStatsMap(APP_UID_IF_STATS_MAP_PATH, BPF_ANY);
    EXPECT_TRUE(uidIfStatsMap.IsValid());

    app_uid_if_stats_value value = {0};
    value.rxBytes = TEST_BYTES0;
    value.rxPackets = TEST_BYTES0;
    value.txBytes = TEST_BYTES0;
    value.txPackets = TEST_BYTES0;
    app_uid_if_stats_key key1 = {0};
    key1.ifIndex = TEST_UID_IF1;
    key1.uId = TEST_UID1;
    auto ret = uidIfStatsMap.Write(key1, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_EQ(bpfStats->DeleteStatsInfo(APP_UID_IF_STATS_MAP_PATH, TEST_UID1), NETSYS_SUCCESS);
}

HWTEST_F(NetsysBpfStatsTest, GetAllStatsInfoTest001, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(APP_UID_IF_STATS_MAP_PATH)) {
        GTEST_SKIP() << "GetAllStatsInfo requires root and the pinned netsys BPF maps";
    }
    BpfMapper<app_uid_if_stats_key, app_uid_if_stats_value> uidIfStatsMap(APP_UID_IF_STATS_MAP_PATH, BPF_ANY);
    EXPECT_TRUE(uidIfStatsMap.IsValid());

    app_uid_if_stats_value value = {0};
    value.rxBytes = TEST_BYTES0;
    value.rxPackets = TEST_BYTES0;
    value.txBytes = TEST_BYTES0;
    value.txPackets = TEST_BYTES0;
    app_uid_if_stats_key key1 = {0};
    key1.ifIndex = TEST_UID_IF1;
    key1.uId = TEST_UID1;
    auto ret = uidIfStatsMap.Write(key1, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    app_uid_if_stats_key key2 = {0};
    key2.ifIndex = TEST_UID_IF2;
    key2.uId = TEST_UID2;
    ret = uidIfStatsMap.Write(key2, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    app_uid_if_stats_key key3 = {0};
    key3.ifIndex = TEST_UID_IF3;
    key3.uId = TEST_UID2;
    ret = uidIfStatsMap.Write(key3, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    std::vector<OHOS::NetManagerStandard::NetStatsInfo> stats;
    EXPECT_EQ(bpfStats->GetAllStatsInfo(stats), NETSYS_SUCCESS);
}

HWTEST_F(NetsysBpfStatsTest, GetAllSimStatsInfo001, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(APP_UID_SIM_STATS_MAP_PATH)) {
        GTEST_SKIP() << "GetAllSimStatsInfo requires root and the pinned netsys BPF maps";
    }
    BpfMapper<app_uid_sim_stats_key, app_uid_sim_stats_value> uidSimStatsMap(APP_UID_SIM_STATS_MAP_PATH, BPF_ANY);
    EXPECT_TRUE(uidSimStatsMap.IsValid());

    app_uid_sim_stats_value value = {0};
    value.rxBytes = TEST_BYTES0;
    value.rxPackets = TEST_BYTES0;
    value.txBytes = TEST_BYTES0;
    value.txPackets = TEST_BYTES0;
    app_uid_sim_stats_key key1 = {0};
    key1.ifIndex = TEST_UID_IF1;
    key1.uId = TEST_UID1;
    auto ret = uidSimStatsMap.Write(key1, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    app_uid_sim_stats_key key2 = {0};
    key2.ifIndex = TEST_UID_IF2;
    key2.uId = TEST_UID2;
    ret = uidSimStatsMap.Write(key2, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    app_uid_sim_stats_key key3 = {0};
    key3.ifIndex = TEST_UID_IF3;
    key3.uId = TEST_UID2;
    ret = uidSimStatsMap.Write(key3, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    std::vector<OHOS::NetManagerStandard::NetStatsInfo> stats;
    EXPECT_LE(stats.size(), 3);
}

HWTEST_F(NetsysBpfStatsTest, SockNetnsMapTest001, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(SOCK_NETNS_MAP_PATH)) {
        GTEST_SKIP() << "sock netns map test requires root and the pinned netsys BPF maps";
    }
    BpfMapper<sock_netns_key, sock_netns_value> sockNetnsMap(SOCK_NETNS_MAP_PATH, BPF_ANY);
    EXPECT_TRUE(sockNetnsMap.IsValid());

    auto keys = sockNetnsMap.GetAllKeys();
    for (const auto &k : keys) {
        sock_netns_value v = {};
        EXPECT_EQ(sockNetnsMap.Read(k, v), NETSYS_SUCCESS);
    }

    sock_netns_key key = TEST_NET_NS;
    sock_netns_value value = TEST_NET_NS;
    auto ret = sockNetnsMap.Write(key, value, BPF_ANY);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
    sock_netns_value result = {};
    ret = sockNetnsMap.Read(key, result);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
    EXPECT_EQ(result, value);
}

HWTEST_F(NetsysBpfStatsTest, UnloadElf, TestSize.Level1)
{
    auto ret = OHOS::NetManagerStandard::UnloadElf(BFP_NAME_NETSYS_PATH);
    EXPECT_EQ(ret, NETSYS_SUCCESS);

    ret = OHOS::NetManagerStandard::UnloadElf(TEST_BFP_NAME_NETSYS_PATH);
    EXPECT_GE(ret, NETSYS_SUCCESS);
}

HWTEST_F(NetsysBpfStatsTest, GetNumberFromStatsValue, TestSize.Level1)
{
    uint64_t stats = 0;
    StatsType statsType = static_cast<StatsType>(STATS_TYPE_INVALID_VALUE);
    stats_value value = {};
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    auto ret = bpfStats->GetNumberFromStatsValue(stats, statsType, value);
    EXPECT_EQ(ret, NetManagerStandard::NetStatsResultCode::STATS_ERR_READ_BPF_FAIL);
}

HWTEST_F(NetsysBpfStatsTest, GetTotalStatsTest001, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    uint64_t stats1 = 0;
    bpfStats->GetTotalStats(stats1, StatsType::STATS_TYPE_RX_BYTES);
    EXPECT_GE(stats1, 0);
    uint64_t stats2 = 0;
    bpfStats->GetTotalStats(stats2, StatsType::STATS_TYPE_RX_PACKETS);
    EXPECT_GE(stats2, 0);
    uint64_t stats3 = 0;
    bpfStats->GetTotalStats(stats3, StatsType::STATS_TYPE_TX_BYTES);
    EXPECT_GE(stats3, 0);
    uint64_t stats4 = 0;
    bpfStats->GetTotalStats(stats4, StatsType::STATS_TYPE_TX_PACKETS);
    EXPECT_GE(stats4, 0);
}

HWTEST_F(NetsysBpfStatsTest, DeleteStatsInfoTest002, TestSize.Level1)
{
    BpfMapper<app_uid_if_stats_key, app_uid_if_stats_value> uidIfStatsMap(APP_UID_STATS_MAP_PATH, BPF_ANY);
    EXPECT_FALSE(uidIfStatsMap.IsValid());

    app_uid_if_stats_value value = {0};
    value.rxBytes = TEST_BYTES0;
    value.rxPackets = TEST_BYTES0;
    value.txBytes = TEST_BYTES0;
    value.txPackets = TEST_BYTES0;
    app_uid_if_stats_key key1 = {0};
    key1.ifIndex = TEST_UID_IF1;
    key1.uId = TEST_UID1;
    auto ret = uidIfStatsMap.Write(key1, value, BPF_ANY);
    EXPECT_NE(ret, NETSYS_SUCCESS);

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_EQ(bpfStats->DeleteStatsInfo(APP_UID_STATS_MAP_PATH, TEST_UID1), NETSYS_SUCCESS);
}

HWTEST_F(NetsysBpfStatsTest, SetNetStateTrafficMapTest001, TestSize.Level1)
{
    uint8_t flag = 1;
    uint64_t availableTraffic = 1;

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_EQ(bpfStats->SetNetStateTrafficMap(flag, availableTraffic), -1);
}

HWTEST_F(NetsysBpfStatsTest, GetNetStateTrafficMapTest001, TestSize.Level1)
{
    uint8_t flag = 1;
    uint64_t availableTraffic = 1;

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_EQ(bpfStats->GetNetStateTrafficMap(flag, availableTraffic), -1);
}

HWTEST_F(NetsysBpfStatsTest, GetNetStateIncreTrafficMapTest001, TestSize.Level1)
{
    std::vector<uint64_t> keys = {1};

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_EQ(bpfStats->GetNetStateIncreTrafficMap(keys), -1);
}

HWTEST_F(NetsysBpfStatsTest, ClearIncreaseTrafficMapTest001, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_EQ(bpfStats->ClearIncreaseTrafficMap(), -1);
}

HWTEST_F(NetsysBpfStatsTest, UpdateIfIndexMapTest001, TestSize.Level1)
{
    int8_t key = 123;
    uint64_t index = 123;
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_EQ(bpfStats->UpdateIfIndexMap(key, index), -1);

    index = UINT64_MAX;
    EXPECT_EQ(bpfStats->UpdateIfIndexMap(key, index), -1);

    key = -1;
    EXPECT_EQ(bpfStats->UpdateIfIndexMap(key, index), NETMANAGER_ERR_INVALID_PARAMETER);
}

HWTEST_F(NetsysBpfStatsTest, ClearSimStatsBpfMapTest001, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(APP_UID_SIM_STATS_MAP_PATH)) {
        GTEST_SKIP() << "ClearSimStatsBpfMap requires root and the pinned netsys BPF maps";
    }
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_GE(bpfStats->ClearSimStatsBpfMap(), NETSYS_SUCCESS);
}

HWTEST_F(NetsysBpfStatsTest, GetIfIndexMapTest001, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_EQ(bpfStats->GetIfIndexMap(), -1);
}

HWTEST_F(NetsysBpfStatsTest, SetNetStatusMapTest001, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_EQ(bpfStats->SetNetStatusMap(0, 0), -1);
    EXPECT_EQ(bpfStats->SetNetStatusMap(0, 1), -1);
    EXPECT_EQ(bpfStats->SetNetStatusMap(1, 0), -1);
    EXPECT_NE(bpfStats->SetNetStatusMap(1, 1), -2);
    EXPECT_EQ(bpfStats->SetNetStatusMap(2, 1), -1);
}

HWTEST_F(NetsysBpfStatsTest, SetNetWlan1MapTest001, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    EXPECT_EQ(bpfStats->SetNetWlan1Map(47), -1);
}

HWTEST_F(NetsysBpfStatsTest, DeleteIncreaseTrafficMapTest001, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();

    EXPECT_EQ(bpfStats->DeleteIncreaseTrafficMap(10), -1);
}

HWTEST_F(NetsysBpfStatsTest, GetUidStatsByBearTypeTest001, TestSize.Level1)
{
    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    std::unordered_map<uint32_t, uint64_t> stats;
    int32_t ret = bpfStats->GetUidStatsByBearType(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_UID1);
    // 预置返回键保证 JS 契约：无论 BPF map 是否可访问，蜂窝/Wi-Fi 两键恒存在
    EXPECT_EQ(stats.count(NetBearType::BEARER_CELLULAR), 1u);
    EXPECT_EQ(stats.count(NetBearType::BEARER_WIFI), 1u);
    if (ret != NETSYS_SUCCESS) {
        // 单测环境(非 root/无 pinned map) map 打开失败走无效分支
        EXPECT_EQ(ret, NetStatsResultCode::STATS_ERR_INVALID_GET_BPF_MAP);
    }

    bpfStats->GetUidStatsByBearType(stats, StatsType::STATS_TYPE_RX_PACKETS, TEST_UID1);
    bpfStats->GetUidStatsByBearType(stats, StatsType::STATS_TYPE_TX_BYTES, TEST_UID1);
    bpfStats->GetUidStatsByBearType(stats, StatsType::STATS_TYPE_TX_PACKETS, TEST_UID1);
    EXPECT_EQ(stats.count(NetBearType::BEARER_CELLULAR), 1u);
    EXPECT_EQ(stats.count(NetBearType::BEARER_WIFI), 1u);
}

HWTEST_F(NetsysBpfStatsTest, LoadAndGetUidStatsByBearType, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(APP_UID_IF_STATS_MAP_PATH)) {
        GTEST_SKIP() << "uid stats by bear type test requires root and the pinned netsys BPF maps";
    }
    stats_key key = {};
    key.uId = TEST_UID1;
    key.ifIndex = if_nametoindex(TEST_IFACE_NAME_WLAN0);
    ASSERT_NE(key.ifIndex, 0U);
    char ifname[IFNAMSIZ] = {0};
    ASSERT_NE(if_indextoname(key.ifIndex, ifname), nullptr);
    ASSERT_STREQ(ifname, TEST_IFACE_NAME_WLAN0);

    BpfMapper<stats_key, stats_value> uidIfaceStatsMap(APP_UID_IF_STATS_MAP_PATH, BPF_ANY);
    EXPECT_TRUE(uidIfaceStatsMap.IsValid());
    stats_value value = {};
    value.rxBytes = TEST_BYTES0;
    value.txBytes = TEST_BYTES0;
    value.rxPackets = 1;
    value.txPackets = 1;
    // 无效 ifIndex：读侧 if_indextoname 失败后 continue，不参与统计
    stats_key invalidKey = key;
    invalidKey.ifIndex = 0;
    EXPECT_EQ(uidIfaceStatsMap.Write(invalidKey, value, BPF_ANY), NETSYS_SUCCESS);
    // 其他 uid 的键：验证按 uid 过滤
    stats_key otherUidKey = key;
    otherUidKey.uId = TEST_UID1 + 1;
    EXPECT_EQ(uidIfaceStatsMap.Write(otherUidKey, value, BPF_ANY), NETSYS_SUCCESS);
    EXPECT_EQ(uidIfaceStatsMap.Write(key, value, BPF_ANY), NETSYS_SUCCESS);

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    std::unordered_map<uint32_t, uint64_t> stats;
    int32_t ret = bpfStats->GetUidStatsByBearType(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_UID1);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
    EXPECT_GE(stats[NetBearType::BEARER_WIFI], TEST_BYTES0);

    // 非法 StatsType：读到匹配键后由 GetNumberFromStatsValue 提前返回 STATS_ERR_READ_BPF_FAIL
    ret = bpfStats->GetUidStatsByBearType(stats, static_cast<StatsType>(1000), TEST_UID1);
    EXPECT_EQ(ret, NetManagerStandard::NetStatsResultCode::STATS_ERR_READ_BPF_FAIL);

    EXPECT_EQ(uidIfaceStatsMap.Delete(key), NETSYS_SUCCESS);
    EXPECT_EQ(uidIfaceStatsMap.Delete(invalidKey), NETSYS_SUCCESS);
    EXPECT_EQ(uidIfaceStatsMap.Delete(otherUidKey), NETSYS_SUCCESS);
}
// 蜂窝 iface 键累加分支 + 非蜂窝非 Wi-Fi iface（lo）不累加分支
HWTEST_F(NetsysBpfStatsTest, LoadAndGetUidStatsByBearTypeCellular, TestSize.Level1)
{
    if (!TestEnvCheck::IsRoot() || !TestEnvCheck::FileExists(APP_UID_IF_STATS_MAP_PATH)) {
        GTEST_SKIP() << "cellular bear type stats test requires root and the pinned netsys BPF maps";
    }

    std::unique_ptr<NetsysBpfStats> bpfStats = std::make_unique<NetsysBpfStats>();
    std::unordered_map<uint32_t, uint64_t> stats;
    // 基线读取，容忍历史遗留键
    ASSERT_EQ(bpfStats->GetUidStatsByBearType(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_UID1), NETSYS_SUCCESS);
    uint64_t cellularBefore = stats[NetBearType::BEARER_CELLULAR];
    uint64_t wifiBefore = stats[NetBearType::BEARER_WIFI];

    BpfMapper<stats_key, stats_value> uidIfaceStatsMap(APP_UID_IF_STATS_MAP_PATH, BPF_ANY);
    ASSERT_TRUE(uidIfaceStatsMap.IsValid());
    stats_value value = {};
    value.rxBytes = TEST_BYTES0;
    value.txBytes = TEST_BYTES0;
    value.rxPackets = 1;
    value.txPackets = 1;

    // lo 恒存在：覆盖既非蜂窝也非 Wi-Fi 的不累加分支
    stats_key loKey = {};
    loKey.uId = TEST_UID1;
    loKey.ifIndex = if_nametoindex(TEST_IFACE_NAME_LO);
    ASSERT_NE(loKey.ifIndex, 0U);
    EXPECT_EQ(uidIfaceStatsMap.Write(loKey, value, BPF_ANY), NETSYS_SUCCESS);

    // rmnet0~rmnet3 取首个存在者：覆盖蜂窝累加分支
    stats_key cellKey = loKey;
    bool hasCellularIface = false;
    for (const char *name : {TEST_IFACE_NAME_RMNET0, TEST_IFACE_NAME_RMNET1, TEST_IFACE_NAME_RMNET2,
                             TEST_IFACE_NAME_RMNET3}) {
        if (if_nametoindex(name) == 0) {
            continue;
        }
        cellKey.ifIndex = if_nametoindex(name);
        hasCellularIface = true;
        break;
    }
    if (hasCellularIface) {
        EXPECT_EQ(uidIfaceStatsMap.Write(cellKey, value, BPF_ANY), NETSYS_SUCCESS);
    }

    int32_t ret = bpfStats->GetUidStatsByBearType(stats, StatsType::STATS_TYPE_RX_BYTES, TEST_UID1);
    EXPECT_EQ(ret, NETSYS_SUCCESS);
    if (hasCellularIface) {
        EXPECT_EQ(stats[NetBearType::BEARER_CELLULAR], cellularBefore + TEST_BYTES0);
    }
    // lo 键不落入任何承载数：Wi-Fi 保持基线
    EXPECT_EQ(stats[NetBearType::BEARER_WIFI], wifiBefore);

    EXPECT_EQ(uidIfaceStatsMap.Delete(loKey), NETSYS_SUCCESS);
    if (hasCellularIface) {
        EXPECT_EQ(uidIfaceStatsMap.Delete(cellKey), NETSYS_SUCCESS);
    }
}
} // namespace NetManagerStandard
} // namespace OHOS
