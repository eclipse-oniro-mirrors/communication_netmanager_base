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

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <poll.h>
#include <string>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#include <bpf.h>
#include <libbpf.h>

// UT drives the wrapper state and the fd bookkeeping of the locally compiled manager directly.
#ifdef GTEST_API_
#define private public
#define protected public
#endif

#include "watermark_manager.h"

namespace {
// Dependency failures are bit flags so a case can combine them (e.g. a failing setsockopt plus a
// failing wake event). Zero means every dependency is the real one.
constexpr uint32_t INIT_TEST_FLAG_REAL = 0;
constexpr uint32_t INIT_TEST_FLAG_NO_LINK_SOCKET = 1u << 0;
constexpr uint32_t INIT_TEST_FLAG_NO_WAKE_EVENT = 1u << 1;
constexpr uint32_t INIT_TEST_FLAG_MAP_UPDATE_FAIL = 1u << 2;
constexpr uint32_t INIT_TEST_FLAG_NO_PROG_PIN = 1u << 3;
constexpr uint32_t INIT_TEST_FLAG_NO_MAP_PIN = 1u << 4;
constexpr uint32_t INIT_TEST_FLAG_NO_CPUS = 1u << 5;
constexpr uint32_t INIT_TEST_FLAG_SETSOCKOPT_FAIL = 1u << 6;
constexpr uint32_t INIT_TEST_FLAG_BIND_FAIL = 1u << 7;
// Replaces the netlink socket with a local datagram pair so the listener path needs no privilege.
constexpr uint32_t INIT_TEST_FLAG_FAKE_SOCKET = 1u << 8;
// Sentinel that can never be a real descriptor; using 0 here would alias the test process stdin.
constexpr int32_t FAKE_LISTENER_FD = 0x7FFFFFF0;
// Enumerates a fixed lo/wm0 pair instead of the host interfaces.
constexpr uint32_t INIT_TEST_FLAG_FAKE_IFINDEX = 1u << 9;
constexpr uint32_t INIT_TEST_FLAG_TC_ATTACH_FAIL = 1u << 10;
// Fails the clsact hook creation of AttachInterface.
constexpr uint32_t INIT_TEST_FLAG_TC_HOOK_FAIL = 1u << 15;
// Reports the clsact hook as already present, the normal state of a re-attached interface.
constexpr uint32_t INIT_TEST_FLAG_TC_HOOK_EXIST = 1u << 16;
// Fails only the SO_RCVBUFFORCE call, which needs CAP_NET_ADMIN; plain SO_RCVBUF still succeeds.
constexpr uint32_t INIT_TEST_FLAG_SETSOCKOPT_FORCE_FAIL = 1u << 17;
// Sets stopped_ from inside recv() so the listener takes its stopped_ arm deterministically.
constexpr uint32_t INIT_TEST_FLAG_RECV_STOPPED = 1u << 18;
// poll() reports EINTR, then no event, then a fatal error.
constexpr uint32_t INIT_TEST_FLAG_POLL_RETRY_SEQ = 1u << 11;
constexpr uint32_t INIT_TEST_FLAG_RECV_EIO = 1u << 12;
constexpr uint32_t INIT_TEST_FLAG_RECV_EBADF = 1u << 13;
constexpr uint32_t INIT_TEST_FLAG_RECV_EINTR_ONCE = 1u << 14;
// recv() reports EOF (0) while errno still carries ENOBUFS from an earlier overflow.
constexpr uint32_t INIT_TEST_FLAG_RECV_EOF = 1u << 19;
// The dependency failure set of the case that only lets SO_RCVBUFFORCE fail: a fake link socket and
// a failing setsockopt. The wake event remains available so Init() can start the listener.
constexpr uint32_t INIT_TEST_FLAGS_SETSOCKOPT_FORCE_FAIL =
    INIT_TEST_FLAG_FAKE_SOCKET | INIT_TEST_FLAG_SETSOCKOPT_FORCE_FAIL;
std::atomic<uint32_t> g_initTestFlags{INIT_TEST_FLAG_REAL};
// counts the pinned object opens so one mode can let the map succeed and the program fail
std::atomic<int32_t> g_bpfObjGetCalls{0};
// fake interface index used by the attach sweep cases
constexpr unsigned int FAKE_WM_IFINDEX = 7;
constexpr int TEST_CPU_COUNT = 1;
// the child terminates itself with SIGALRM after this many seconds; it must exceed a normal run
constexpr unsigned int INIT_TEST_CHILD_TIMEOUT_S = 10;
constexpr const char *INIT_TEST_CHILD_MARKER = "WATERMARK_INIT_TEST_CHILD";
constexpr const char *INIT_TEST_CHILD_MODE_NO_LINK = "no-link";
constexpr const char *INIT_TEST_CHILD_MODE_NO_WAKE = "no-wake";
constexpr const char *INIT_TEST_CHILD_MODE_MAP_FAIL = "map-fail";
constexpr const char *INIT_TEST_CHILD_MODE_NO_PROG = "no-prog";
// every decrement makes the recv() wrapper report the ENOBUFS of a netlink queue overflow once
std::atomic<int32_t> g_recvErrorBudget{0};
// number of overflowing recv() calls the link-error case simulates before the real recv() runs
constexpr int32_t LINK_ERROR_RECV_TIMES = 2;
// lets the listener thread reach poll() before the test changes the manager state
constexpr int64_t LISTENER_STARTUP_WAIT_MS = 50;
// Give Stop() time to enter its generation-bound wait, then observe that an older generation's
// exit signal does not release it. Both stays well below WATERMARK_LISTENER_WAIT_MS (500ms).
constexpr int64_t STOP_ENTER_WAIT_MS = 50;
constexpr int64_t OLD_GENERATION_EXIT_OBSERVE_MS = 100;
// poll() calls issued by the retry-sequence case before the fatal error
std::atomic<int32_t> g_pollSeqCalls{0};
// number of injected EINTR results left for the recv() wrapper
std::atomic<int32_t> g_recvEintrLeft{0};
// value written by the last wrapped bpf_map_update_elem() call, -1 when nothing was written
std::atomic<int32_t> g_lastUpdatedMark{-1};
// peer end of the fake link socket. It is kept open on purpose: a closed peer makes poll() report
// POLLHUP immediately, so the listener would leave before a case can observe the fd bookkeeping and
// the "listener is running" assertions would race with it. The guard closes it during cleanup.
std::atomic<int32_t> g_fakeSocketPeer{-1};
} // namespace

// Lets the restart case assert which mark the new generation pushed into the map.
int32_t GetLastUpdatedMark()
{
    return g_lastUpdatedMark.load();
}

void ResetLastUpdatedMark()
{
    g_lastUpdatedMark = -1;
}

