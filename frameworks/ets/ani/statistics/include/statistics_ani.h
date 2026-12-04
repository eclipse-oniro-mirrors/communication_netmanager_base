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

#ifndef NET_STATISTICS_ANI_H
#define NET_STATISTICS_ANI_H

#include "cxx.h"
#include "net_stats_callback_stub.h"
#include "net_stats_client.h"
#include "refbase.h"

namespace OHOS {
namespace NetManagerAni {
struct NetStatsChangeInfo;
struct StatisticsCallback;
struct NetStatsInfoInner;
struct AniNetworkInfo;
struct AniUidNetStatsInfoPair;
struct AniNetStatsInfoSequenceItem;
struct AniBearTypeBytesPair;
struct IfaceInfo;
struct UidInfo;

NetManagerStandard::NetStatsClient &GetNetStatsClient(int32_t &nouse);
rust::String GetErrorCodeAndMessage(int32_t &errorCode);

class StatisEventCallbackObserverAni : public NetManagerStandard::NetStatsCallbackStub {
public:
    int32_t NetIfaceStatsChanged(const std::string &iface);
    int32_t NetUidStatsChanged(const std::string &iface, uint32_t uid);
};

int32_t RegisterNetStatisObserver();
int32_t UnRegisterNetStatisObserver();

NetStatsInfoInner GetTrafficStatsByIface(IfaceInfo &info, int32_t &ret);
NetStatsInfoInner GetTrafficStatsByUid(UidInfo &info, int32_t &ret);
int32_t GetTrafficStatsByNetworkVec(AniNetworkInfo &networkInfo, rust::Vec<AniUidNetStatsInfoPair> &netStatsInfos);
int32_t GetTrafficStatsByUidNetworkVec(rust::Vec<AniNetStatsInfoSequenceItem> &netStatsInfosSequence, uint32_t uid,
                                       AniNetworkInfo &networkInfo);

int32_t UpdateIfacesStats(const std::string &iface, uint32_t start, uint32_t end, const NetStatsInfoInner &stats);
int32_t SetCalibrationTraffic(uint32_t simId, int64_t remainingData, int64_t totalData, bool hasTotalData);
int32_t GetSelfTrafficStats(const AniNetworkInfo &networkInfo, bool hasSimId, NetStatsInfoInner &result);
int32_t GetUidRxBytesByBearTypeVec(rust::Vec<AniBearTypeBytesPair> &stats, uint32_t uid);
int32_t GetUidTxBytesByBearTypeVec(rust::Vec<AniBearTypeBytesPair> &stats, uint32_t uid);
} // namespace NetManagerAni
} // namespace OHOS

#endif // NET_STATISTICS_ANI_H