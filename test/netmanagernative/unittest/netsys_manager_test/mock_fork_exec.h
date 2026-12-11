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

#ifndef NETMANAGER_BASE_MOCK_FORK_EXEC_H
#define NETMANAGER_BASE_MOCK_FORK_EXEC_H

#include <functional>
#include <string>

/*
 * 通过 -Wl,--wrap 替换 CommonUtils::ForkExecWithExitCode 的 UT 辅助接口。
 * 签名与 ForkExecWithExitCode 完全一致：
 *   int32_t (const std::string &command, std::string *out, int32_t *exitCode)
 */
using MockForkExecFn = std::function<int32_t(const std::string &, std::string *, int32_t *)>;

void SetMockForkExecWithExitCode(MockForkExecFn handler);
void ClearMockForkExecWithExitCode();

#endif // NETMANAGER_BASE_MOCK_FORK_EXEC_H