// The link-error case below reproduces a netlink queue overflow through this budget; the wrapper
// lives here because watermark_test.cpp is shared with a target that does not link --wrap.
void SetRecvErrorBudget(int32_t times)
{
    g_recvErrorBudget = times;
}

int32_t GetRecvErrorBudget()
{
    return g_recvErrorBudget.load();
}

// These wrappers apply only to the locally compiled watermark_manager.cpp in this test target.
// Only the exec'd child process enables them, so the parent and other test cases use real dependencies.
// ld --wrap routes a call to __wrap_<name> and exposes the original as __real_<name>; the asm labels
// keep those reserved names out of the C++ identifier space.
extern "C" {
int32_t RealBpfObjGet(const char *path) asm("__real_bpf_obj_get");
int32_t RealBpfMapUpdateElem(int fd, const void *key, const void *value, __u64 flags) asm("__real_bpf_map_update_elem");
int RealLibbpfNumPossibleCpus(void) asm("__real_libbpf_num_possible_cpus");
int RealSocket(int domain, int type, int protocol) asm("__real_socket");
int RealEventFd(unsigned int initVal, int flags) asm("__real_eventfd");
int RealBind(int fd, const struct sockaddr *addr, socklen_t len) asm("__real_bind");
int RealSetSockOpt(int fd, int level, int optName, const void *optVal, socklen_t optLen) asm("__real_setsockopt");
int RealPoll(struct pollfd *fds, nfds_t nfds, int timeout) asm("__real_poll");
struct if_nameindex *RealIfNameindex(void) asm("__real_if_nameindex");
unsigned int RealIfNametoindex(const char *ifName) asm("__real_if_nametoindex");
ssize_t RealRecv(int32_t fd, void *buf, size_t len, int32_t flags) asm("__real_recv");
int RealBpfTcHookCreate(struct bpf_tc_hook *hook) asm("__real_bpf_tc_hook_create");
int RealBpfTcAttach(const struct bpf_tc_hook *hook, struct bpf_tc_opts *opts) asm("__real_bpf_tc_attach");
int RealBpfTcDetach(const struct bpf_tc_hook *hook, const struct bpf_tc_opts *opts) asm("__real_bpf_tc_detach");

int32_t WrapBpfObjGet(const char *path) asm("__wrap_bpf_obj_get");
int32_t WrapBpfMapUpdateElem(int fd, const void *key, const void *value, __u64 flags) asm("__wrap_bpf_map_update_elem");
int WrapLibbpfNumPossibleCpus(void) asm("__wrap_libbpf_num_possible_cpus");
int WrapSocket(int domain, int type, int protocol) asm("__wrap_socket");
int WrapEventFd(unsigned int initVal, int flags) asm("__wrap_eventfd");
int WrapBind(int fd, const struct sockaddr *addr, socklen_t len) asm("__wrap_bind");
int WrapSetSockOpt(int fd, int level, int optName, const void *optVal, socklen_t optLen) asm("__wrap_setsockopt");
int WrapPoll(struct pollfd *fds, nfds_t nfds, int timeout) asm("__wrap_poll");
struct if_nameindex *WrapIfNameindex(void) asm("__wrap_if_nameindex");
unsigned int WrapIfNametoindex(const char *ifName) asm("__wrap_if_nametoindex");
ssize_t WrapRecv(int32_t fd, void *buf, size_t len, int32_t flags) asm("__wrap_recv");
int WrapBpfTcHookCreate(struct bpf_tc_hook *hook) asm("__wrap_bpf_tc_hook_create");
int WrapBpfTcAttach(const struct bpf_tc_hook *hook, struct bpf_tc_opts *opts) asm("__wrap_bpf_tc_attach");
int WrapBpfTcDetach(const struct bpf_tc_hook *hook, const struct bpf_tc_opts *opts) asm("__wrap_bpf_tc_detach");

int32_t WrapBpfObjGet(const char *path)
{
    uint32_t flags = g_initTestFlags.load();
    if (flags == INIT_TEST_FLAG_REAL) {
        return RealBpfObjGet(path);
    }
    if ((flags & INIT_TEST_FLAG_NO_PROG_PIN) != 0 && g_bpfObjGetCalls.fetch_add(1) != 0) {
        // the map opens, the program does not: Init() has to close the descriptor it already holds
        return -1;
    }
    if ((flags & INIT_TEST_FLAG_NO_MAP_PIN) != 0 && g_bpfObjGetCalls.fetch_add(1) == 0) {
        // the map pin is missing while the program opens: Init() must close the program descriptor
        return -1;
    }
    return open("/dev/null", O_RDONLY);
}

int32_t WrapBpfMapUpdateElem(int fd, const void *key, const void *value, __u64 flags)
{
    uint32_t testFlags = g_initTestFlags.load();
    if ((testFlags & INIT_TEST_FLAG_MAP_UPDATE_FAIL) != 0) {
        // a map write that fails during Init() must make Init() release everything it opened
        errno = EIO;
        return -1;
    }
    if (testFlags != INIT_TEST_FLAG_REAL) {
        // PERCPU_ARRAY values are an array of per-cpu slots, the first slot carries the mark
        if (value != nullptr) {
            g_lastUpdatedMark = static_cast<int32_t>(*static_cast<const uint64_t *>(value));
        }
        return 0;
    }
    return RealBpfMapUpdateElem(fd, key, value, flags);
}

int WrapLibbpfNumPossibleCpus(void)
{
    if ((g_initTestFlags.load() & INIT_TEST_FLAG_NO_CPUS) != 0) {
        return 0;
    }
    return g_initTestFlags.load() != INIT_TEST_FLAG_REAL ? TEST_CPU_COUNT : RealLibbpfNumPossibleCpus();
}

int WrapSocket(int domain, int type, int protocol)
{
    uint32_t flags = g_initTestFlags.load();
    if ((flags & INIT_TEST_FLAG_NO_LINK_SOCKET) != 0) {
        errno = EOPNOTSUPP;
        return -1;
    }
    if ((flags & INIT_TEST_FLAG_FAKE_SOCKET) != 0) {
        // a local datagram pair behaves like the netlink socket for the listener bookkeeping. The
        // peer is handed to the guard instead of being closed here, otherwise poll() reports POLLHUP
        // at once and the listener exits before the case can look at the descriptors.
        int32_t fds[2] = {-1, -1};
        if (socketpair(AF_UNIX, SOCK_DGRAM, 0, fds) != 0) {
            return -1;
        }
        int32_t previous = g_fakeSocketPeer.exchange(fds[1]);
        if (previous >= 0) {
            // a case that failed before its guard ran must not leak the previous peer
            close(previous);
        }
        return fds[0];
    }
    return RealSocket(domain, type, protocol);
}

int WrapEventFd(unsigned int initVal, int flags)
{
    if ((g_initTestFlags.load() & INIT_TEST_FLAG_NO_WAKE_EVENT) != 0) {
        errno = EOPNOTSUPP;
        return -1;
    }
    return RealEventFd(initVal, flags);
}

int WrapBind(int fd, const struct sockaddr *addr, socklen_t len)
{
    uint32_t flags = g_initTestFlags.load();
    if ((flags & INIT_TEST_FLAG_BIND_FAIL) != 0) {
        errno = EINVAL;
        return -1;
    }
    if ((flags & INIT_TEST_FLAG_FAKE_SOCKET) != 0) {
        return 0;
    }
    return RealBind(fd, addr, len);
}

int WrapSetSockOpt(int fd, int level, int optName, const void *optVal, socklen_t optLen)
{
    if ((g_initTestFlags.load() & INIT_TEST_FLAG_SETSOCKOPT_FORCE_FAIL) != 0 && optName == SO_RCVBUFFORCE) {
        // unprivileged processes cannot force the buffer size, the plain call below still can
        errno = EPERM;
        return -1;
    }
    if ((g_initTestFlags.load() & INIT_TEST_FLAG_SETSOCKOPT_FAIL) != 0) {
        errno = EPERM;
        return -1;
    }
    return RealSetSockOpt(fd, level, optName, optVal, optLen);
}

int WrapPoll(struct pollfd *fds, nfds_t nfds, int timeout)
{
    if ((g_initTestFlags.load() & INIT_TEST_FLAG_POLL_RETRY_SEQ) != 0) {
        int32_t step = g_pollSeqCalls.fetch_add(1);
        if (step == 0) {
            errno = EINTR;
            return -1;
        }
        if (step == 1) {
            for (nfds_t i = 0; i < nfds; i++) {
                fds[i].revents = 0;
            }
            return 0;
        }
        errno = EIO;
        return -1;
    }
    return RealPoll(fds, nfds, timeout);
}

struct if_nameindex *WrapIfNameindex(void)
{
    uint32_t flags = g_initTestFlags.load();
    if ((flags & INIT_TEST_FLAG_FAKE_IFINDEX) == 0) {
        return flags != INIT_TEST_FLAG_REAL ? nullptr : RealIfNameindex();
    }
    // mirrors the kernel call: one block, terminated by if_index == 0, released via if_freenameindex
    // which frees every name and then the array itself
    struct if_nameindex *list = static_cast<struct if_nameindex *>(calloc(3, sizeof(struct if_nameindex)));
    if (list == nullptr) {
        return nullptr;
    }
    list[0].if_index = 1;
    list[0].if_name = strdup("lo");
    list[1].if_index = FAKE_WM_IFINDEX;
    list[1].if_name = strdup("wm0");
    if (list[0].if_name == nullptr || list[1].if_name == nullptr) {
        free(list[0].if_name);
        free(list[1].if_name);
        free(list);
        return nullptr;
    }
    return list;
}

unsigned int WrapIfNametoindex(const char *ifName)
{
    if ((g_initTestFlags.load() & INIT_TEST_FLAG_FAKE_IFINDEX) != 0 && strcmp(ifName, "wm0") == 0) {
        return FAKE_WM_IFINDEX;
    }
    return RealIfNametoindex(ifName);
}

ssize_t WrapRecv(int32_t fd, void *buf, size_t len, int32_t flags)
{
    uint32_t testFlags = g_initTestFlags.load();
    if ((testFlags & INIT_TEST_FLAG_RECV_EOF) != 0) {
        // recv() returning 0 is EOF and does not update errno. Leave a stale ENOBUFS behind so a
        // listener that reads errno before checking len == 0 would reconcile and keep polling.
        errno = ENOBUFS;
        return 0;
    }
    if ((testFlags & INIT_TEST_FLAG_RECV_STOPPED) != 0) {
        // Stop() can flip stopped_ while recv() is failing: the listener must leave quietly
        OHOS::NetManagerStandard::WatermarkManager::GetInstance().stopped_ = true;
        errno = EIO;
        return -1;
    }
    if ((testFlags & INIT_TEST_FLAG_RECV_EIO) != 0) {
        errno = EIO;
        return -1;
    }
    if ((testFlags & INIT_TEST_FLAG_RECV_EBADF) != 0) {
        errno = EBADF;
        return -1;
    }
    if ((testFlags & INIT_TEST_FLAG_RECV_EINTR_ONCE) != 0) {
        int32_t pending = g_recvEintrLeft.load();
        if (pending > 0) {
            g_recvEintrLeft.store(pending - 1);
            errno = EINTR;
            return -1;
        }
    }
    if (g_recvErrorBudget.load() <= 0) {
        return RealRecv(fd, buf, len, flags);
    }
    g_recvErrorBudget.fetch_sub(1);
    errno = ENOBUFS;
    return -1;
}

int WrapBpfTcHookCreate(struct bpf_tc_hook *hook)
{
    uint32_t flags = g_initTestFlags.load();
    if ((flags & INIT_TEST_FLAG_TC_HOOK_FAIL) != 0) {
        // a hook that cannot be created must fail the attach without touching the filter
        return -EPERM;
    }
    if ((flags & INIT_TEST_FLAG_TC_HOOK_EXIST) != 0) {
        // an interface that already owns the clsact hook is not an error
        return -EEXIST;
    }
    if ((flags & (INIT_TEST_FLAG_FAKE_IFINDEX | INIT_TEST_FLAG_TC_ATTACH_FAIL)) != 0) {
        return 0;
    }
    return RealBpfTcHookCreate(hook);
}

int WrapBpfTcAttach(const struct bpf_tc_hook *hook, struct bpf_tc_opts *opts)
{
    uint32_t flags = g_initTestFlags.load();
    if ((flags & INIT_TEST_FLAG_TC_ATTACH_FAIL) != 0) {
        return -EINVAL;
    }
    if ((flags & INIT_TEST_FLAG_FAKE_IFINDEX) != 0) {
        return 0;
    }
    return RealBpfTcAttach(hook, opts);
}

int WrapBpfTcDetach(const struct bpf_tc_hook *hook, const struct bpf_tc_opts *opts)
{
    if ((g_initTestFlags.load() & INIT_TEST_FLAG_FAKE_IFINDEX) != 0) {
        return 0;
    }
    return RealBpfTcDetach(hook, opts);
}
}

