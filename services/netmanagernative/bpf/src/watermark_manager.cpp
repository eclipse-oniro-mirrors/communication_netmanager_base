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

#include "watermark_manager.h"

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
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

#include <bpf.h>
#include <libbpf.h>

#include "bpf_path.h"
#include "ffrt_inner.h"
#include "netnative_log_wrapper.h"

namespace OHOS {
namespace NetManagerStandard {
namespace {
constexpr __u32 WATERMARK_MAP_KEY = 0;
constexpr __u32 WATERMARK_TC_HANDLE = 0x5754;
constexpr __u32 WATERMARK_TC_PRIORITY = 1;
constexpr int32_t WATERMARK_LINK_BUF_SIZE = 4096;
constexpr int32_t WATERMARK_LINK_RCVBUF_SIZE = 1 << 20;
// upper bound of the listener exit wait in Stop(), the condition variable ends the wait as soon as
// the listener leaves so this value is only a safety net for a stuck listener
constexpr int32_t WATERMARK_LISTENER_WAIT_MS = 500;
constexpr int32_t WATERMARK_POLL_LINK_INDEX = 0;
constexpr int32_t WATERMARK_POLL_WAKE_INDEX = 1;
constexpr int32_t WATERMARK_POLL_COUNT_WITH_WAKE = 2;
constexpr int32_t WATERMARK_POLL_COUNT_WITHOUT_WAKE = 1;
// WaitLinkEvent results: a link event is pending, Stop() signalled, a queued socket error must be
// drained, the wait must be repeated, or the listener must exit
constexpr int32_t WATERMARK_WAIT_LINK_ERROR = 2;
constexpr int32_t WATERMARK_WAIT_LINK_READY = 1;
constexpr int32_t WATERMARK_WAIT_STOPPED = 0;
constexpr int32_t WATERMARK_WAIT_EXIT = -1;
constexpr int32_t WATERMARK_WAIT_RETRY = -2;
constexpr uint64_t WATERMARK_WAKE_TOKEN = 1;

// ARPHRD_ETHER from <linux/if_arp.h>, kept as a constant so the parser has no magic number
constexpr long SYSFS_ARPHRD_ETHER = 1;

int32_t OpenPinnedObject(const char *path)
{
    int32_t fd = bpf_obj_get(path);
    if (fd < 0) {
        NETNATIVE_LOGE("watermark: open %{public}s failed, errno=%{public}d", path, errno);
        return -1;
    }
    return fd;
}

// Returns true only for Ethernet-like interfaces (ARPHRD_ETHER == 1). L3 interfaces such as
// tun/ppp/rmnet carry no ethernet header, so the watermark classifier must not be attached to them:
// the ether type read at offset 12 would land inside the IP payload and could be misparsed as a
// TCP header. The bpf-side version nibble check is the second line of defence.
bool IsEthernetInterface(const char *ifName)
{
    std::string path = std::string("/sys/class/net/") + ifName + "/type";
    // O_CLOEXEC keeps the same no-leak contract as the other descriptors of this file
    // (SOCK_CLOEXEC / EFD_CLOEXEC): without it a fork+exec in another thread could inherit the fd.
    int32_t fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        // cannot determine the type, fall back to attaching; the bpf version check still guards
        return true;
    }
    char buf[16] = {};
    ssize_t n = 0;
    // A signal may interrupt read(); retry instead of treating it as an unreadable type, otherwise
    // a spurious EINTR would fall into the fail-open branch and attach to a non-Ethernet device.
    do {
        n = read(fd, buf, sizeof(buf) - 1);
    } while (n < 0 && errno == EINTR);
    close(fd);
    if (n <= 0) {
        return true;
    }
    return IsEthernetTypeContent(buf);
}
} // namespace

bool IsEthernetTypeContent(const char *content)
{
    if (content == nullptr) {
        return true;
    }
    char *end = nullptr;
    long type = strtol(content, &end, 10);
    if (end == content) {
        // not a number: fail open and keep attaching, an unreadable type must not drop the feature
        return true;
    }
    return type == SYSFS_ARPHRD_ETHER;
}

WatermarkManager::WatermarkManager() : interfaceTypeChecker_(IsEthernetInterface)
{
}

namespace {

// Split out from WatermarkManager::Init() so Init stays under 50 nb-nc lines. The helper lives in
// the TU's anonymous namespace and is exercised transitively through InitStopRoundTripTest001 on
// targets where bpf pin objects exist.
int32_t CreateLinkSocket()
{
    int32_t fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0) {
        NETNATIVE_LOGW("watermark: create netlink socket failed, errno=%{public}d", errno);
        return -1;
    }
    // enlarge the receive buffer, otherwise a burst of link events is dropped by the kernel
    int32_t rcvBuf = WATERMARK_LINK_RCVBUF_SIZE;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &rcvBuf, sizeof(rcvBuf)) < 0 &&
        setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvBuf, sizeof(rcvBuf)) < 0) {
        NETNATIVE_LOGW("watermark: set netlink rcvbuf failed, errno=%{public}d", errno);
    }
    struct sockaddr_nl addr = {};
    addr.nl_family = AF_NETLINK;
    addr.nl_groups = RTMGRP_LINK;
    if (bind(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) < 0) {
        NETNATIVE_LOGE("watermark: bind netlink failed, errno=%{public}d", errno);
        close(fd);
        return -1;
    }
    return fd;
}

