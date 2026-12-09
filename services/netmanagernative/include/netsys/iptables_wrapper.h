/*
 * Copyright (c) 2022 Huawei Device Co., Ltd.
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

#ifndef NETMANAGER_BASE_IPTABLES_WRAPPER_H
#define NETMANAGER_BASE_IPTABLES_WRAPPER_H

#include <atomic>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <iostream>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

#include "singleton.h"
#include "ffrt.h"

namespace OHOS {
namespace nmd {
enum IpType {
    IPTYPE_IPV4 = 1,
    IPTYPE_IPV6 = 2,
    IPTYPE_IPV4V6 = 3,
};
class IptablesWrapper : public std::enable_shared_from_this<IptablesWrapper> {
public:
    IptablesWrapper();
    virtual ~IptablesWrapper();
    static std::shared_ptr<IptablesWrapper> &GetInstance()
    {
        static std::shared_ptr<IptablesWrapper> instance = std::make_shared<IptablesWrapper>();
        return instance;
    }

    /**
     * @param ipType ipv4 or ipv6
     * @param command iptables command
     * @return NETMANAGER_SUCCESS suceess or NETMANAGER_ERROR failed
     */
    int32_t RunCommand(const IpType &ipType, const std::string &command);

    /**
     * @brief submit a task to the serial iptables queue, asynchronous, no wait
     *
     * @param task task to run on the iptables serial queue
     * @return NETMANAGER_SUCCESS suceess or NETMANAGER_ERROR failed
     */
    virtual int32_t SubmitTask(const std::function<void()> &task);

    /**
     * @brief run iptables command synchronously on the calling thread
     *
     * Intended to be called inside a SubmitTask callback: RunCommand/RunCommandForRes submit to the
     * same serial queue again, which can deadlock when called from inside a queued task.
     *
     * @param ipType ipv4 or ipv6
     * @param command iptables command
     * @return NETMANAGER_SUCCESS suceess or NETMANAGER_ERROR failed
     */
    virtual int32_t RunCommandSync(const IpType &ipType, const std::string &command);

    /**
     * @param ipType ipv4 or ipv6
     * @param command iptables command
     * @return NETMANAGER_SUCCESS suceess or NETMANAGER_ERROR failed
     */
    std::string RunCommandForTraffic(const IpType &ipType, const std::string &command);

    /**
     * @brief run iptables exec for result.
     *
     * @param ipType ipv4 or ipv6.
     * @param command iptables command.
     * @return NETMANAGER_SUCCESS suceess or NETMANAGER_ERROR failed
     */
    std::string RunCommandForRes(const IpType &ipType, const std::string &command);

    /**
     * @brief run iptables command for result synchronously on the calling thread
     *
     * Intended to be called inside a SubmitTask callback: RunCommandForRes waits on the same serial
     * queue, which can deadlock when called from inside a queued task.
     *
     * @param ipType ipv4 or ipv6
     * @param command iptables command
     * @return command output
     */
    virtual std::string RunCommandForResSync(const IpType &ipType, const std::string &command);

    /**
     * @brief run mutiple iptables commands.
     *
     * @param ipType ipv4 or ipv6.
     * @param commands iptables commands.
     * @return NETMANAGER_SUCCESS suceess or NETMANAGER_ERROR failed
     */
    int32_t RunMutipleCommands(const IpType &ipType, const std::vector<std::string> &commands);
    
    int32_t RunRestoreCommands(const IpType &ipType, const std::string &command);

    /**
     * @brief 最近一次 RunCommandForRes 中 iptables 子进程的退出码。
     *        0 表示命令执行成功；非 0 表示执行失败（此前该失败被吞掉）。
     */
    int32_t GetLastRunExitCode() const
    {
        return lastRunExitCode_.load();
    }

private:
    int32_t ExecuteCommand(const std::string &command);
    void ExecuteCommandForRes(const std::string &command);
    void ExecuteCommandForResWithOutput(const std::string &command, std::string &out);
    void ExecuteCommandForTraffic(const std::string &command);
    void ExecuteRestoreCommand(const std::string &restoreCmd, const std::string &command);
private:
    std::mutex iptablesMutex_;
    std::condition_variable conditionVarLock_;
    bool isRunningFlag_ = false;
    bool isIptablesSystemAccess_ = false;
    bool isIp6tablesSystemAccess_ = false;
    std::atomic<int32_t> lastRunExitCode_ { 0 };
    std::string result_;
    std::string resultTraffic_;
    std::thread iptablesWrapperThread_;
    std::queue<std::string> commandsQueue_;
    std::shared_ptr<ffrt::queue> iptablesWrapperFfrtQueue_ = nullptr;
};
} // namespace nmd
} // namespace OHOS
#endif /* NETMANAGER_BASE_IPTABLES_WRAPPER_H */