namespace OHOS {
namespace NetManagerStandard {
using namespace testing::ext;

namespace {
// Puts the singleton back to its pristine state so a case can drive Init()/Stop() in-process and
// never leaks a descriptor into the next case of this suite or the shared watermark_test.cpp one.
void ResetManagerState()
{
    auto &watermark = WatermarkManager::GetInstance();
    if (watermark.mapFd_ >= 0) {
        close(watermark.mapFd_);
    }
    if (watermark.progFd_ >= 0) {
        close(watermark.progFd_);
    }
    watermark.mapFd_ = -1;
    watermark.progFd_ = -1;
    int32_t linkFd = watermark.linkFd_.exchange(-1);
    if (linkFd >= 0) {
        close(linkFd);
    }
    int32_t wakeFd = watermark.wakeFd_.exchange(-1);
    if (wakeFd >= 0) {
        close(wakeFd);
    }
    int32_t fakePeer = g_fakeSocketPeer.exchange(-1);
    if (fakePeer >= 0) {
        close(fakePeer);
    }
    watermark.listenerFd_ = -1;
    watermark.stopped_ = false;
    watermark.ready_ = false;
    // the next generation restores lastMark_, so each case must start from the disabled default
    watermark.lastMark_ = NETWORK_WATER_MARK_DISABLED;
    watermark.listenerExitedGeneration_ = 0;
    // generation_ is monotonic across the process; reset it so a case that raises it cannot leak
    // its number into the next case.
    watermark.generation_ = 0;
    watermark.interfaceTypeChecker_ = [](const char *) { return true; };
    g_initTestFlags = INIT_TEST_FLAG_REAL;
    g_bpfObjGetCalls = 0;
    g_pollSeqCalls = 0;
    g_recvEintrLeft = 0;
    g_recvErrorBudget = 0;
    g_lastUpdatedMark = -1;
}

class ManagerStateGuard {
public:
    ManagerStateGuard()
    {
        ResetManagerState();
    }
    ~ManagerStateGuard()
    {
        ResetManagerState();
    }
};
} // namespace

class WatermarkManagerInitTest : public testing::Test {};

namespace {
int32_t ChildModeFromMarker(const char *marker)
{
    if (strcmp(marker, INIT_TEST_CHILD_MODE_NO_WAKE) == 0) {
        return INIT_TEST_FLAG_NO_WAKE_EVENT;
    }
    if (strcmp(marker, INIT_TEST_CHILD_MODE_MAP_FAIL) == 0) {
        return INIT_TEST_FLAG_MAP_UPDATE_FAIL;
    }
    if (strcmp(marker, INIT_TEST_CHILD_MODE_NO_PROG) == 0) {
        return INIT_TEST_FLAG_NO_PROG_PIN;
    }
    return INIT_TEST_FLAG_NO_LINK_SOCKET;
}

// Runs Init()/Stop() in the child with the requested dependency failure and checks that the manager
// ends up fully released: no listener thread, no link socket and no wake fd.
void RunInitChild(int32_t mode)
{
    g_initTestFlags = mode;
    auto &watermark = WatermarkManager::GetInstance();
    int32_t result = watermark.Init();
    EXPECT_NE(result, 0);
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.mapFd_, -1);
    EXPECT_EQ(watermark.progFd_, -1);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
}

// Init() must close both pinned descriptors and leave no listener behind when the map write that
// disables the mark fails, and a later Stop() must stay a safe no-op.
void RunInitUpdateMapFailureChild()
{
    g_initTestFlags = INIT_TEST_FLAG_MAP_UPDATE_FAIL;
    auto &watermark = WatermarkManager::GetInstance();
    EXPECT_NE(watermark.Init(), 0);
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.mapFd_, -1);
    EXPECT_EQ(watermark.progFd_, -1);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

// Init() must close the map descriptor it already opened when the program pin is missing, and must
// not publish a half initialized manager.
void RunInitProgramPinFailureChild()
{
    g_initTestFlags = INIT_TEST_FLAG_NO_PROG_PIN;
    auto &watermark = WatermarkManager::GetInstance();
    EXPECT_NE(watermark.Init(), 0);
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.mapFd_, -1);
    EXPECT_EQ(watermark.progFd_, -1);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

// Once Init() published the map, SetMark must reach the map write and report success for every
// valid mark, including the disabled one.
void RunSetMarkChild()
{
    g_initTestFlags = INIT_TEST_FLAG_FAKE_SOCKET;
    auto &watermark = WatermarkManager::GetInstance();
    ASSERT_EQ(watermark.Init(), 0);
    EXPECT_TRUE(watermark.ready_);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MIN), 0);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MAX), 0);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_DISABLED), 0);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

