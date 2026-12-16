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

#ifndef INCLUDE_PRIVATE_DNS_RESOLVER_H
#define INCLUDE_PRIVATE_DNS_RESOLVER_H

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace OHOS {
namespace nmd {
class PrivateDnsResolver {
public:
    using TimePoint = std::chrono::steady_clock::time_point;

    static PrivateDnsResolver &GetInstance();

    int32_t Resolve(const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response, uint16_t netId = 0);

    static std::vector<uint8_t> MakeServFailResponse(const uint8_t *query, size_t queryLen);

    static void ClearConnectionCache();

private:
    PrivateDnsResolver() = default;
    ~PrivateDnsResolver() = default;
    PrivateDnsResolver(const PrivateDnsResolver &) = delete;
    PrivateDnsResolver &operator=(const PrivateDnsResolver &) = delete;

    struct StrictAttemptResult {
        int32_t ret = -1;
        std::vector<uint8_t> response;
    };
    // Shared slot for parallel STRICT attempts. Workers never outlive the slot: the last one
    // releases the shared_ptr, and the query buffer is kept alive by the same object.
    struct StrictAttemptContext {
        std::mutex mutex;
        std::condition_variable cv;
        bool done = false;
        bool finished = false;
        int32_t pending = 0;
        int32_t ret = -1;
        std::vector<uint8_t> response;
        std::shared_ptr<std::vector<uint8_t>> query;
    };
    static int32_t ResolveStrict(const std::string &hostName, const uint8_t *query, size_t queryLen,
                                 std::vector<uint8_t> &response, uint16_t netId);
    static int32_t ResolveStrictIpLiteral(const std::string &hostName, const uint8_t *query, size_t queryLen,
                                          std::vector<uint8_t> &response, TimePoint deadline, uint16_t netId);
    static int32_t ResolveStrictAddresses(const std::vector<std::string> &addresses, const std::string &hostName,
                                          const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response,
                                          TimePoint deadline, uint16_t netId);
    static void StartStrictAttempts(const std::vector<std::string> &addresses, const std::string &hostName,
                                    const std::shared_ptr<StrictAttemptContext> &ctx, TimePoint deadline,
                                    uint16_t netId, size_t attemptCount);
    static int32_t WaitStrictResults(const std::shared_ptr<StrictAttemptContext> &ctx, TimePoint deadline,
                                      std::vector<uint8_t> &response);
    static int32_t WaitStrictResults(std::vector<std::future<StrictAttemptResult>> &futures, TimePoint deadline,
                                     std::vector<uint8_t> &response);
    static bool WaitOneStrictResult(std::future<StrictAttemptResult> &future, int32_t remainingMs,
                                    std::vector<uint8_t> &response);
    static void WaitAllStrictAttempts(std::vector<std::future<StrictAttemptResult>> &futures);
    static int32_t ResolveAuto(const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response,
                               uint16_t netId);
    static int32_t ResolveOverTls(const std::string &address, const std::string &serverName, bool strict,
                                  const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response,
                                  TimePoint deadline, uint16_t netId);
    static int32_t ResolveOverUdp(const std::string &server, uint16_t port, const uint8_t *query, size_t queryLen,
                                  std::vector<uint8_t> &response, TimePoint deadline, uint16_t netId);
    static int32_t Bootstrap(const std::string &hostName, std::vector<std::string> &addresses, TimePoint deadline,
                             uint16_t netId);
    static int32_t GetNetworkServers(uint16_t netId, std::vector<std::string> &servers);
    static int32_t BuildServFail(const uint8_t *query, size_t queryLen, std::vector<uint8_t> &response);
};
} // namespace nmd
} // namespace OHOS
#endif // INCLUDE_PRIVATE_DNS_RESOLVER_H
