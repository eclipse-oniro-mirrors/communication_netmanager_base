/*
 * Copyright (C) 2022-2023 Huawei Device Co., Ltd.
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

#ifndef COMMUNICATIONNETMANAGER_BASE_COMMON_UTILS_H
#define COMMUNICATIONNETMANAGER_BASE_COMMON_UTILS_H

#include <iosfwd>
#include <sstream>
#include <vector>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/types.h>

#define HMFS_MONITOR_FL 0x00000002
#define HMFS_IOCTL_HW_GET_FLAGS _IOR(0xf5, 70, unsigned int)
#define HMFS_IOCTL_HW_SET_FLAGS _IOR(0xf5, 71, unsigned int)

namespace OHOS::NetManagerStandard {
constexpr uint32_t ROUTE_INTERNAL_DEFAULT_TABLE = 10;
constexpr uint32_t INVALID_NET_ID = 0;
constexpr int32_t MIN_INTERNAL_NET_ID = 1;
constexpr int32_t MAX_INTERNAL_NET_ID = 50;
constexpr int32_t MIN_NET_ID = 100;
constexpr int32_t MAX_NET_ID = 0xFFFF - 0x400;
// fd 递交通道（tunfd/multivpnfd init socket）合法客户端 uid：
// 1099 = netmanager 进程（netmanager_ext VpnFdChannel 兜底通道）；
// 1098 = netsysnative 进程及其 ForkExec 子进程（ipsec 脚本拉起的 pppd/openvpn，继承 uid 1098）
constexpr int32_t NETMANAGER_VPN_UID = 1099;
constexpr int32_t NETSYSNATIVE_VPN_UID = 1098;
inline bool IsInternalNetId(int32_t netId)
{
    return netId >= MIN_INTERNAL_NET_ID && netId <= MAX_INTERNAL_NET_ID;
}

inline uint32_t ConvertTableByNetId(int32_t netId, uint32_t table)
{
    return IsInternalNetId(netId) ? table % ROUTE_INTERNAL_DEFAULT_TABLE + 1 : table;
}
}
namespace OHOS::NetManagerStandard::CommonUtils {
// SO_PEERCRED/struct ucred is Linux-only: excluded from ArkUI-X cross-platform targets (iOS/macOS/Windows),
// where the fd delivery channel (netsysnative side) does not exist and no caller references this function.
#ifndef CROSS_PLATFORM
inline bool IsTrustedVpnFdClient(int32_t clientFd, int32_t &peerUid)
{
    struct ucred cred = {};
    socklen_t len = sizeof(cred);
    peerUid = -1;
    if (getsockopt(clientFd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) {
        return false;
    }
    peerUid = static_cast<int32_t>(cred.uid);
    return peerUid == NETMANAGER_VPN_UID || peerUid == NETSYSNATIVE_VPN_UID;
}
#endif // CROSS_PLATFORM

inline std::vector<std::string> Split(const std::string &str, const std::string &sep)
{
    if (sep.empty()) {
        return {str};
    }
    std::string s = str;
    std::vector<std::string> res;
    while (!s.empty()) {
        size_t pos = s.find(sep);
        if (pos == std::string::npos) {
            res.emplace_back(s);
            break;
        }
        res.emplace_back(s.substr(0, pos));
        s = s.substr(pos + sep.size());
    }
    return res;
}
std::string Strip(const std::string &str, char ch = ' ');
std::string ToLower(const std::string &s);
bool IsValidIPV4(const std::string &ip);
bool IsValidIPV6(const std::string &ip);
int8_t GetAddrFamily(const std::string &ip);
int GetMaskLength(const std::string &mask);
std::string GetMaskByLength(uint32_t length);
std::string GetIpv6Prefix(const std::string &ipv6Addr, uint8_t prefixLen);
std::string ConvertIpv4Address(uint32_t addressIpv4);
uint32_t ConvertIpv4Address(const std::string &address);
int32_t Ipv4PrefixLen(const std::string &ip);
int32_t Ipv6PrefixLen(const std::string &ip);
bool ParseInt(const std::string &str, int32_t *value);
int64_t ConvertToInt64(const std::string &str);
std::string ToAnonymousIp(const std::string &input, bool maskMiddle = false);
std::string AnonymizeIptablesCommand(const std::string &command);
std::string AnonymousIpInStr(const std::string &input);
int32_t StrToInt(const std::string &value, int32_t defaultErr = -1);
uint32_t StrToUint(const std::string &value, uint32_t defaultErr = 0);
bool StrToBool(const std::string &value, bool defaultErr = false);
int64_t StrToLong(const std::string &value, int64_t defaultErr = -1);
uint64_t StrToUint64(const std::string &value, uint64_t defaultErr = 0);
bool CheckIfaceName(const std::string &name);
/* 派生执行命令：仅 pipe/fork/waitpid/读取输出等执行机制失败时返回 NETMANAGER_ERROR；
 * 子进程非 0 退出只记日志、视为成功（历史契约）。
 * 需要子进程退出码明细的调用方使用 ForkExecWithExitCode。 */