// A stopped manager must be re-initializable: the restart path reopens the pinned objects and
// publishes a fresh ready state without leftovers from the previous generation.
void RunInitAfterStopChild()
{
    g_initTestFlags = INIT_TEST_FLAG_FAKE_SOCKET;
    auto &watermark = WatermarkManager::GetInstance();
    ASSERT_EQ(watermark.Init(), 0);
    watermark.Stop();
    ASSERT_FALSE(watermark.ready_);
    ASSERT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MAX), -1);

    ASSERT_EQ(watermark.Init(), 0);
    EXPECT_TRUE(watermark.ready_);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MAX), 0);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.mapFd_, -1);
    EXPECT_EQ(watermark.progFd_, -1);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
}

// Re-execs this binary with only one case selected and the child mode exported. The child starts
// without the parent's listener threads, and its own alarm bounds a regressed deadlock.
bool RunInitChildProcess(const char *testName, const char *mode)
{
    std::string filter = std::string("--gtest_filter=WatermarkManagerInitTest.") + testName;
    char binaryPath[] = "/proc/self/exe";
    char *childArgs[] = {binaryPath, filter.data(), nullptr};
    if (setenv(INIT_TEST_CHILD_MARKER, mode, 1) != 0) {
        return false;
    }
    pid_t childPid = fork();
    if (childPid != 0) {
        // the parent must not look like the child when the suite is repeated in this process
        (void)unsetenv(INIT_TEST_CHILD_MARKER);
    }
    if (childPid < 0) {
        return false;
    }
    if (childPid == 0) {
        // Only async-signal-safe operations are allowed between fork and exec. The alarm survives
        // exec, so a deadlocked child ends itself and the parent never has to terminate it.
        (void)alarm(INIT_TEST_CHILD_TIMEOUT_S);
        execv(binaryPath, childArgs);
        _exit(EXIT_FAILURE);
    }

    int status = 0;
    if (waitpid(childPid, &status, 0) != childPid) {
        return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == EXIT_SUCCESS;
}
} // namespace

HWTEST_F(WatermarkManagerInitTest, InitDoesNotDeadlockOnAttachTest001, TestSize.Level1)
{
    const char *marker = getenv(INIT_TEST_CHILD_MARKER);
    if (marker != nullptr) {
        RunInitChild(ChildModeFromMarker(marker));
        return;
    }
    bool finished = RunInitChildProcess("InitDoesNotDeadlockOnAttachTest001", INIT_TEST_CHILD_MODE_NO_LINK);
    ASSERT_TRUE(finished) << "Init deadlocked while attaching interfaces";
}