// netlink does not implement shutdown(), so a blocking recv() cannot be woken by Stop(). An eventfd
// gives Stop() a deterministic wake-up channel without adding a periodic poll timeout.
int32_t CreateWakeEvent()
{
    int32_t fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (fd < 0) {
        NETNATIVE_LOGW("watermark: create wake event failed, errno=%{public}d", errno);
    }
    return fd;
}

// One poll() wait. Returns WATERMARK_WAIT_RETRY when the descriptors must be polled again, either
// because the call was interrupted or because no handled event was reported, otherwise the result
// the listener loop acts on.
int32_t PollLinkEventOnce(struct pollfd *pollFds, int32_t pollCount, int32_t wakeFd)
{
    int32_t ready = poll(pollFds, static_cast<nfds_t>(pollCount), -1);
    if (ready < 0) {
        if (errno == EINTR) {
            return WATERMARK_WAIT_RETRY;
        }
        NETNATIVE_LOGE("watermark: poll netlink failed, errno=%{public}d", errno);
        return WATERMARK_WAIT_EXIT;
    }
    if (pollCount == WATERMARK_POLL_COUNT_WITH_WAKE && (pollFds[WATERMARK_POLL_WAKE_INDEX].revents & POLLIN) != 0) {
        uint64_t token = 0;
        (void)read(wakeFd, &token, sizeof(token));
        return WATERMARK_WAIT_STOPPED;
    }
    // a closed or broken wake fd is reported on every poll(): leaving it unhandled would spin
    if (pollCount == WATERMARK_POLL_COUNT_WITH_WAKE &&
        (pollFds[WATERMARK_POLL_WAKE_INDEX].revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
        NETNATIVE_LOGE("watermark: wake event is gone, revents=%{public}d", pollFds[WATERMARK_POLL_WAKE_INDEX].revents);
        return WATERMARK_WAIT_EXIT;
    }
    if ((pollFds[WATERMARK_POLL_LINK_INDEX].revents & POLLIN) != 0) {
        return WATERMARK_WAIT_LINK_READY;
    }
    int32_t linkEvents = pollFds[WATERMARK_POLL_LINK_INDEX].revents;
    if ((linkEvents & (POLLHUP | POLLNVAL)) != 0) {
        return WATERMARK_WAIT_EXIT;
    }
    if ((linkEvents & POLLERR) != 0) {
        // netlink reports a receive queue overflow as POLLERR with sk_err=ENOBUFS, and only recv()
        // consumes that error: hand it to the listener so it reconciles instead of exiting
        return WATERMARK_WAIT_LINK_ERROR;
    }
    return WATERMARK_WAIT_RETRY;
}

// Waits for a link event or the stop signal. Returns WATERMARK_WAIT_LINK_READY when the netlink
// socket is readable, WATERMARK_WAIT_STOPPED when Stop() signalled through the eventfd, and
// WATERMARK_WAIT_EXIT when the listener must exit.
int32_t WaitLinkEvent(int32_t fd, int32_t wakeFd)
{
    struct pollfd pollFds[WATERMARK_POLL_COUNT_WITH_WAKE] = {{fd, POLLIN, 0}, {wakeFd, POLLIN, 0}};
    int32_t pollCount = wakeFd >= 0 ? WATERMARK_POLL_COUNT_WITH_WAKE : WATERMARK_POLL_COUNT_WITHOUT_WAKE;
    int32_t result = PollLinkEventOnce(pollFds, pollCount, wakeFd);
    while (result == WATERMARK_WAIT_RETRY) {
        result = PollLinkEventOnce(pollFds, pollCount, wakeFd);
    }
    return result;
}
} // namespace

