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
 * 利用 -Wl,--wrap 替换 CommonUtils::ForkExecWithExitCode，
 * 让 UT 可以注入 exitCode 和伪造 stdout，覆盖 ExecuteCommandForResult
 * 的所有分支（成功 / fork 失败 / exitCode 非 0），与设备网卡解耦。
 *
 * 实现模式参考同目录 netsys_native_service_test.cpp：
 *   使用 __asm__ 别名让链接器层面出现 __wrap_ / __real_ 符号，
 *   但 C++ 层面函数名保持普通风格，避免触发 G.EXP01 / G.NAM.03
 *   保留标识符和命名风格静态检查规则。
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

/* --------- 链接器 --wrap 符号别名 ---------
 * 以下 mangled 名来自 OpenHarmony 编译环境（libc++）：
 *   _ZN4OHOS18NetManagerStandard11CommonUtils20ForkExecWithExitCode...PS8_Pi
 * BUILD.gn 通过 -Wl,--wrap=<这个符号> 把调用重定向到 __wrap_，
 * 本文件用 __asm__ 别名让普通 C 函数 WrapForkExecWithExitCode
 * 在链接时变成 __wrap_ZN...，RealForkExecWithExitCode 变成 __real_ZN...。
 */
extern "C" {
/* 注意：这里用 extern "C" 声明 C 链接，
 * 否则 C++ name mangling 会让 asm 别名指向错误符号。 */
int32_t RealForkExecWithExitCode(const std::string &command,
    std::string *out, int32_t *exitCode)
    __asm__("__real__ZN4OHOS18NetManagerStandard11CommonUtils20ForkExecWithExitCode"
        "ERKNSt3__h12basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEPS8_Pi");

int32_t WrapForkExecWithExitCode(const std::string &command,
    std::string *out, int32_t *exitCode)
    __asm__("__wrap__ZN4OHOS18NetManagerStandard11CommonUtils20ForkExecWithExitCode"
        "ERKNSt3__h12basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEPS8_Pi");

} // extern "C"

/* --------- __wrap 实现 --------- */
int32_t WrapForkExecWithExitCode(const std::string &command,
    std::string *out, int32_t *exitCode)
{
    auto &mockHandler = OHOS::NetManagerStandard::CommonUtils::g_mockForkExec;
    if (mockHandler) {
        return mockHandler(command, out, exitCode);
    }
    /* 没有注册 mock，直接转发到真实实现。 */
    return RealForkExecWithExitCode(command, out, exitCode);
}

/* --------- 供测试用例使用的设置 / 清理接口 --------- */
void SetMockForkExecWithExitCode(OHOS::NetManagerStandard::CommonUtils::MockForkExecFn handler)
{
    OHOS::NetManagerStandard::CommonUtils::g_mockForkExec = std::move(handler);
}

void ClearMockForkExecWithExitCode()
{
    OHOS::NetManagerStandard::CommonUtils::g_mockForkExec = nullptr;
}