HWTEST_F(WatermarkManagerInitTest, InitWithoutWakeEventTest001, TestSize.Level1)
{
    // Without a wake fd Stop() could not interrupt poll(), so Init must drop the link socket and
    // leave no listener behind instead of starting one that outlives the service stop.
    const char *marker = getenv(INIT_TEST_CHILD_MARKER);
    if (marker != nullptr) {
        RunInitChild(ChildModeFromMarker(marker));
        return;
    }
    bool finished = RunInitChildProcess("InitWithoutWakeEventTest001", INIT_TEST_CHILD_MODE_NO_WAKE);
    ASSERT_TRUE(finished) << "Init with a failing wake event did not finish";
}

HWTEST_F(WatermarkManagerInitTest, InitUpdateMapFailureTest001, TestSize.Level1)
{
    // A failed initial map write must not leave the manager half initialized: both pinned fds are
    // closed, no netlink listener starts and Stop() afterwards stays a safe no-op.
    const char *marker = getenv(INIT_TEST_CHILD_MARKER);
    if (marker != nullptr) {
        RunInitUpdateMapFailureChild();
        return;
    }
    bool finished = RunInitChildProcess("InitUpdateMapFailureTest001", INIT_TEST_CHILD_MODE_MAP_FAIL);
    ASSERT_TRUE(finished) << "Init with a failing map update did not finish";
}

HWTEST_F(WatermarkManagerInitTest, InitProgramPinFailureTest001, TestSize.Level1)
{
    // A missing program pin after a successful map open must not leak the map fd nor leave the
    // manager ready, and Stop() afterwards stays a safe no-op.
    const char *marker = getenv(INIT_TEST_CHILD_MARKER);
    if (marker != nullptr) {
        RunInitProgramPinFailureChild();
        return;
    }
    bool finished = RunInitChildProcess("InitProgramPinFailureTest001", INIT_TEST_CHILD_MODE_NO_PROG);
    ASSERT_TRUE(finished) << "Init with a missing program pin did not finish";
}

HWTEST_F(WatermarkManagerInitTest, SetMarkSucceedsTest001, TestSize.Level1)
{
    // The wrapped map write succeeds in the child, so this covers the SetMark success path that a
    // host build cannot reach with a real bpf map.
    const char *marker = getenv(INIT_TEST_CHILD_MARKER);
    if (marker != nullptr) {
        RunSetMarkChild();
        return;
    }
    bool finished = RunInitChildProcess("SetMarkSucceedsTest001", INIT_TEST_CHILD_MODE_NO_LINK);
    ASSERT_TRUE(finished) << "SetMark success path did not finish";
}

HWTEST_F(WatermarkManagerInitTest, InitAfterStopTest001, TestSize.Level1)
{
    // The service restart path must be able to bring the manager up again after Stop().
    const char *marker = getenv(INIT_TEST_CHILD_MARKER);
    if (marker != nullptr) {
        RunInitAfterStopChild();
        return;
    }
    bool finished = RunInitChildProcess("InitAfterStopTest001", INIT_TEST_CHILD_MODE_NO_LINK);
    ASSERT_TRUE(finished) << "Init after Stop did not finish";
}

HWTEST_F(WatermarkManagerInitTest, InitRestoresLastMarkTest001, TestSize.Level1)
{
    // netsysnative restart: a new generation must re-apply the mark the upper layer already set
    // instead of falling back to disabled, otherwise the watermark disappears without any error.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_SOCKET;
    auto &watermark = WatermarkManager::GetInstance();
    ASSERT_EQ(watermark.Init(), 0);
    ASSERT_EQ(watermark.SetMark(5), 0);
    EXPECT_EQ(GetLastUpdatedMark(), 5);

    watermark.Stop();
    ASSERT_FALSE(watermark.ready_);
    ResetLastUpdatedMark();

    ASSERT_EQ(watermark.Init(), 0);
    EXPECT_EQ(GetLastUpdatedMark(), 5);
    watermark.Stop();
}

