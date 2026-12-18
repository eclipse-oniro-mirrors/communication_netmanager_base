/*
 * Copyright (c) 2026 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <gtest/gtest.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <mutex>
#include <string>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

// UT needs access to the private state to exercise branches that are otherwise impossible
// without a real bpf map (e.g. SetMark after Init but UpdateMap failure, Stop with linkFd).
// The access change is done on the test side, the production header keeps a plain private: section.
#ifdef GTEST_API_
#define private public
#define protected public
#endif

#include "bpf_path.h"
#include "watermark_manager.h"

namespace OHOS {
namespace NetManagerStandard {
using namespace testing::ext;

namespace {
// mirrors the Stop() wait budget: a working wake-up must not burn the whole budget
constexpr int64_t STOP_WAIT_BUDGET_MS = 500;
// lets the listener thread reach poll() before Stop() is called
constexpr int64_t LISTENER_STARTUP_WAIT_MS = 50;
// polling granularity while waiting for the listener thread to leave its loop
constexpr int64_t LISTENER_EXIT_POLL_STEP_MS = 10;
// payload used to unblock a listener that Stop() should have woken up already
constexpr char LISTENER_UNBLOCK_BYTE = 'x';
// opt-in switch for the case that drives the real tc filter on a device
constexpr const char *WATERMARK_REAL_TC_TEST_ENV = "WATERMARK_TEST_REAL_TC";
} // namespace

class WatermarkManagerTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
};

void WatermarkManagerTest::SetUpTestCase() {}

void WatermarkManagerTest::TearDownTestCase() {}

void WatermarkManagerTest::SetUp() {}

void WatermarkManagerTest::TearDown() {}

HWTEST_F(WatermarkManagerTest, SetMarkInvalidTest001, TestSize.Level1)
{
    // Out of the closed range [NETWORK_WATER_MARK_MIN, NETWORK_WATER_MARK_DISABLED] is rejected
    // before touching the bpf map. Both below-minus and above-disabled must fail, and a rejected
    // value must not change the manager state.
    auto &watermark = WatermarkManager::GetInstance();
    bool readyBefore = watermark.ready_.load();
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MIN - 1), -1);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_DISABLED + 1), -1);
    EXPECT_EQ(watermark.SetMark(INT32_MAX), -1);
    EXPECT_EQ(watermark.SetMark(INT32_MIN), -1);
    EXPECT_EQ(watermark.ready_.load(), readyBefore);
}

HWTEST_F(WatermarkManagerTest, SetMarkNotReadyTest001, TestSize.Level1)
{
    // Init() is never called in this test binary, so the parameter-valid path stops at !ready_ for
    // every value inside the accepted range.
    auto &watermark = WatermarkManager::GetInstance();
    watermark.ready_ = false;
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MIN), -1);
    EXPECT_EQ(watermark.SetMark(5), -1);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MAX), -1);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_DISABLED), -1);
    EXPECT_FALSE(watermark.ready_);
}

HWTEST_F(WatermarkManagerTest, StopWithoutInitTest001, TestSize.Level1)
{
    // Stop() on a non-initialized instance must be a safe no-op, and GetInstance stays a stable
    // singleton even after an unused Stop call.
    auto &watermark = WatermarkManager::GetInstance();
    EXPECT_EQ(&watermark, &WatermarkManager::GetInstance());
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MAX), -1);
}

HWTEST_F(WatermarkManagerTest, SetMarkRangeBoundaryTest001, TestSize.Level1)
{
    // Every valid mark must be accepted by the range check even when bpf is not ready.
    auto &watermark = WatermarkManager::GetInstance();
    for (int32_t mark = NETWORK_WATER_MARK_MIN; mark <= NETWORK_WATER_MARK_DISABLED; ++mark) {
        EXPECT_EQ(watermark.SetMark(mark), -1);
    }
}

HWTEST_F(WatermarkManagerTest, SetMarkUpdateMapFailureTest001, TestSize.Level1)
{
    // ready_ is true but the map fd is invalid: SetMark must report failure instead of crashing.
    auto &watermark = WatermarkManager::GetInstance();
    watermark.ready_ = true;
    watermark.mapFd_ = -1;
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MAX), -1);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_DISABLED), -1);
    watermark.ready_ = false;
}

HWTEST_F(WatermarkManagerTest, SetMarkUpdateBpfMapFailTest001, TestSize.Level1)
{
    // A descriptor that is not a bpf map makes the map write itself fail (the fd check passes).
    auto &watermark = WatermarkManager::GetInstance();
    int32_t fd = open("/dev/null", O_RDONLY);
    ASSERT_GE(fd, 0);
    watermark.ready_ = true;
    watermark.mapFd_ = fd;
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MAX), -1);
    watermark.ready_ = false;
    watermark.mapFd_ = -1;
    close(fd);
}

HWTEST_F(WatermarkManagerTest, StopTwiceTest001, TestSize.Level1)
{
    // Repeated Stop() must stay idempotent and leave the manager not ready.
    auto &watermark = WatermarkManager::GetInstance();
    watermark.Stop();
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_MAX), -1);
}

HWTEST_F(WatermarkManagerTest, AttachAllInterfacesNotReadyTest001, TestSize.Level1)
{
    // The guard must reject the attach sweep when the manager is not ready, even when a program fd
    // is present, and the case must leave the singleton with the program fd cleared.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t fd = open("/dev/null", O_RDONLY);
    ASSERT_GE(fd, 0);
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.progFd_ = fd;
    EXPECT_EQ(watermark.AttachAllInterfaces(), 0);
    watermark.progFd_ = -1;
    close(fd);
}

HWTEST_F(WatermarkManagerTest, AttachAllInterfacesNoProgTest001, TestSize.Level1)
{
    // Without a pinned program fd there is nothing to attach, the sweep is a safe no-op.
    auto &watermark = WatermarkManager::GetInstance();
    watermark.ready_ = true;
    watermark.progFd_ = -1;
    watermark.stopped_ = false;
    EXPECT_EQ(watermark.AttachAllInterfaces(), 0);
    watermark.ready_ = false;
}

HWTEST_F(WatermarkManagerTest, AttachAllInterfacesStoppedTest001, TestSize.Level1)
{
    // Once stopping, a pending link event must not re-attach the program. A non-negative fd that
    // is not a bpf program (here /dev/null) lets us exercise the stopped_ guard without touching
    // tc, avoiding real fds like stdin(0) that could be misused by accident.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t fd = open("/dev/null", O_RDONLY);
    ASSERT_GE(fd, 0);
    watermark.ready_ = true;
    watermark.progFd_ = fd;
    watermark.stopped_ = true;
    EXPECT_EQ(watermark.AttachAllInterfaces(), 0);
    watermark.ready_ = false;
    watermark.progFd_ = -1;
    close(fd);
}

HWTEST_F(WatermarkManagerTest, StopReadyWithoutFdsTest001, TestSize.Level1)
{
    // A ready manager without any valid descriptor must still be stopped cleanly. Direct detach
    // without any previous attach is also a safe no-op (lo is skipped, tc errors are ignored).
    auto &watermark = WatermarkManager::GetInstance();
    watermark.ready_ = true;
    watermark.mapFd_ = -1;
    watermark.progFd_ = -1;
    watermark.linkFd_ = -1;
    watermark.listenerFd_ = -1;
    watermark.DetachAllInterfaces();
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
    EXPECT_EQ(watermark.SetMark(NETWORK_WATER_MARK_DISABLED), -1);
}

HWTEST_F(WatermarkManagerTest, StopWithLinkFdTest001, TestSize.Level1)
{
    // Stop must shut the netlink socket down and drop it from linkFd_ before returning.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.listenerFd_ = -1;
    watermark.linkFd_ = fds[0];
    watermark.Stop();
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_TRUE(watermark.stopped_.load());
    // Stop leaves the descriptor to the listener, which does not exist in this case.
    close(fds[0]);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerTest, StopListenerPendingTest001, TestSize.Level1)
{
    // A listener that never exits must not make Stop close a descriptor it may still be using.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    watermark.ready_ = false;
    watermark.listenerFd_ = fds[0];
    watermark.linkFd_ = fds[0];
    watermark.Stop();
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    watermark.listenerFd_ = -1;
    close(fds[0]);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerTest, AttachInterfaceNoProgTest001, TestSize.Level1)
{
    // AttachInterface must fail for an unresolvable name (ifindex guard), and also when the
    // tc attach has nothing to pin because progFd_ is missing — both paths must return non-zero.
    auto &watermark = WatermarkManager::GetInstance();
    EXPECT_EQ(watermark.AttachInterface("nm_wm_not_exist0"), -1);
    watermark.ready_ = true;
    watermark.stopped_ = false;
    watermark.progFd_ = -1;
    EXPECT_NE(watermark.AttachInterface("lo"), 0);
    // No detach sweep here: DetachAllInterfaces() walks every real interface of the board and each
    // bpf_tc_detach() failure floods the kernel log. The sweep itself is covered by
    // StopReadyWithoutFdsTest001 and by Stop().
    watermark.progFd_ = -1;
    watermark.ready_ = false;
}

HWTEST_F(WatermarkManagerTest, ListenLinkEventTest001, TestSize.Level1)
{
    // A RTM_NEWLINK event triggers an attach sweep, and the listener leaves on the Stop signal.
    // A drained AF_UNIX datagram socket reports no further events, so the wake fd is the only way
    // to end the loop and the case must not rely on an EOF from the link socket.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wake, 0);
    struct nlmsghdr header = {};
    header.nlmsg_len = NLMSG_LENGTH(0);
    header.nlmsg_type = RTM_NEWLINK;
    ASSERT_EQ(write(fds[1], &header, header.nlmsg_len), static_cast<ssize_t>(header.nlmsg_len));

    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.listenerFd_ = fds[0];
    watermark.linkFd_ = fds[0];
    watermark.wakeFd_ = wake;
    std::thread listener([&watermark, fd = fds[0], wake]() {
        watermark.ListenLinkEvent(fd, wake, watermark.generation_);
    });
    // give the listener time to consume the queued link event before it is asked to stop
    std::this_thread::sleep_for(std::chrono::milliseconds(LISTENER_STARTUP_WAIT_MS));
    watermark.stopped_ = true;
    uint64_t token = 1;
    ASSERT_EQ(write(wake, &token, sizeof(token)), static_cast<ssize_t>(sizeof(token)));
    listener.join();

    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerTest, ListenerGenerationOwnershipTest001, TestSize.Level1)
{
    // An old listener that exits after a Stop->Start cycle must not clear the new generation's
    // state nor close the new generation's socket.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t oldFds[2] = {-1, -1};
    int32_t newFds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, oldFds), 0);
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, newFds), 0);
    int32_t oldWake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    int32_t newWake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(oldWake, 0);
    ASSERT_GE(newWake, 0);
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.linkFd_ = oldFds[0];
    watermark.listenerFd_ = oldFds[0];
    watermark.wakeFd_ = oldWake;

    std::thread oldListener([&watermark, fd = oldFds[0], wakeFd = oldWake]() {
        errno = 0;
        watermark.ListenLinkEvent(fd, wakeFd, watermark.generation_);
    });
    // the restarted manager publishes the new generation while the old listener may still run
    watermark.linkFd_ = newFds[0];
    watermark.listenerFd_ = newFds[0];
    watermark.wakeFd_ = newWake;
    watermark.stopped_ = false;
    ASSERT_EQ(shutdown(oldFds[1], SHUT_WR), 0);
    oldListener.join();

    EXPECT_EQ(watermark.listenerFd_.load(), newFds[0]);
    EXPECT_EQ(watermark.linkFd_.load(), newFds[0]);
    // the old generation may only close its own wake fd, never the new generation's
    EXPECT_EQ(watermark.wakeFd_.load(), newWake);
    EXPECT_GE(fcntl(newWake, F_GETFD), 0);
    EXPECT_EQ(fcntl(oldWake, F_GETFD), -1);
    EXPECT_GE(fcntl(newFds[0], F_GETFD), 0);
    EXPECT_EQ(fcntl(oldFds[0], F_GETFD), -1);

    watermark.listenerFd_ = -1;
    watermark.linkFd_ = -1;
    watermark.wakeFd_ = -1;
    close(newFds[0]);
    close(newFds[1]);
    close(oldFds[1]);
    close(newWake);
}

HWTEST_F(WatermarkManagerTest, StopWakesListenerTest001, TestSize.Level1)
{
    // netlink ignores shutdown(), so Stop must wake the listener through its eventfd instead of
    // always falling through the full wait.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.linkFd_ = fds[0];
    watermark.listenerFd_ = fds[0];
    watermark.wakeFd_ = wakeFd;

    std::thread listener([&watermark, fd = fds[0], wakeFd]() {
        watermark.ListenLinkEvent(fd, wakeFd, watermark.generation_);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(LISTENER_STARTUP_WAIT_MS));
    auto begin = std::chrono::steady_clock::now();
    watermark.Stop();
    auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
    // If the wake-up path regressed, unblock the listener so this case fails instead of hanging.
    // MSG_NOSIGNAL is mandatory here: Stop() waits for the listener to leave, and the listener closes
    // its end of the socket before that, so a plain write() would raise SIGPIPE and kill the whole
    // test process instead of just failing this case.
    (void)send(fds[1], &LISTENER_UNBLOCK_BYTE, sizeof(LISTENER_UNBLOCK_BYTE), MSG_NOSIGNAL);
    listener.join();

    EXPECT_LT(elapsedMs, STOP_WAIT_BUDGET_MS);
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
    EXPECT_EQ(fcntl(fds[0], F_GETFD), -1);
    EXPECT_EQ(fcntl(wakeFd, F_GETFD), -1);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerTest, StopBeforeListenerStartsTest001, TestSize.Level1)
{
    // A fast Stop() can clear wakeFd_ before the ffrt task runs. The late listener still owns the
    // wake fd by value, so it must close it instead of leaking one eventfd per stop.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.linkFd_ = fds[0];
    watermark.listenerFd_ = fds[0];
    watermark.wakeFd_ = wakeFd;

    watermark.Stop();
    // the listener task only starts now, after Stop already exchanged wakeFd_ to -1
    watermark.ListenLinkEvent(fds[0], wakeFd, watermark.generation_);

    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
    EXPECT_EQ(fcntl(wakeFd, F_GETFD), -1);
    EXPECT_EQ(fcntl(fds[0], F_GETFD), -1);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerTest, DeadWakeFdTest001, TestSize.Level1)
{
    // poll() keeps reporting POLLNVAL for a closed wake fd. The listener must leave the loop
    // instead of spinning at 100% CPU.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.linkFd_ = fds[0];
    watermark.listenerFd_ = fds[0];
    close(wakeFd);

    std::atomic<bool> done{false};
    std::thread listener([&watermark, &done, fd = fds[0], wakeFd]() {
        watermark.ListenLinkEvent(fd, wakeFd, watermark.generation_);
        done = true;
    });
    auto begin = std::chrono::steady_clock::now();
    while (!done.load() && std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(STOP_WAIT_BUDGET_MS)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(LISTENER_EXIT_POLL_STEP_MS));
    }
    if (!done.load()) {
        // a regressed listener spins in poll(), so only shutting its own fd down ends the loop
        (void)shutdown(fds[0], SHUT_RDWR);
    }
    listener.join();

    EXPECT_TRUE(done.load());
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(fcntl(fds[0], F_GETFD), -1);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerTest, LinkFdInvalidTest001, TestSize.Level1)
{
    // A link socket closed underneath the listener is reported as POLLNVAL on every poll(); the
    // loop must leave and give the wake fd back instead of polling a descriptor it no longer owns.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    ASSERT_GE(wakeFd, 0);
    // the link fd is taken and released after the wake fd, so its number is not handed out again
    int32_t linkFd = open("/dev/null", O_RDONLY);
    ASSERT_GE(linkFd, 0);
    close(linkFd);
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.linkFd_ = linkFd;
    watermark.listenerFd_ = linkFd;
    watermark.wakeFd_ = wakeFd;

    std::atomic<bool> done{false};
    std::thread listener([&watermark, &done, fd = linkFd, wakeFd]() {
        watermark.ListenLinkEvent(fd, wakeFd, watermark.generation_);
        done = true;
    });
    auto begin = std::chrono::steady_clock::now();
    while (!done.load() && std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(STOP_WAIT_BUDGET_MS)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(LISTENER_EXIT_POLL_STEP_MS));
    }
    if (!done.load()) {
        // a regressed listener keeps polling on POLLNVAL, so wake it through the shared wake fd
        uint64_t token = 1;
        (void)write(wakeFd, &token, sizeof(token));
    }
    listener.join();

    EXPECT_TRUE(done.load());
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
}

HWTEST_F(WatermarkManagerTest, ListenerWithoutWakeFdTest001, TestSize.Level1)
{
    // Without a wake fd the listener polls a single descriptor. The EOF of the link socket must end
    // the loop and the release path must skip the missing wake fd instead of touching it.
    auto &watermark = WatermarkManager::GetInstance();
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_DGRAM, 0, fds), 0);
    // RTM_DELLINK must trigger the same reconcile as RTM_NEWLINK, so a hot-unplug is tracked too
    struct nlmsghdr header = {};
    header.nlmsg_len = NLMSG_LENGTH(0);
    header.nlmsg_type = RTM_DELLINK;
    ASSERT_EQ(write(fds[1], &header, header.nlmsg_len), static_cast<ssize_t>(header.nlmsg_len));
    // a truncated datagram must be skipped by the NLMSG_OK guard instead of being walked
    const char shortMsg = 's';
    ASSERT_EQ(write(fds[1], &shortMsg, sizeof(shortMsg)), static_cast<ssize_t>(sizeof(shortMsg)));
    watermark.ready_ = false;
    watermark.stopped_ = false;
    watermark.listenerFd_ = fds[0];
    watermark.linkFd_ = fds[0];
    watermark.wakeFd_ = -1;

    std::atomic<bool> done{false};
    std::thread listener([&watermark, &done, fd = fds[0]]() {
        watermark.ListenLinkEvent(fd, -1, watermark.generation_);
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(LISTENER_STARTUP_WAIT_MS));
    // closing the peer makes poll() report POLLIN and recv() return 0, which ends the loop
    ASSERT_EQ(shutdown(fds[1], SHUT_RDWR), 0);
    auto begin = std::chrono::steady_clock::now();
    while (!done.load() && std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(STOP_WAIT_BUDGET_MS)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(LISTENER_EXIT_POLL_STEP_MS));
    }
    if (!done.load()) {
        // a regressed loop must still be unblocked so the case fails instead of hanging
        watermark.stopped_ = true;
        (void)shutdown(fds[0], SHUT_RDWR);
    }
    listener.join();

    EXPECT_TRUE(done.load());
    EXPECT_EQ(watermark.listenerFd_.load(), -1);
    EXPECT_EQ(watermark.linkFd_.load(), -1);
    EXPECT_EQ(watermark.wakeFd_.load(), -1);
    EXPECT_EQ(fcntl(fds[0], F_GETFD), -1);
    close(fds[1]);
}

HWTEST_F(WatermarkManagerTest, InitStopRoundTripTest001, TestSize.Level1)
{
    // Init depends on the pinned bpf objects created by the netsysnative boot flow. The case also
    // runs on targets where bpf is unavailable (Init then reports failure), both paths must be safe.
    // On a device the real attach replaces the filter of the running netsysnative and Stop() then
    // removes it, so this case only runs when explicitly opted in.
    if (getenv(WATERMARK_REAL_TC_TEST_ENV) == nullptr) {
        return;
    }
    auto &watermark = WatermarkManager::GetInstance();
    watermark.ready_ = false;
    watermark.mapFd_ = -1;
    watermark.progFd_ = -1;
    watermark.linkFd_ = -1;
    if (access(WATERMARK_MAP_PATH, F_OK) != 0 || access(WATERMARK_PROG_PATH, F_OK) != 0) {
        return;
    }
    if (watermark.Init() != 0) {
        watermark.Stop();
        return;
    }
    EXPECT_TRUE(watermark.ready_);
    watermark.Stop();
    EXPECT_FALSE(watermark.ready_);
}
} // namespace NetManagerStandard
} // namespace OHOS