WatermarkManager &WatermarkManager::GetInstance()
{
    static WatermarkManager instance;
    return instance;
}

int32_t WatermarkManager::InitGeneration()
{
    // A new generation restores the last mark requested by the upper layer. Resetting to disabled
    // here would make the watermark silently disappear whenever netsysnative restarts.
    int32_t mapFd = OpenPinnedObject(WATERMARK_MAP_PATH);
    int32_t progFd = OpenPinnedObject(WATERMARK_PROG_PATH);
    if (mapFd < 0 || progFd < 0) {
        if (mapFd >= 0) {
            close(mapFd);
        }
        if (progFd >= 0) {
            close(progFd);
        }
        return -1;
    }

    std::lock_guard<ffrt::mutex> guard(mutex_);
    mapFd_ = mapFd;
    progFd_ = progFd;
    if (UpdateMap(lastMark_.load()) != 0) {
        NETNATIVE_LOGE("watermark: update map failed");
        ClosePinnedObjects();
        return -1;
    }

    linkFd_ = CreateLinkSocket();
    int32_t fd = linkFd_.load();
    if (fd < 0) {
        // creating the netlink socket failed: treat this as an Init failure so the caller does not
        // mistake a half-initialized generation for a working one (ready_ must not be published).
        NETNATIVE_LOGE("watermark: create link socket failed");
        ClosePinnedObjects();
        return -1;
    }
    // publish this generation before re-arming stopped_: an older listener must not touch it
    listenerFd_ = fd;
    // the wake fd is passed by value, so Stop() clearing the member cannot close another generation
    int32_t wakeFd = CreateWakeEvent();
    if (wakeFd < 0) {
        // without a wake fd Stop() cannot interrupt poll(): drop the socket instead of leaking a listener
        NETNATIVE_LOGE("watermark: no wake event, listener not started");
        close(fd);
        linkFd_ = -1;
        listenerFd_ = -1;
        ClosePinnedObjects();
        return -1;
    }
    wakeFd_ = wakeFd;
    stopped_ = false;
    ready_ = true;
    // the listener is identified by a monotonic generation number, never by its fd: fds are
    // recycled by the kernel and an fd based marker can be mistaken for a newer listener (ABA)
    uint64_t generation = ++generation_;
    {
        // reset the exit marker for this generation; 0 means the listener has not exited yet
        std::lock_guard<ffrt::mutex> exitLock(listenerExitMutex_);
        listenerExitedGeneration_ = 0;
    }
    ffrt::submit([this, fd, wakeFd, generation]() { ListenLinkEvent(fd, wakeFd, generation); });
    return 0;
}