// The cases below repeat the failure paths of the forked cases directly in the test process. A
// forked child's gcov counters are not always merged into the report, so driving the same branches
// here keeps the coverage of watermark_manager.cpp faithful to what the suite actually exercises.
HWTEST_F(WatermarkManagerInitTest, InitNoLinkSocketInProcessTest001, TestSize.Level1)
{
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_NO_LINK_SOCKET;
    auto &watermark = WatermarkManager::GetInstance();
    EXPECT_NE(watermark.Init(), 0);
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.mapFd_, -1);
    EXPECT_EQ(watermark.progFd_, -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_NE(watermark.SetMark(NETWORK_WATER_MARK_MIN), 0);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

HWTEST_F(WatermarkManagerInitTest, InitNoWakeEventInProcessTest001, TestSize.Level1)
{
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_SOCKET | INIT_TEST_FLAG_NO_WAKE_EVENT;
    auto &watermark = WatermarkManager::GetInstance();
    EXPECT_NE(watermark.Init(), 0);
    EXPECT_FALSE(watermark.ready_);
    // the link socket must be dropped with the missing wake fd so no listener outlives Stop
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

HWTEST_F(WatermarkManagerInitTest, InitSetSockOptFailureInProcessTest001, TestSize.Level1)
{
    ManagerStateGuard guard;
    // both rcvbuf attempts fail but the socket is still usable: CreateLinkSocket must keep going
    g_initTestFlags = INIT_TEST_FLAG_FAKE_SOCKET | INIT_TEST_FLAG_SETSOCKOPT_FAIL;
    auto &watermark = WatermarkManager::GetInstance();
    ASSERT_EQ(watermark.Init(), 0);
    EXPECT_TRUE(watermark.ready_);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

HWTEST_F(WatermarkManagerInitTest, InitSetSockOptForceFailureInProcessTest001, TestSize.Level1)
{
    // Only SO_RCVBUFFORCE fails here (it needs CAP_NET_ADMIN); the plain SO_RCVBUF call succeeds, so
    // CreateLinkSocket must keep the socket instead of dropping it.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAGS_SETSOCKOPT_FORCE_FAIL;
    auto &watermark = WatermarkManager::GetInstance();
    ASSERT_EQ(watermark.Init(), 0);
    EXPECT_TRUE(watermark.ready_);
    EXPECT_GE(watermark.linkFd_.load(), 0);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

HWTEST_F(WatermarkManagerInitTest, InitAttachesInterfacesInProcessTest001, TestSize.Level1)
{
    // Init() runs the attach sweep itself: with a fake interface list wm0 is attached (lo is skipped),
    // which takes the "some interfaces attached" branch and starts the listener of this generation.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_SOCKET | INIT_TEST_FLAG_FAKE_IFINDEX;
    auto &watermark = WatermarkManager::GetInstance();
    ASSERT_EQ(watermark.Init(), 0);
    EXPECT_TRUE(watermark.ready_);
    ASSERT_GE(watermark.linkFd_.load(), 0);
    ASSERT_GE(watermark.wakeFd_.load(), 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(LISTENER_STARTUP_WAIT_MS));
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
}

HWTEST_F(WatermarkManagerInitTest, InitTwiceIsIdempotentInProcessTest001, TestSize.Level1)
{
    // A repeated Init() must be a no-op: it must not reopen the pinned objects, leak descriptors or
    // start a second listener. This locks the ready_ guard added for the repeated-Init fd leak.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_SOCKET;
    auto &watermark = WatermarkManager::GetInstance();
    ASSERT_EQ(watermark.Init(), 0);
    ASSERT_TRUE(watermark.ready_);
    int32_t mapFd = watermark.mapFd_;
    int32_t progFd = watermark.progFd_;
    int32_t linkFd = watermark.linkFd_.load();
    int32_t wakeFd = watermark.wakeFd_.load();
    int32_t listenerFd = watermark.listenerFd_.load();

    EXPECT_EQ(watermark.Init(), 0);
    // the idempotent second call keeps the very same generation, so nothing was re-opened
    EXPECT_EQ(watermark.mapFd_, mapFd);
    EXPECT_EQ(watermark.progFd_, progFd);
    EXPECT_EQ(watermark.linkFd_.load(), linkFd);
    EXPECT_EQ(watermark.wakeFd_.load(), wakeFd);
    EXPECT_EQ(watermark.listenerFd_.load(), listenerFd);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MAX), 0);

    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
}

HWTEST_F(WatermarkManagerInitTest, ListenerRecvStoppedTest001, TestSize.Level1)
{
    // Stop() flipping stopped_ while recv() fails must end the loop through the stopped_ arm and not
    // fall through to the fatal receive error branch.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_RECV_STOPPED;
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    const char payload = 'x';
    ASSERT_EQ(write(fds[1], &payload, sizeof(payload)), static_cast<ssize_t>(sizeof(payload)));
    auto &watermark = WatermarkManager::GetInstance();
    watermark.stopped_ = false;
    watermark.listenerFd_ = fds[0];
    watermark.linkFd_ = fds[0];
    watermark.wakeFd_ = wakeFd;
    watermark.ListenLinkEvent(fds[0], wakeFd, watermark.generation_);
    EXPECT_TRUE(watermark.stopped_.load());
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerInitTest, InitBindFailureInProcessTest001, TestSize.Level1)
{
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_SOCKET | INIT_TEST_FLAG_BIND_FAIL;
    auto &watermark = WatermarkManager::GetInstance();
    EXPECT_NE(watermark.Init(), 0);
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.mapFd_, -1);
    EXPECT_EQ(watermark.progFd_, -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

HWTEST_F(WatermarkManagerInitTest, InitMapUpdateFailureInProcessTest001, TestSize.Level1)
{
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_MAP_UPDATE_FAIL;
    auto &watermark = WatermarkManager::GetInstance();
    EXPECT_NE(watermark.Init(), 0);
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.mapFd_, -1);
    EXPECT_EQ(watermark.progFd_, -1);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

HWTEST_F(WatermarkManagerInitTest, InitProgramPinFailureInProcessTest001, TestSize.Level1)
{
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_NO_PROG_PIN;
    auto &watermark = WatermarkManager::GetInstance();
    EXPECT_NE(watermark.Init(), 0);
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.mapFd_, -1);
    EXPECT_EQ(watermark.progFd_, -1);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

HWTEST_F(WatermarkManagerInitTest, InitMapPinFailureInProcessTest001, TestSize.Level1)
{
    // The mirror image of the case above: the program opens but the map does not, so Init() must
    // close the program descriptor it already holds.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_NO_MAP_PIN;
    auto &watermark = WatermarkManager::GetInstance();
    EXPECT_NE(watermark.Init(), 0);
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.mapFd_, -1);
    EXPECT_EQ(watermark.progFd_, -1);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}

HWTEST_F(WatermarkManagerInitTest, InitStartsListenerInProcessTest001, TestSize.Level1)
{
    // A complete dependency set starts the listener coroutine; Stop() must wake it through the
    // eventfd and wait for it to drop the descriptors of this generation.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_SOCKET;
    auto &watermark = WatermarkManager::GetInstance();
    ASSERT_EQ(watermark.Init(), 0);
    EXPECT_TRUE(watermark.ready_);
    ASSERT_GE(watermark.linkFd_.load(), 0);
    ASSERT_GE(watermark.wakeFd_.load(), 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(LISTENER_STARTUP_WAIT_MS));
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
}

HWTEST_F(WatermarkManagerInitTest, AttachAllInterfacesFakeTest001, TestSize.Level1)
{
    // The sweep skips loopback, attaches the remaining interfaces and counts the successes; the
    // detach sweep walks the same list and tolerates the tc errors.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_IFINDEX;
    auto &watermark = WatermarkManager::GetInstance();
    int32_t progFd = open("/dev/null", O_RDONLY);
    ASSERT_GE(progFd, 0);
    watermark.ready_ = true;
    watermark.stopped_ = false;
    watermark.progFd_ = progFd;
    EXPECT_EQ(watermark.AttachAllInterfaces(), 1);
    watermark.DetachAllInterfaces();
}

HWTEST_F(WatermarkManagerInitTest, AttachAllInterfacesAttachFailureTest001, TestSize.Level1)
{
    // A failing tc attach on every interface leaves the sweep with zero attached interfaces.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_IFINDEX | INIT_TEST_FLAG_TC_ATTACH_FAIL;
    auto &watermark = WatermarkManager::GetInstance();
    int32_t progFd = open("/dev/null", O_RDONLY);
    ASSERT_GE(progFd, 0);
    watermark.ready_ = true;
    watermark.stopped_ = false;
    watermark.progFd_ = progFd;
    EXPECT_EQ(watermark.AttachAllInterfaces(), 0);
}

HWTEST_F(WatermarkManagerInitTest, AttachInterfaceHookCreateFailTest001, TestSize.Level1)
{
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_IFINDEX | INIT_TEST_FLAG_TC_HOOK_FAIL;
    auto &watermark = WatermarkManager::GetInstance();
    int32_t progFd = open("/dev/null", O_RDONLY);
    ASSERT_GE(progFd, 0);
    watermark.ready_ = true;
    watermark.stopped_ = false;
    watermark.progFd_ = progFd;
    EXPECT_EQ(watermark.AttachInterface("wm0"), -1);
    EXPECT_EQ(watermark.AttachAllInterfaces(), 0);
}

HWTEST_F(WatermarkManagerInitTest, AttachInterfaceHookExistsTest001, TestSize.Level1)
{
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_IFINDEX | INIT_TEST_FLAG_TC_HOOK_EXIST;
    auto &watermark = WatermarkManager::GetInstance();
    int32_t progFd = open("/dev/null", O_RDONLY);
    ASSERT_GE(progFd, 0);
    watermark.ready_ = true;
    watermark.stopped_ = false;
    watermark.progFd_ = progFd;
    EXPECT_EQ(watermark.AttachInterface("wm0"), 0);
    watermark.DetachAllInterfaces();
}

HWTEST_F(WatermarkManagerInitTest, UpdateMapNoCpuInProcessTest001, TestSize.Level1)
{
    // A host that cannot report its CPU count must make the map write fail cleanly.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_NO_CPUS;
    auto &watermark = WatermarkManager::GetInstance();
    int32_t mapFd = open("/dev/null", O_RDONLY);
    ASSERT_GE(mapFd, 0);
    watermark.ready_ = true;
    watermark.mapFd_ = mapFd;
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MAX), -1);
}

