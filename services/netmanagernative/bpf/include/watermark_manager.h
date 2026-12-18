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

#ifndef NETMANAGER_BASE_WATERMARK_MANAGER_H
#define NETMANAGER_BASE_WATERMARK_MANAGER_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include "ffrt.h"
#include "net_manager_constants.h"

namespace OHOS {
namespace NetManagerStandard {
// Pure parser for /sys/class/net/<if>/type content. Returns true only for ARPHRD_ETHER (1).
// A null content (an unreadable or unassigned sysfs value) and unparseable content both fall back
// to true (attach): a read failure must not silently disable watermarking, and the bpf-side
// version nibble check is the second line of defence.
bool IsEthernetTypeContent(const char *content);

class WatermarkManager {
public:
    static WatermarkManager &GetInstance();

    int32_t Init();
    void Stop();
    int32_t SetMark(int32_t mark);

private:
    WatermarkManager();
    ~WatermarkManager() = default;
    WatermarkManager(const WatermarkManager &) = delete;
    WatermarkManager &operator=(const WatermarkManager &) = delete;

    int32_t InitGeneration();
    int32_t UpdateMap(int32_t mark);
    int32_t AttachAllInterfaces();
    int32_t AttachInterface(const std::string &ifName);
    void ListenLinkEvent(int32_t fd, int32_t wakeFd, uint64_t generation);
    void ReleaseLinkResources(int32_t fd, int32_t wakeFd);
    void ClosePinnedObjects();
    void DetachAllInterfaces();

    ffrt::mutex mutex_;
    std::atomic<bool> ready_{false};
    std::atomic<bool> stopped_{false};
    // fd owned by the listener of the current generation, -1 when no listener is running
    std::atomic<int32_t> listenerFd_{-1};
    // eventfd owned by the listener of the current generation, used to wake a blocking poll
    std::atomic<int32_t> wakeFd_{-1};
    // last mark requested by the upper layer, re-applied on the next generation instead of resetting
    // to disabled so that a netsysnative restart does not silently drop the watermark
    std::atomic<int32_t> lastMark_{NETWORK_WATER_MARK_DISABLED};
    // listener exit notification: Stop() waits on it instead of polling a sleep budget
    ffrt::condition_variable listenerExitCv_;
    ffrt::mutex listenerExitMutex_;
    // Monotonic listener identity, incremented under mutex_ for every InitGeneration(). An fd is
    // reused by the kernel and cannot identify a generation (ABA), a generation number never repeats.
    uint64_t generation_ = 0;
    // generation of the listener that has exited, 0 means no listener has exited yet. A late exit
    // from an older generation writes its own number and can never satisfy Stop() of a newer one.
    uint64_t listenerExitedGeneration_ = 0;
    int32_t mapFd_ = -1;
    int32_t progFd_ = -1;
    std::atomic<int32_t> linkFd_{-1};
    // test seam for the sysfs interface-type read; production binds IsEthernetInterface in the ctor,
    // tests may substitute a fake to drive the non-Ethernet skip branch of AttachAllInterfaces()
    std::function<bool(const char *ifName)> interfaceTypeChecker_;
};
} // namespace NetManagerStandard
} // namespace OHOS
#endif // NETMANAGER_BASE_WATERMARK_MANAGER_H