// Caller must hold mutex_: the fds are cleared under the same lock that publishes them in
// InitGeneration(), so no other thread can observe or reuse a half cleared pair. close(-1) is
// avoided explicitly because it would only surface as a meaningless EBADF.
void WatermarkManager::ClosePinnedObjects()
{
    if (mapFd_ >= 0) {
        close(mapFd_);
        mapFd_ = -1;
    }
    if (progFd_ >= 0) {
        close(progFd_);
        progFd_ = -1;
    }
}

int32_t WatermarkManager::Init()
{
    // Init() is idempotent: re-initializing a ready manager would overwrite the pinned descriptors
    // with freshly opened ones and leak the previous fds, so a repeated call is a no-op.
    if (ready_) {
        return 0;
    }
    if (InitGeneration() != 0) {
        return -1;
    }

    int32_t attached = AttachAllInterfaces();
    if (attached <= 0) {
        // no interface at early boot is normal: the netlink listener attaches on later link events
        NETNATIVE_LOGW("watermark: no interface attached yet, waiting for link events");
    }
    NETNATIVE_LOGI("watermark: init done, mark=%{public}d, iface=%{public}d", lastMark_.load(), attached);
    return 0;
}

void WatermarkManager::Stop()
{
    // kept outside the shutdown block: the wait predicate below is bound to this generation
    int32_t fd = -1;
    uint64_t generation = 0;
    bool hadListener = false;
    {
        // shutdown() is serialized with the listener's exit, so it can never hit a descriptor
        // the listener has already closed and the kernel has already reused
        std::lock_guard<ffrt::mutex> guard(mutex_);
        stopped_ = true;
        generation = generation_;
        // take the fds out first so that the listener never touches a closed descriptor
        fd = linkFd_.exchange(-1);
        hadListener = (fd >= 0 || listenerFd_.load() >= 0);
        int32_t wakeFd = wakeFd_.exchange(-1);
        if (fd >= 0) {
            // kept for socket types that support shutdown(); netlink returns EOPNOTSUPP here
            shutdown(fd, SHUT_RDWR);
        }
        if (wakeFd >= 0) {
            // netlink has no shutdown(), so the eventfd is what actually wakes the blocking poll;
            // the listener stays the only owner that closes it
            uint64_t token = WATERMARK_WAKE_TOKEN;
            (void)write(wakeFd, &token, sizeof(token));
        }
    }
    // The listener reports its exit through a condition variable, so Stop() blocks until the
    // listener is really gone instead of burning a fixed sleep budget in the SA stop path. The
    // predicate is bound to this generation's number: a late exit from an older generation records
    // its own number, which can never equal the generation we are waiting on here.
    {
        std::unique_lock<ffrt::mutex> exitLock(listenerExitMutex_);
        if (!listenerExitCv_.wait_for(exitLock, std::chrono::milliseconds(WATERMARK_LISTENER_WAIT_MS),
            [this, generation, hadListener] { return !hadListener || listenerExitedGeneration_ == generation; })) {
            NETNATIVE_LOGW("watermark: listener not exited yet, fd left for listener to close");
        }
    }
    std::lock_guard<ffrt::mutex> guard(mutex_);
    if (!ready_) {
        return;
    }
    DetachAllInterfaces();
    ClosePinnedObjects();
    ready_ = false;
}

int32_t WatermarkManager::SetMark(int32_t mark)
{
    if (mark < NETWORK_WATER_MARK_MIN || mark > NETWORK_WATER_MARK_DISABLED) {
        NETNATIVE_LOGE("watermark: invalid mark %{public}d", mark);
        return -1;
    }

    {
        std::lock_guard<ffrt::mutex> guard(mutex_);
        if (!ready_) {
            NETNATIVE_LOGE("watermark: bpf not ready");
            return -1;
        }
        if (UpdateMap(mark) != 0) {
            NETNATIVE_LOGE("watermark: update map failed, mark=%{public}d", mark);
            return -1;
        }
        // remember the applied value so the next generation restores it instead of disabling
        lastMark_ = mark;
    }
    return 0;
}