HWTEST_F(WatermarkManagerInitTest, ListenerPollRetrySequenceTest001, TestSize.Level1)
{
    // poll() interrupted by a signal must be retried, a spurious wake-up without events retried
    // again, and a fatal poll error must end the listener.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_POLL_RETRY_SEQ;
    g_pollSeqCalls = 0;
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    auto &watermark = WatermarkManager::GetInstance();
    watermark.stopped_ = false;
    watermark.listenerFd_ = fds[0];
    watermark.linkFd_ = fds[0];
    watermark.wakeFd_ = wakeFd;
    watermark.ListenLinkEvent(fds[0], wakeFd, watermark.generation_);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerInitTest, ListenerRecvErrorTest001, TestSize.Level1)
{
    // A non ENOBUFS/EINTR/EBADF receive error ends the listener after logging it.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_RECV_EIO;
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    const char payload = 'x';
    ASSERT_EQ(write(fds[1], &payload, sizeof(payload)), static_cast<ssize_t>(sizeof(payload)));
    auto &watermark = WatermarkManager::GetInstance();
    watermark.stopped_ = false;
    watermark.listenerFd_ = fds[0];
    watermark.linkFd_ = fds[0];
    watermark.wakeFd_ = wakeFd;
    watermark.ListenLinkEvent(fds[0], wakeFd, watermark.generation_);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerInitTest, ListenerRecvBadFdTest001, TestSize.Level1)
{
    // EBADF is the descriptor being torn down by Stop(): the listener breaks out quietly.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_RECV_EBADF;
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    const char payload = 'x';
    ASSERT_EQ(write(fds[1], &payload, sizeof(payload)), static_cast<ssize_t>(sizeof(payload)));
    auto &watermark = WatermarkManager::GetInstance();
    watermark.stopped_ = false;
    watermark.listenerFd_ = fds[0];
    watermark.linkFd_ = fds[0];
    watermark.wakeFd_ = wakeFd;
    watermark.ListenLinkEvent(fds[0], wakeFd, watermark.generation_);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerInitTest, ListenerRecvEofWithStaleErrnoTest001, TestSize.Level1)
{
    // recv() returning 0 is EOF. errno may still hold ENOBUFS from an earlier overflow, so the
    // listener must exit on len == 0 instead of treating it as another dropped-event burst.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_RECV_EOF;
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    const char payload = 'x';
    ASSERT_EQ(write(fds[1], &payload, sizeof(payload)), static_cast<ssize_t>(sizeof(payload)));
    auto &watermark = WatermarkManager::GetInstance();
    watermark.stopped_ = false;
    watermark.listenerFd_ = fds[0];
    watermark.linkFd_ = fds[0];
    watermark.wakeFd_ = wakeFd;
    // A non-zero generation is what makes the assertion below meaningful: with 0 the monotonic
    // write guard (0 > 0) would not fire and the case would pass even if the write were removed.
    constexpr uint64_t EXIT_GENERATION = 5;
    watermark.generation_ = EXIT_GENERATION;
    watermark.ListenLinkEvent(fds[0], wakeFd, EXIT_GENERATION);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.listenerExitedGeneration_, EXIT_GENERATION);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerInitTest, StopWaitsForOwnGenerationTest001, TestSize.Level1)
{
    // A delayed exit signal from generation N must not release a Stop() that waits for generation
    // N + 1: only the matching generation may end the wait.
    ManagerStateGuard guard;
    auto &watermark = WatermarkManager::GetInstance();
    constexpr uint64_t OLD_GENERATION = 1;
    constexpr uint64_t OWN_GENERATION = 2;
    watermark.generation_ = OWN_GENERATION;
    // keep the "descriptor already released" fast path closed: use a value that can never collide
    // with a real descriptor instead of 0, which is the test process stdin
    watermark.listenerFd_ = FAKE_LISTENER_FD;
    std::atomic<bool> stopped{false};
    std::thread stopper([&watermark, &stopped]() {
        watermark.Stop();
        stopped = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(STOP_ENTER_WAIT_MS));
    {
        std::lock_guard<ffrt::mutex> lock(watermark.listenerExitMutex_);
        watermark.listenerExitedGeneration_ = OLD_GENERATION;
    }
    watermark.listenerExitCv_.notify_all();
    std::this_thread::sleep_for(std::chrono::milliseconds(OLD_GENERATION_EXIT_OBSERVE_MS));
    EXPECT_FALSE(stopped.load());
    {
        std::lock_guard<ffrt::mutex> lock(watermark.listenerExitMutex_);
        watermark.listenerExitedGeneration_ = OWN_GENERATION;
    }
    watermark.listenerExitCv_.notify_all();
    stopper.join();
    EXPECT_TRUE(stopped.load());
}

HWTEST_F(WatermarkManagerInitTest, ListenerExitGenerationNotOverwrittenTest001, TestSize.Level1)
{
    // A late exit of an older generation must not overwrite the number of a generation that exited
    // before it: the record would otherwise move backwards, the predicate of the newer Stop() would
    // never match again and that Stop() would wait out the full timeout although its listener is
    // already gone.
    ManagerStateGuard guard;
    auto &watermark = WatermarkManager::GetInstance();
    constexpr uint64_t NEW_GENERATION = 2;
    constexpr uint64_t OLD_GENERATION = 1;
    g_initTestFlags = INIT_TEST_FLAG_RECV_EOF;
    const char payload = 'x';

    // the newer generation exits first and records its number
    int32_t newFds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, newFds), 0);
    int32_t newWakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(newWakeFd, 0);
    ASSERT_EQ(write(newFds[1], &payload, sizeof(payload)), static_cast<ssize_t>(sizeof(payload)));
    watermark.generation_ = NEW_GENERATION;
    watermark.listenerFd_ = newFds[0];
    watermark.linkFd_ = newFds[0];
    watermark.wakeFd_ = newWakeFd;
    watermark.ListenLinkEvent(newFds[0], newWakeFd, NEW_GENERATION);
    ASSERT_EQ(watermark.listenerExitedGeneration_, NEW_GENERATION);

    // the delayed exit of the older generation arrives afterwards and must keep the newer number,
    // so the predicate of a Stop() waiting for NEW_GENERATION stays satisfied
    int32_t oldFds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, oldFds), 0);
    int32_t oldWakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(oldWakeFd, 0);
    ASSERT_EQ(write(oldFds[1], &payload, sizeof(payload)), static_cast<ssize_t>(sizeof(payload)));
    watermark.listenerFd_ = oldFds[0];
    watermark.linkFd_ = oldFds[0];
    watermark.wakeFd_ = oldWakeFd;
    watermark.ListenLinkEvent(oldFds[0], oldWakeFd, OLD_GENERATION);
    EXPECT_EQ(watermark.listenerExitedGeneration_, NEW_GENERATION);
    close(newFds[1]);
    close(oldFds[1]);
}

