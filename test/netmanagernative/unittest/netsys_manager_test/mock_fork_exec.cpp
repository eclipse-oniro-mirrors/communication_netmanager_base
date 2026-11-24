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

/*
 * 通过 -Wl,--wrap 替换 CommonUtils::ForkExecWithExitCode 的真实实现，
 * 让 UT 可以注入 exitCode 和伪造 stdout，从而在不修改任何产品代码的情况下
 * 覆盖 ExecuteCommandForResult 的所有分支（成功 / fork 失败 / exitCode 非 0）。
 *
 * 使用方式：
 *   SetUp()   SetMockForkExecWithExitCode(handler);
 *   TearDown() ClearMockForkExecWithExitCode();
 *   handler 签名：int32_t(const std::string &, std::string *, int32_t *)
 */

#include <functional>
#include <string>

#include "net_manager_constants.h"

namespace OHOS {
namespace NetManagerStandard {
namespace CommonUtils {

/* UT 注册的 mock handler；为 nullptr 时走真实实现。 */
using MockForkExecFn = std::function<int32_t(const std::string &, std::string *, int32_t *)>;
static MockForkExecFn g_mockForkExec;

} // namespace CommonUtils
} // namespace NetManagerStandard
} // namespace OHOS

/* --------- --wrap 重定向入口 ---------
 * 以下符号名来自 OpenHarmony 编译环境（libc++）：
 *   _ZN4OHOS18NetManagerStandard11CommonUtils20ForkExecWithExitCodeERKNSt3__h12basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEPS8_Pi
 * BUILD.gn 中通过 -Wl,--wrap=<这个符号> 把调用重定向到这里。 */
extern "C++" {

/* 注意：函数体里不能用 C++ 函数调用声明，否则符号会变；
 * 直接用 mangled 名调用 __real__ 版本。 */
int32_t __wrap__ZN4OHOS18NetManagerStandard11CommonUtils20ForkExecWithExitCodeERKNSt3__h12basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEPS8_Pi(
    const std::string &command, std::string *out, int32_t *exitCode)
{
    auto &mockHandler = OHOS::NetManagerStandard::CommonUtils::g_mockForkExec;
    if (mockHandler) {
        return mockHandler(command, out, exitCode);
    }
    /* 没有注册 mock，直接转发到真实实现。 */
    extern int32_t __real__ZN4OHOS18NetManagerStandard11CommonUtils20ForkExecWithExitCodeERKNSt3__h12basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEPS8_Pi(
        const std::string &, std::string *, int32_t *);
    return __real__ZN4OHOS18NetManagerStandard11CommonUtils20ForkExecWithExitCodeERKNSt3__h12basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEPS8_Pi(
        command, out, exitCode);
}

} // extern "C++"

/* --------- 供测试用例使用的设置 / 清理接口 --------- */
void SetMockForkExecWithExitCode(OHOS::NetManagerStandard::CommonUtils::MockForkExecFn handler)
{
    OHOS::NetManagerStandard::CommonUtils::g_mockForkExec = std::move(handler);
}

void ClearMockForkExecWithExitCode()
{
    OHOS::NetManagerStandard::CommonUtils::g_mockForkExec = nullptr;
}