int32_t WatermarkManager::UpdateMap(int32_t mark)
{
    if (mapFd_ < 0) {
        return -1;
    }
    int ncpus = libbpf_num_possible_cpus();
    if (ncpus <= 0) {
        NETNATIVE_LOGE("watermark: get cpu num failed");
        return -1;
    }
    // PERCPU_ARRAY value slot is rounded up to 8 bytes, update all per-cpu copies at once
    std::vector<uint64_t> values(static_cast<size_t>(ncpus), static_cast<uint64_t>(mark));
    __u32 key = WATERMARK_MAP_KEY;
    if (bpf_map_update_elem(mapFd_, &key, values.data(), BPF_ANY) != 0) {
        NETNATIVE_LOGE("watermark: bpf_map_update_elem failed, errno=%{public}d", errno);
        return -1;
    }
    return 0;
}

int32_t WatermarkManager::AttachAllInterfaces()
{
    std::lock_guard<ffrt::mutex> guard(mutex_);
    if (!ready_ || progFd_ < 0 || stopped_) {
        return 0;
    }
    struct if_nameindex *ifaces = if_nameindex();
    if (ifaces == nullptr) {
        return 0;
    }
    int32_t attached = 0;
    for (struct if_nameindex *it = ifaces; it->if_index != 0 && it->if_name != nullptr; it++) {
        if (strcmp(it->if_name, "lo") == 0) {
            continue;
        }
        // L3 interfaces (tun/ppp/rmnet) have no ethernet header, attaching would misparse payloads.
        // An empty checker falls back to attaching, the bpf-side version check is the second defence.
        if (interfaceTypeChecker_ && !interfaceTypeChecker_(it->if_name)) {
            continue;
        }
        if (AttachInterface(it->if_name) == 0) {
            attached++;
        }
    }
    if_freenameindex(ifaces);
    return attached;
}

int32_t WatermarkManager::AttachInterface(const std::string &ifName)
{
    struct bpf_tc_hook hook = {};
    hook.sz = sizeof(hook);
    hook.ifindex = static_cast<int>(if_nametoindex(ifName.c_str()));
    hook.attach_point = BPF_TC_EGRESS;
    if (hook.ifindex <= 0) {
        return -1;
    }

    int ret = bpf_tc_hook_create(&hook);
    if (ret != 0 && ret != -EEXIST) {
        NETNATIVE_LOGE("watermark: clsact create on %{public}s failed, ret=%{public}d", ifName.c_str(), ret);
        return -1;
    }

    struct bpf_tc_opts opts = {};
    opts.sz = sizeof(opts);
    opts.prog_fd = progFd_;
    opts.handle = WATERMARK_TC_HANDLE;
    opts.priority = WATERMARK_TC_PRIORITY;
    opts.flags = BPF_TC_F_REPLACE;
    ret = bpf_tc_attach(&hook, &opts);
    if (ret != 0) {
        NETNATIVE_LOGE("watermark: attach on %{public}s failed, ret=%{public}d", ifName.c_str(), ret);
        return -1;
    }
    NETNATIVE_LOGI("watermark: attach on %{public}s success", ifName.c_str());
    return 0;
}

void WatermarkManager::DetachAllInterfaces()
{
    struct if_nameindex *ifaces = if_nameindex();
    if (ifaces == nullptr) {
        return;
    }
    for (struct if_nameindex *it = ifaces; it->if_index != 0 && it->if_name != nullptr; it++) {
        if (strcmp(it->if_name, "lo") == 0) {
            continue;
        }
        struct bpf_tc_hook hook = {};
        hook.sz = sizeof(hook);
        hook.ifindex = static_cast<int>(it->if_index);
        hook.attach_point = BPF_TC_EGRESS;
        struct bpf_tc_opts opts = {};
        opts.sz = sizeof(opts);
        opts.handle = WATERMARK_TC_HANDLE;
        opts.priority = WATERMARK_TC_PRIORITY;
        (void)bpf_tc_detach(&hook, &opts);
    }
    if_freenameindex(ifaces);
}