HWTEST_F(WatermarkManagerInitTest, ListenerRecvInterruptedTest001, TestSize.Level1)
{
    // A signal-interrupted recv() must be retried without losing the queued link event.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_RECV_EINTR_ONCE;
    g_recvEintrLeft = 1;
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    struct nlmsghdr header = {};
    header.nlmsg_len = NLMSG_LENGTH(0);
    header.nlmsg_type = RTM_NEWLINK;
    ASSERT_EQ(write(fds[1], &header, header.nlmsg_len), static_cast<ssize_t>(header.nlmsg_len));
    auto &watermark = WatermarkManager::GetInstance();
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.listenerFd_ = fds[0];
    watermark.linkFd_ = fds[0];
    watermark.wakeFd_ = wakeFd;
    std::thread listener([&watermark, fd = fds[0], wakeFd]() {
        watermark.ListenLinkEvent(fd, wakeFd, watermark.generation_);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(LISTENER_STARTUP_WAIT_MS));
    watermark.stopped_ = true;
    uint64_t token = 1;
    ASSERT_EQ(write(wakeFd, &token, sizeof(token)), static_cast<ssize_t>(sizeof(token)));
    listener.join();
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(g_recvEintrLeft.load(), 0);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerInitTest, ListenerMultipleMessagesTest001, TestSize.Level1)
{
    // A datagram carrying several netlink messages is walked message by message; the first link
    // message triggers one reconcile and ends the walk.
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_REAL;
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    struct nlmsghdr first = {};
    first.nlmsg_len = NLMSG_LENGTH(0);
    first.nlmsg_type = RTM_GETLINK;
    struct nlmsghdr second = {};
    second.nlmsg_len = NLMSG_LENGTH(0);
    second.nlmsg_type = RTM_NEWLINK;
    char payload[NLMSG_LENGTH(0) * 2] = {};
    std::copy_n(reinterpret_cast<const char *>(&first), sizeof(first), payload);
    std::copy_n(reinterpret_cast<const char *>(&second), sizeof(second), payload + NLMSG_LENGTH(0));
    ASSERT_EQ(write(fds[1], payload, sizeof(payload)), static_cast<ssize_t>(sizeof(payload)));
    auto &watermark = WatermarkManager::GetInstance();
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.listenerFd_ = fds[0];
    watermark.linkFd_ = fds[0];
    watermark.wakeFd_ = wakeFd;
    std::thread listener([&watermark, fd = fds[0], wakeFd]() {
        watermark.ListenLinkEvent(fd, wakeFd, watermark.generation_);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(LISTENER_STARTUP_WAIT_MS));
    watermark.stopped_ = true;
    uint64_t token = 1;
    ASSERT_EQ(write(wakeFd, &token, sizeof(token)), static_cast<ssize_t>(sizeof(token)));
    listener.join();
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    close(fds[1]);
}

class WatermarkLinkEventTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
};

void WatermarkLinkEventTest::SetUpTestCase() {}

void WatermarkLinkEventTest::TearDownTestCase() {}

void WatermarkLinkEventTest::SetUp() {}

void WatermarkLinkEventTest::TearDown() {}

HWTEST_F(WatermarkLinkEventTest, LinkErrorDrainsRecvTest001, TestSize.Level1)
{
    // A netlink receive queue overflow surfaces as POLLERR with sk_err=ENOBUFS, and only recv()
    // consumes that error. The listener must reach recv() and reconcile instead of treating
    // POLLERR as a fatal socket error that would end hot-plug tracking.
    // The guard keeps the singleton and the injected recv budget clean even when an assertion
    // aborts this case before the listener returns the descriptors.
    ManagerStateGuard guard;
    auto &watermark = WatermarkManager::GetInstance();
    int32_t pipeFds[2] = {-1, -1};
    ASSERT_EQ(pipe(pipeFds), 0);
    // the write end of a pipe whose read end is gone keeps reporting POLLERR
    close(pipeFds[0]);
    int32_t wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wake, 0);
    SetRecvErrorBudget(LINK_ERROR_RECV_TIMES);
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.listenerFd_ = pipeFds[1];
    watermark.linkFd_ = pipeFds[1];
    watermark.wakeFd_ = wake;

    std::atomic<bool> done{false};
    std::thread listener([&watermark, &done, fd = pipeFds[1], wake]() {
        watermark.ListenLinkEvent(fd, wake, watermark.generation_);
        done = true;
    });
    listener.join();

    // every POLLERR must be drained through recv(); the real recv() then reports ENOTSOCK for the
    // pipe and ends the loop, so the recovery path ran before the listener left
    EXPECT_TRUE(done.load());
    EXPECT_EQ(GetRecvErrorBudget(), 0);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
}

HWTEST_F(WatermarkManagerInitTest, IsEthernetTypeContentTest001, TestSize.Level1)
{
    EXPECT_TRUE(IsEthernetTypeContent("1\n"));
    EXPECT_FALSE(IsEthernetTypeContent("65534\n"));
    EXPECT_FALSE(IsEthernetTypeContent("512\n"));
    EXPECT_TRUE(IsEthernetTypeContent("abc"));
    EXPECT_TRUE(IsEthernetTypeContent(""));
    EXPECT_TRUE(IsEthernetTypeContent(nullptr));
}

HWTEST_F(WatermarkManagerInitTest, AttachAllInterfacesSkipsNonEthernetTest001, TestSize.Level1)
{
    ManagerStateGuard guard;
    g_initTestFlags = INIT_TEST_FLAG_FAKE_IFINDEX;
    auto &watermark = WatermarkManager::GetInstance();
    int32_t progFd = open("/dev/null", O_RDONLY);
    ASSERT_GE(progFd, 0);
    watermark.ready_ = true;
    watermark.stopped_ = false;
    watermark.progFd_ = progFd;
    watermark.interfaceTypeChecker_ = [](const char *ifName) { return strcmp(ifName, "wm0") != 0; };
    EXPECT_EQ(watermark.AttachAllInterfaces(), 0);

    watermark.interfaceTypeChecker_ = [](const char *) { return true; };
    EXPECT_EQ(watermark.AttachAllInterfaces(), 1);
    watermark.DetachAllInterfaces();
}
} // namespace NetManagerStandard
} // namespace OHOS