int32_t ForkExec(const std::string &command, std::string *out = nullptr);
/**
 * 与 ForkExec 的唯一差异是「子进程非 0 退出」的处理：本接口返回 NETMANAGER_SUCCESS，
 * 并通过 exitCode 传出退出码，由调用方自行判定，避免命令失败被当作成功。
 * exitCode 为 -1 表示未取到有效状态；正常退出记录实际退出码；
 * 被信号 N 终止记录为 128 + N（例如 SIGKILL 对应 137）。
 * 仅 pipe/fork/waitpid/读取输出等基础设施失败时返回 NETMANAGER_ERROR。
 */
int32_t ForkExecWithExitCode(const std::string &command, std::string *out, int32_t *exitCode);
bool IsValidDomain(const std::string &domain);
bool HasInternetPermission();
std::string Trim(const std::string &str);
bool IsUrlRegexValid(const std::string &regex);
std::string InsertCharBefore(const std::string &input, const char from, const char preChar, const char nextChar);
std::string ReplaceCharacters(const std::string &input);
bool UrlRegexParse(const std::string &str, const std::string &patternStr);
uint64_t GenRandomNumber();
bool IsSim(const std::string &bundleName);
bool IsInstallSourceFromSim(const std::string &installSource);
bool IsSim2(const std::string &bundleName);
bool IsInstallSourceFromSim2(const std::string &installSource);
bool IsNeedDisplayTrafficAncoList();
bool IsSimAnco(const std::string &bundleName);
bool IsSim2Anco(const std::string &bundleName);
std::string GetGatewayAddr(const std::string& ipAddr, const std::string& subnetMask);
bool IpToInt(const std::string& ipAddr, uint32_t &ipIntAddr);
bool IpToString(uint32_t ipAddr, std::string &ipStrAddr);
std::string ExtractMetaRefreshUrl(const std::string& htmlContent);
int32_t ReadFromChildProcess(const int32_t *pipeFd, pid_t childPid, std::string *out);

inline uint64_t GetCurrentSecond()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

inline uint64_t GetCurrentMilliSecond()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

bool IsSameNaturalDay(uint32_t current, uint32_t another);
bool WriteFile(const std::string &filePath, const std::string &fileContent);
std::string GetHostnameFromURL(const std::string &url);
uint64_t GetTodayMidnightTimestamp(int hour, int min, int sec);
void DeleteFile(const std::string &filePath);
std::string ExtractDomainFormUrl(const std::string &url);
bool IsUsableGlobalIpv6Addr(const std::string &ipv6Addr);
bool IsValidAddress(const std::string &ipStrAddr);
bool IsIPv6LinkLocal(const std::string& ipv6Addr);
void RemoveDeleteControlFromPath(const char *path);
void RemoveDeleteControlFlag(int fd);
std::string SerializeStringVector(const std::vector<std::string>& vec);
} // namespace OHOS::NetManagerStandard::CommonUtils

#endif /* COMMUNICATIONNETMANAGER_BASE_COMMON_UTILS_H */