void WatermarkManager::ListenLinkEvent(int32_t fd, int32_t wakeFd, uint64_t generation)
{
    char buf[WATERMARK_LINK_BUF_SIZE] = {};
    while (!stopped_ && listenerFd_.load() == fd) {
        int32_t ready = WaitLinkEvent(fd, wakeFd);
        if (ready == WATERMARK_WAIT_STOPPED) {
            continue;
        }
        if (ready == WATERMARK_WAIT_EXIT) {
            break;
        }
        if (ready == WATERMARK_WAIT_LINK_ERROR) {
            // a queued socket error is consumed by recv(), which then reaches the ENOBUFS branch
            NETNATIVE_LOGW("watermark: netlink queued an error, draining it");
        }
        ssize_t len = recv(fd, buf, sizeof(buf), 0);
        if (len == 0) {
            // recv() returning 0 means EOF (peer closed); it does not set errno, so reading errno
            // here would act on a stale value left over from a previous call. Exit the listener.
            break;
        }
        if (len < 0) {
            if (stopped_ || errno == EBADF) {
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            if (errno == ENOBUFS) {
                // the kernel dropped link events because the queue overflowed; the socket is still usable.
                // Reconcile once and keep listening, never exit the listener because of a dropped burst.
                NETNATIVE_LOGW("watermark: netlink event dropped, errno=ENOBUFS, reconcile and continue");
                (void)AttachAllInterfaces();
                continue;
            }
            NETNATIVE_LOGE("watermark: netlink recv failed, errno=%{public}d", errno);
            break;
        }
        int remaining = static_cast<int>(len);
        for (struct nlmsghdr *nlh = reinterpret_cast<struct nlmsghdr *>(buf); NLMSG_OK(nlh, remaining);
             nlh = NLMSG_NEXT(nlh, remaining)) {
            if (nlh->nlmsg_type == RTM_NEWLINK || nlh->nlmsg_type == RTM_DELLINK) {
                (void)AttachAllInterfaces();
                break;
            }
        }
    }
    ReleaseLinkResources(fd, wakeFd);
    // the listener is the only producer of this notification, so Stop() can stop waiting as soon as
    // the descriptors are released instead of polling listenerFd_
    {
        std::lock_guard<ffrt::mutex> exitLock(listenerExitMutex_);
        // record the generation, not the fd: a recycled fd could alias a newer listener, while this
        // number is unique per InitGeneration() and can only ever match its own Stop(). The number
        // must never move backwards: a late exit of an older generation would otherwise overwrite
        // the fresh one and let Stop() of that generation wait out the full timeout.
        if (generation > listenerExitedGeneration_) {
            listenerExitedGeneration_ = generation;
        }
    }
    listenerExitCv_.notify_all();
}

void WatermarkManager::ReleaseLinkResources(int32_t fd, int32_t wakeFd)
{
    // only the generation that still owns listenerFd_ may clear linkFd_, and each CAS uses its own
    // expected copy so a failed swap can never redirect close() to another generation's fd.
    // wakeFd is created for this generation and passed in, so it is always safe to close here
    std::lock_guard<ffrt::mutex> guard(mutex_);
    int32_t owner = fd;
    if (listenerFd_.compare_exchange_strong(owner, -1)) {
        int32_t linkOwner = fd;
        linkFd_.compare_exchange_strong(linkOwner, -1);
    }
    if (wakeFd >= 0) {
        int32_t wakeOwner = wakeFd;
        wakeFd_.compare_exchange_strong(wakeOwner, -1);
        close(wakeFd);
    }
    close(fd);
}
} // namespace NetManagerStandard
} // namespace OHOS
