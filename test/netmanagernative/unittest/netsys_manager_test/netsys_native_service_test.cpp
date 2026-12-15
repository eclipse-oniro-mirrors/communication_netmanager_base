/*
 * Copyright (c) 2022-2024 Huawei Device Co., Ltd.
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

#include <algorithm>
#include <arpa/inet.h>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

#ifdef GTEST_API_
#define private public
#define protected public
#endif

#include "interface_manager.h"
#include "iptables_wrapper.h"
#include "netlink_socket_diag.cpp"
#include "netlink_socket_diag.h"
#include "netsys_controller.h"
#include "system_ability_definition.h"

#include "common_notify_callback_test.h"
#include "common_test_env_check.h"
#include "common_mock_netmanager_permission.h"
#include "bpf_path.h"
#include "dns_config_client.h"
#include "dns_param_cache.h"
#include "net_stats_constants.h"
#include "netsys_native_service.h"
#include "parameters.h"
#include "tproxy_socket_manager.h"
#ifdef FEATURE_NET_FIREWALL_ENABLE
#include "netfirewall_parcel.h"
#endif

namespace OHOS {
namespace NetsysNative {
namespace {
using namespace NetManagerStandard;
using namespace testing::ext;
static constexpr uint32_t TEST_UID = 1;
static constexpr uint64_t TEST_COOKIE = 1;
static constexpr uint32_t TEST_STATS_TYPE1 = 0;
constexpr const char *BOOTEVENT_NETSYSNATIVE_SERVICE_READY = "bootevent.netsysnative.ready";
#define DTEST_LOG std::cout << __func__ << ":" << __LINE__ << ":"
} // namespace

class NetsysNativeServiceTest : public testing::Test {
public:
    static void SetUpTestCase();
    static void TearDownTestCase();
    void SetUp();
    void TearDown();
    static inline auto instance_ = std::make_shared<NetsysNativeService>(COMM_NETSYS_NATIVE_SYS_ABILITY_ID);
};

void NetsysNativeServiceTest::SetUpTestCase() {}

void NetsysNativeServiceTest::TearDownTestCase() {}

void NetsysNativeServiceTest::SetUp() {}

void NetsysNativeServiceTest::TearDown() {}

namespace {
bool g_isolateDnsFamilyNetwork = false;
}

extern "C" int32_t RealClearRouteInfo(uint16_t, uint32_t)
    __asm__("__real__ZN4OHOS3nmd14ClearRouteInfoEtj");
extern "C" int32_t WrapClearRouteInfo(uint16_t, uint32_t)
    __asm__("__wrap__ZN4OHOS3nmd14ClearRouteInfoEtj");
extern "C" int32_t RealSendNetlinkMsg(nlmsghdr *, uint32_t, bool)
    __asm__("__real__ZN4OHOS3nmd22SendNetlinkMsgToKernelEP8nlmsghdrjb");
extern "C" int32_t WrapSendNetlinkMsg(nlmsghdr *, uint32_t, bool)
    __asm__("__wrap__ZN4OHOS3nmd22SendNetlinkMsgToKernelEP8nlmsghdrjb");

int32_t WrapClearRouteInfo(uint16_t type, uint32_t table)
{
    return g_isolateDnsFamilyNetwork ? 0 : RealClearRouteInfo(type, table);
}

int32_t WrapSendNetlinkMsg(nlmsghdr *message, uint32_t table, bool needAck)
{
    return g_isolateDnsFamilyNetwork ? 0 : RealSendNetlinkMsg(message, table, needAck);
}

#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
namespace {
enum WatermarkSetMarkMode {
    WATERMARK_SET_MARK_REAL = 0,
    WATERMARK_SET_MARK_FAIL,
    WATERMARK_SET_MARK_OK,
};
int g_watermarkSetMarkMode = WATERMARK_SET_MARK_REAL;
// WatermarkManager::Init() is injected the same way: the real call opens the pinned bpf objects and
// attaches the program to every interface of the device, so no unit test may reach it.
enum WatermarkInitMode {
    WATERMARK_INIT_REAL = 0,
    WATERMARK_INIT_OK,
    WATERMARK_INIT_FAIL,
};
int g_watermarkInitMode = WATERMARK_INIT_REAL;
// number of WatermarkManager::Init() calls, lets a case assert that the service skipped it
int32_t g_watermarkInitCalls = 0;
} // namespace

// Lets the tests drive WatermarkManager::SetMark() without a real bpf map: the service is linked
// into this binary, so wrapping its watermark call only affects this test process.
extern "C" int32_t RealWatermarkSetMark(OHOS::NetManagerStandard::WatermarkManager *manager, int32_t mark) __asm__(
    "__real__ZN4OHOS18NetManagerStandard16WatermarkManager7SetMarkEi");
extern "C" int32_t WrapWatermarkSetMark(OHOS::NetManagerStandard::WatermarkManager *manager, int32_t mark) __asm__(
    "__wrap__ZN4OHOS18NetManagerStandard16WatermarkManager7SetMarkEi");

// Same idea for Init(): the real one opens the pinned bpf objects and attaches the program to every
// interface of the device, which a unit test must never do.
extern "C" int32_t RealWatermarkInit(OHOS::NetManagerStandard::WatermarkManager *manager) __asm__(
    "__real__ZN4OHOS18NetManagerStandard16WatermarkManager4InitEv");
extern "C" int32_t WrapWatermarkInit(OHOS::NetManagerStandard::WatermarkManager *manager) __asm__(
    "__wrap__ZN4OHOS18NetManagerStandard16WatermarkManager4InitEv");

int32_t WrapWatermarkInit(OHOS::NetManagerStandard::WatermarkManager *manager)
{
    ++g_watermarkInitCalls;
    if (g_watermarkInitMode == WATERMARK_INIT_FAIL) {
        return -1;
    }
    if (g_watermarkInitMode == WATERMARK_INIT_OK) {
        return 0;
    }
    return RealWatermarkInit(manager);
}

// The call counter is reset per case so "the service skipped the watermark" can be asserted.
void ResetWatermarkInitCalls()
{
    g_watermarkInitCalls = 0;
}

int32_t GetWatermarkInitCalls()
{
    return g_watermarkInitCalls;
}

int32_t WrapWatermarkSetMark(OHOS::NetManagerStandard::WatermarkManager *manager, int32_t mark)
{
    if (g_watermarkSetMarkMode == WATERMARK_SET_MARK_FAIL) {
        return -1;
    }
    if (g_watermarkSetMarkMode == WATERMARK_SET_MARK_OK) {
        return 0;
    }
    return RealWatermarkSetMark(manager, mark);
}
#endif // FEATURE_NETWORK_WATERMARK_ENABLE

namespace {
bool g_failElfLoad = false;
} // namespace

// ElfLoader calls setrlimit() first while loading /system/etc/bpf/netsys.o; failing it lets the
// tests exercise the LoadElf() failure branch of NetsysNativeService::Init().
extern "C" int32_t RealSetRlimit(int resource, const void *rlim) __asm__("__real_setrlimit");
extern "C" int32_t WrapSetRlimit(int resource, const void *rlim) __asm__("__wrap_setrlimit");

int32_t WrapSetRlimit(int resource, const void *rlim)
{
    if (g_failElfLoad) {
        return -1;
    }
    return RealSetRlimit(resource, rlim);
}

class NetsysDnsFamilyServiceTest : public testing::Test {
public:
    void SetUp() override
    {
        // Suppress unrelated kernel operations during native-manager construction/destruction.
        g_isolateDnsFamilyNetwork = true;
        auto &iptables = nmd::IptablesWrapper::GetInstance();
        savedIpv4Access = iptables->isIptablesSystemAccess_;
        savedIpv6Access = iptables->isIp6tablesSystemAccess_;
        iptables->isIptablesSystemAccess_ = false;
        iptables->isIp6tablesSystemAccess_ = false;
        ASSERT_EQ(nmd::DnsParamCache::GetInstance().CreateCacheForNet(testNetId), 0);
    }

    void TearDown() override
    {
        service.netsysService_.reset();
        nmd::DnsParamCache::GetInstance().DestroyNetworkCache(testNetId);
        auto &iptables = nmd::IptablesWrapper::GetInstance();
        iptables->isIptablesSystemAccess_ = savedIpv4Access;
        iptables->isIp6tablesSystemAccess_ = savedIpv6Access;
        g_isolateDnsFamilyNetwork = false;
    }

    static constexpr uint16_t testNetId = 60124;
    NetsysNativeService service;
    bool savedIpv4Access = false;
    bool savedIpv6Access = false;
};

HWTEST_F(NetsysDnsFamilyServiceTest, NullNativeService, TestSize.Level1)
{
    ASSERT_EQ(service.netsysService_, nullptr);
    EXPECT_EQ(service.SetNetworkDnsFamilyCapability(testNetId, true, true), NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetsysDnsFamilyServiceTest, BooleanCombinationsReachCache, TestSize.Level1)
{
    service.netsysService_ = std::make_unique<nmd::NetManagerNative>();
    auto &cache = nmd::DnsParamCache::GetInstance();
    for (bool ipv4 : {false, true}) {
        for (bool ipv6 : {false, true}) {
            EXPECT_EQ(service.SetNetworkDnsFamilyCapability(testNetId, ipv4, ipv6), NETMANAGER_SUCCESS);
            EXPECT_EQ(cache.IsIpv4Enable(testNetId), ipv4);
            EXPECT_EQ(cache.IsIpv6Enable(testNetId), ipv6);
        }
    }
}

HWTEST_F(NetsysDnsFamilyServiceTest, MissingNetworkErrorPropagates, TestSize.Level1)
{
    service.netsysService_ = std::make_unique<nmd::NetManagerNative>();
    ASSERT_EQ(nmd::DnsParamCache::GetInstance().DestroyNetworkCache(testNetId), 0);
    EXPECT_EQ(service.SetNetworkDnsFamilyCapability(testNetId, true, true), -ENOENT);
}

HWTEST_F(NetsysNativeServiceTest, DumpTest001, TestSize.Level1)
{
    NetsysNativeService service;
    service.state_ = NetsysNativeService::ServiceRunningState::STATE_RUNNING;
    service.OnStart();
    instance_->Init();
    int32_t testFd = 11;
    int32_t ret = instance_->Dump(testFd, {});
    EXPECT_LE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, MarkBooteventReadyTest001, TestSize.Level1)
{
    OHOS::system::SetParameter(BOOTEVENT_NETSYSNATIVE_SERVICE_READY, "false");
    instance_->MarkBooteventReady();
    EXPECT_TRUE(OHOS::system::GetBoolParameter(BOOTEVENT_NETSYSNATIVE_SERVICE_READY, false));
}

HWTEST_F(NetsysNativeServiceTest, MarkBooteventReadyTest002, TestSize.Level1)
{
    OHOS::system::SetParameter(BOOTEVENT_NETSYSNATIVE_SERVICE_READY, "true");
    instance_->MarkBooteventReady();
    EXPECT_TRUE(OHOS::system::GetBoolParameter(BOOTEVENT_NETSYSNATIVE_SERVICE_READY, false));
}

HWTEST_F(NetsysNativeServiceTest, SetResolverConfigTest001, TestSize.Level1)
{
    uint16_t testNetId = 154;
    uint16_t baseTimeoutMsec = 200;
    uint8_t retryCount = 3;
    // SetResolverConfig returns -ENOENT for a netId without a resolver cache, so create
    // (and afterwards destroy) the cache for this test's own netId to make it deterministic.
    instance_->CreateNetworkCache(testNetId);
    int32_t ret = instance_->SetResolverConfig(testNetId, baseTimeoutMsec, retryCount, {}, {});
    EXPECT_EQ(ret, 0);
    instance_->DestroyNetworkCache(testNetId);
}

HWTEST_F(NetsysNativeServiceTest, GetResolverConfigTest001, TestSize.Level1)
{
    uint16_t testNetId = 154;
    uint16_t baseTimeoutMsec = 200;
    uint8_t retryCount = 3;
    std::vector<std::string> servers;
    std::vector<std::string> domains;
    // GetResolverConfig returns -ENOENT for a netId without a resolver cache, so create
    // (and afterwards destroy) the cache for this test's own netId to make it deterministic.
    instance_->CreateNetworkCache(testNetId);
    int32_t ret = instance_->GetResolverConfig(testNetId, servers, domains, baseTimeoutMsec, retryCount);
    EXPECT_EQ(ret, 0);
    instance_->DestroyNetworkCache(testNetId);
}

HWTEST_F(NetsysNativeServiceTest, CreateNetworkCacheTest001, TestSize.Level1)
{
    uint16_t testNetId = 154;
    int32_t ret = instance_->CreateNetworkCache(testNetId);
    EXPECT_EQ(ret, 0);
}

HWTEST_F(NetsysNativeServiceTest, DestroyNetworkCacheTest001, TestSize.Level1)
{
    uint16_t testNetId = 154;
    int32_t ret = instance_->DestroyNetworkCache(testNetId);
    EXPECT_LE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NetworkAddRouteTest001, TestSize.Level1)
{
    uint16_t testNetId = 154;
    std::string interfaceName = "eth1";
    std::string destination = "";
    std::string nextHop = "";
    int32_t ret = instance_->NetworkAddRoute(testNetId, interfaceName, destination, nextHop);
    EXPECT_LE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NetworkAddRouteParcelTest001, TestSize.Level1)
{
    uint16_t testNetId = 154;
    RouteInfoParcel routeInfo;
    int32_t ret = instance_->NetworkAddRouteParcel(testNetId, routeInfo);
    EXPECT_LE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NetworkRemoveRouteParcelTest001, TestSize.Level1)
{
    uint16_t testNetId = 154;
    RouteInfoParcel routeInfo;
    int32_t ret = instance_->NetworkRemoveRouteParcel(testNetId, routeInfo);
    EXPECT_LE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NetworkSetDefaultTest001, TestSize.Level1)
{
    uint16_t testNetId = 154;
    int32_t ret = instance_->NetworkSetDefault(testNetId);
    EXPECT_GE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NetworkGetDefaultTest001, TestSize.Level1)
{
    int32_t ret = instance_->NetworkGetDefault();
    EXPECT_LE(ret, 154);
}

HWTEST_F(NetsysNativeServiceTest, NetworkClearDefaultTest001, TestSize.Level1)
{
    int32_t ret = instance_->NetworkClearDefault();
    EXPECT_LE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, GetProcSysNetTest001, TestSize.Level1)
{
    int32_t ipversion = 45;
    int32_t which = 14;
    std::string ifname = "testifname";
    std::string paramete = "testparamete";
    std::string value = "testvalue";
    int32_t ret = instance_->GetProcSysNet(ipversion, which, ifname, paramete, value);
    EXPECT_LE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetProcSysNetTest001, TestSize.Level1)
{
    int32_t ipversion = 45;
    int32_t which = 14;
    std::string ifname = "testifname";
    std::string paramete = "testparamete";
    std::string value = "testvalue";
    int32_t ret = instance_->SetProcSysNet(ipversion, which, ifname, paramete, value);
    EXPECT_LE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetInterfaceMtu001, TestSize.Level1)
{
    std::string testName = "test0";
    int32_t mtu = 1500;
    int32_t ret = instance_->SetInterfaceMtu(testName, mtu);
    EXPECT_NE(ret, 0);
    std::string eth0Name = "eth0";
    std::vector<std::string> ifaceList;
    instance_->InterfaceGetList(ifaceList);
    bool eth0NotExist = std::find(ifaceList.begin(), ifaceList.end(), eth0Name) == ifaceList.end();
    ASSERT_NE(eth0NotExist, true);
    ret = instance_->SetInterfaceMtu(eth0Name, mtu);
    EXPECT_EQ(ret, 0);
}

HWTEST_F(NetsysNativeServiceTest, SetTcpBufferSizes001, TestSize.Level1)
{
    std::string tcpBufferSizes = "524288,1048576,2097152,262144,524288,1048576";
    int32_t ret = instance_->SetTcpBufferSizes(tcpBufferSizes);
    EXPECT_EQ(ret, 0);
}

HWTEST_F(NetsysNativeServiceTest, GetInterfaceMtu001, TestSize.Level1)
{
    std::string testName = "test0";
    int32_t ret = instance_->GetInterfaceMtu(testName);
    EXPECT_NE(ret, 0);
    std::string eth0Name = "eth0";
    ret = instance_->GetInterfaceMtu(eth0Name);
    EXPECT_NE(ret, 0);
}

HWTEST_F(NetsysNativeServiceTest, RegisterNotifyCallback001, TestSize.Level1)
{
    sptr<INotifyCallback> callback = new (std::nothrow) NotifyCallbackTest();
    int32_t ret = instance_->RegisterNotifyCallback(callback);
    EXPECT_EQ(ret, 0);

    ret = instance_->UnRegisterNotifyCallback(callback);
    EXPECT_EQ(ret, 0);
}

HWTEST_F(NetsysNativeServiceTest, NetworkRemoveRouteTest001, TestSize.Level1)
{
    uint16_t testNetId = 154;
    std::string interfaceName = "eth1";
    std::string destination = "";
    std::string nextHop = "";
    int32_t ret = instance_->NetworkRemoveRoute(testNetId, interfaceName, destination, nextHop);
    EXPECT_NE(ret, 0);
}

HWTEST_F(NetsysNativeServiceTest, NetworkCreatePhysicalTest001, TestSize.Level1)
{
    int32_t netId = 1000;
    int32_t permission = 0;
    int32_t ret = instance_->NetworkCreatePhysical(netId, permission);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, AddInterfaceAddressTest001, TestSize.Level1)
{
    std::string iFName = "test0";
    std::string addrStr = "192.168.22.33";
    int32_t prefixLength = 24;
    int32_t ret = instance_->AddInterfaceAddress(iFName, addrStr, prefixLength);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, DelInterfaceAddressTest001, TestSize.Level1)
{
    std::string iFName = "test0";
    std::string addrStr = "192.168.22.33";
    int32_t prefixLength = 24;
    int32_t ret = instance_->DelInterfaceAddress(iFName, addrStr, prefixLength);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, InterfaceSetIpAddressTest001, TestSize.Level1)
{
    std::string iFName = "test0";
    std::string addrStr = "192.168.22.33";
    int32_t ret = instance_->InterfaceSetIpAddress(iFName, addrStr);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, InterfaceSetIffUpTest001, TestSize.Level1)
{
    std::string iFName = "test0";
    int32_t ret = instance_->InterfaceSetIffUp(iFName);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NetworkAddInterfaceTest001, TestSize.Level1)
{
    int32_t netId = 1000;
    std::string iFName = "test0";
    int32_t ret = instance_->NetworkAddInterface(netId, iFName, BEARER_DEFAULT, false);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NetworkRemoveInterfaceTest001, TestSize.Level1)
{
    int32_t netId = 1000;
    std::string iFName = "test0";
    int32_t ret = instance_->NetworkRemoveInterface(netId, iFName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NetworkDestroyTest001, TestSize.Level1)
{
    int32_t netId = 1000;
    int32_t ret = instance_->NetworkDestroy(netId);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, GetFwmarkForNetworkTest001, TestSize.Level1)
{
    int32_t netId = 1000;
    MarkMaskParcel markMaskParcel;
    int32_t ret = instance_->GetFwmarkForNetwork(netId, markMaskParcel);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceTest, SetInterfaceConfigTest001, TestSize.Level1)
{
    InterfaceConfigurationParcel cfg;
    cfg.ifName = "test0";
    cfg.hwAddr = "0b:2c:43:d7:22:1s";
    cfg.ipv4Addr = "192.168.133.12";
    cfg.prefixLength = 24;
    cfg.flags.push_back("up");
    int32_t ret = instance_->SetInterfaceConfig(cfg);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceTest, GetInterfaceConfigTest001, TestSize.Level1)
{
    InterfaceConfigurationParcel cfg;
    cfg.ifName = "eth0";
    int32_t ret = instance_->GetInterfaceConfig(cfg);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceTest, InterfaceGetListTest001, TestSize.Level1)
{
    std::vector<std::string> ifaces;
    int32_t ret = instance_->InterfaceGetList(ifaces);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceTest, StartDhcpClientTest001, TestSize.Level1)
{
    std::string iface = "test0";
    bool bIpv6 = false;
    int32_t ret = instance_->StartDhcpClient(iface, bIpv6);
    EXPECT_EQ(ret, ERR_NONE);

    ret = instance_->StopDhcpClient(iface, bIpv6);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceTest, StartDhcpServiceTest001, TestSize.Level1)
{
    std::string iface = "test0";
    std::string ipv4addr = "192.168.133.12";
    int32_t ret = instance_->StartDhcpService(iface, ipv4addr);
    EXPECT_EQ(ret, ERR_NONE);

    ret = instance_->StopDhcpService(iface);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceTest, IpEnableForwardingTest001, TestSize.Level1)
{
    std::string iface = "";
    std::string eth0 = "eth0";
    int32_t ret = instance_->IpEnableForwarding(iface);
    EXPECT_EQ(ret, 0);
    ret = instance_->IpDisableForwarding(iface);
    EXPECT_EQ(ret, 0);

    ret = instance_->EnableNat(eth0, eth0);
    EXPECT_NE(ret, 0);
    ret = instance_->DisableNat(eth0, eth0);
    EXPECT_NE(ret, 0);

    ret = instance_->IpfwdAddInterfaceForward(eth0, eth0);
    EXPECT_NE(ret, 0);
    ret = instance_->IpfwdRemoveInterfaceForward(eth0, eth0);
    EXPECT_NE(ret, 0);
    instance_->OnNetManagerRestart();
}

HWTEST_F(NetsysNativeServiceTest, NetsysNativeServiceTest001, TestSize.Level1)
{
    std::string fromIface = "";
    std::string toIface = "";

    int32_t ret = instance_->IpfwdRemoveInterfaceForward(fromIface, toIface);
    EXPECT_NE(ret, 0);

    ret = instance_->BandwidthEnableDataSaver(true);
    EXPECT_EQ(ret, 0);

    ret = instance_->BandwidthSetIfaceQuota("testifname", 32);
    EXPECT_EQ(ret, 0);

    ret = instance_->BandwidthRemoveIfaceQuota("testifname");
    EXPECT_EQ(ret, 0);

    uint32_t uid = 1001;
    ret = instance_->BandwidthAddDeniedList(uid);
    EXPECT_EQ(ret, 0);

    ret = instance_->BandwidthRemoveDeniedList(uid);
    EXPECT_EQ(ret, 0);

    ret = instance_->BandwidthAddAllowedList(uid);
    EXPECT_EQ(ret, 0);

    ret = instance_->BandwidthRemoveAllowedList(uid);
    EXPECT_EQ(ret, 0);

    uint32_t chain = 0;
    std::vector<uint32_t> uids = {1001};
    ret = instance_->FirewallSetUidsAllowedListChain(chain, uids);
    EXPECT_NE(ret, 0);

    ret = instance_->FirewallSetUidsDeniedListChain(chain, uids);
    EXPECT_NE(ret, 0);

    ret = instance_->FirewallEnableChain(chain, false);
    EXPECT_NE(ret, 0);

    uint32_t firewallRule = 0;
    ret = instance_->FirewallSetUidRule(chain, {uid}, firewallRule);
    EXPECT_GE(ret, 0);

    uint16_t netid = 1000;
    ret = instance_->ShareDnsSet(netid);
    EXPECT_EQ(ret, 0);

    ret = instance_->StartDnsProxyListen();
    EXPECT_EQ(ret, 0);

    ret = instance_->StopDnsProxyListen();
    EXPECT_EQ(ret, 0);
}

HWTEST_F(NetsysNativeServiceTest, NetsysNativeServiceTest002, TestSize.Level1)
{
    const std::string downIface = "testdownIface";
    const std::string upIface = "testupIface";
    NetworkSharingTraffic traffic;
    int ret = instance_->GetNetworkSharingTraffic(downIface, upIface, traffic);
    EXPECT_NE(ret, 0);
    NetworkDpaTrafficReport dpaTraffic;
    ret = instance_->SetDpaCellularSharingTraffic(dpaTraffic);
    EXPECT_EQ(ret, 0);
}

HWTEST_F(NetsysNativeServiceTest, NetsysNativeServiceState001, TestSize.Level1)
{
    // The stats queries read the netsys BPF maps, which only exist on a device where the
    // netsysnative BPF programs have been loaded.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists(OHOS::NetManagerStandard::IFACE_STATS_MAP_PATH) ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists(OHOS::NetManagerStandard::APP_UID_STATS_MAP_PATH) ||
        !OHOS::NetManagerStandard::TestEnvCheck::HasInterface("wlan0")) {
        GTEST_SKIP() << "stats queries require root, the netsys BPF maps and iface wlan0";
    }
    const std::string iface = "wlan0";
    const uint32_t appID = 303030;

    uint64_t stats = 0;
    int ret = instance_->GetTotalStats(stats, 0);
    EXPECT_EQ(ret, 0);

    ret = instance_->GetUidStats(stats, 0, appID);
    EXPECT_NE(ret, 0);

    ret = instance_->GetIfaceStats(stats, 5, iface);
    EXPECT_EQ(ret, NetStatsResultCode::STATS_ERR_READ_BPF_FAIL);

    std::vector<OHOS::NetManagerStandard::NetStatsInfo> statsInfo;
    ret = instance_->GetAllStatsInfo(statsInfo);
    EXPECT_EQ(ret, 0);
}

HWTEST_F(NetsysNativeServiceTest, GetAddrInfoTest001, TestSize.Level1)
{
    std::string hostName;
    std::string serverName;
    AddrInfo hints;
    uint16_t netId = 1031;
    std::vector<AddrInfo> res;
    int32_t ret = instance_->GetAddrInfo(hostName, serverName, hints, netId, res);
    DTEST_LOG << ret << std::endl;
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, SetInternetPermissionTest001, TestSize.Level1)
{
    uint32_t uid = 0;
    uint8_t allow = 1;
    uint8_t isBroker = 0;
    int32_t ret = instance_->SetInternetPermission(uid, allow, isBroker);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, ShareDnsSetTest001, TestSize.Level1)
{
    uint16_t netid = 10034;
    auto backup = std::move(instance_->netsysService_);
    instance_->netsysService_ = nullptr;
    auto ret = instance_->ShareDnsSet(netid);
    instance_->netsysService_ = std::move(backup);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, StartDnsProxyListenTest001, TestSize.Level1)
{
    auto backup = std::move(instance_->netsysService_);
    instance_->netsysService_ = nullptr;
    auto ret = instance_->StartDnsProxyListen();
    instance_->netsysService_ = std::move(backup);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, StopDnsProxyListenTest001, TestSize.Level1)
{
    auto backup = std::move(instance_->netsysService_);
    instance_->netsysService_ = nullptr;
    auto ret = instance_->StopDnsProxyListen();
    instance_->netsysService_ = std::move(backup);
    EXPECT_EQ(ret, NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, GetNetworkSharingTrafficTest001, TestSize.Level1)
{
    std::string downIface = "dface";
    std::string upIface = "uface";
    NetworkSharingTraffic traffic;
    auto backup = std::move(instance_->sharingManager_);
    instance_->sharingManager_ = nullptr;
    auto ret = instance_->GetNetworkSharingTraffic(downIface, upIface, traffic);
    instance_->sharingManager_ = std::move(backup);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, SetDpaCellularSharingTrafficTest001, TestSize.Level1)
{
    NetworkDpaTrafficReport dpaTraffic;
    auto backup = std::move(instance_->sharingManager_);
    instance_->sharingManager_ = nullptr;
    auto ret = instance_->SetDpaCellularSharingTraffic(dpaTraffic);
    instance_->sharingManager_ = std::move(backup);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, OnAddRemoveSystemAbilityTest001, TestSize.Level1)
{
    instance_->hasSARemoved_ = false;
    instance_->OnAddSystemAbility(COMM_NET_CONN_MANAGER_SYS_ABILITY_ID, {});
    ASSERT_TRUE(instance_->hasSARemoved_);
    instance_->OnAddSystemAbility(COMM_NET_CONN_MANAGER_SYS_ABILITY_ID, {});
    ASSERT_TRUE(instance_->hasSARemoved_);
    instance_->hasSARemoved_ = false;
    instance_->OnAddSystemAbility(-1, {});
    ASSERT_FALSE(instance_->hasSARemoved_);
}

HWTEST_F(NetsysNativeServiceTest, GetTotalStatsTest001, TestSize.Level1)
{
    // Reading total stats requires the netsys BPF maps, which only exist on a device where
    // the netsysnative BPF programs have been loaded.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists(OHOS::NetManagerStandard::IFACE_STATS_MAP_PATH)) {
        GTEST_SKIP() << "GetTotalStats requires root and the netsys BPF maps";
    }
    uint64_t stats = 0;
    uint32_t type = 1;
    auto ret = instance_->GetTotalStats(stats, type);
    EXPECT_EQ(ret, NetManagerStandard::NETSYS_SUCCESS);
    auto backup = std::move(instance_->bpfStats_);
    ret = instance_->GetTotalStats(stats, type);
    instance_->bpfStats_ = std::move(backup);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, GetUidStatsTest001, TestSize.Level1)
{
    uint64_t stats = 5;
    uint32_t uid = 99;
    uint32_t type = 1;
    auto ret = instance_->GetUidStats(stats, uid, type);
    EXPECT_EQ(stats, 0);
    auto backup = std::move(instance_->bpfStats_);
    ret = instance_->GetUidStats(stats, uid, type);
    instance_->bpfStats_ = std::move(backup);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, GetIfaceStatsTest002, TestSize.Level1)
{
    uint64_t stats = 0;
    uint32_t type = 1;
    const std::string &iface = "eth0";
    auto ret = instance_->GetIfaceStats(stats, type, iface);
    EXPECT_EQ(stats, 0);
    auto backup = std::move(instance_->bpfStats_);
    ret = instance_->GetIfaceStats(stats, type, iface);
    instance_->bpfStats_ = std::move(backup);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, GetAllStatsInfoTest001, TestSize.Level1)
{
    std::vector<OHOS::NetManagerStandard::NetStatsInfo> stats;
    auto ret = instance_->GetAllStatsInfo(stats);
    EXPECT_GE(stats.size(), 0);
    auto backup = std::move(instance_->bpfStats_);
    ret = instance_->GetAllStatsInfo(stats);
    instance_->bpfStats_ = std::move(backup);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, DeleteStatsInfo001, TestSize.Level1)
{
    // Deleting uid stats requires the netsys BPF maps, which only exist on a device where
    // the netsysnative BPF programs have been loaded.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists(OHOS::NetManagerStandard::APP_UID_IF_STATS_MAP_PATH)) {
        GTEST_SKIP() << "DeleteStatsInfo requires root and the netsys BPF maps";
    }
    int32_t ret = instance_->DeleteStatsInfo(TEST_UID);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, GetAllSimStatsInfo001, TestSize.Level1)
{
    // Reading sim stats requires the netsys BPF maps, which only exist on a device where
    // the netsysnative BPF programs have been loaded.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists(OHOS::NetManagerStandard::APP_UID_SIM_STATS_MAP_PATH)) {
        GTEST_SKIP() << "GetAllSimStatsInfo requires root and the netsys BPF maps";
    }
    std::vector<OHOS::NetManagerStandard::NetStatsInfo> stats;
    int32_t ret = instance_->GetAllSimStatsInfo(stats);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, DeleteSimStatsInfo001, TestSize.Level1)
{
    // Deleting sim stats requires the netsys BPF maps, which only exist on a device where
    // the netsysnative BPF programs have been loaded.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists(OHOS::NetManagerStandard::APP_UID_SIM_STATS_MAP_PATH)) {
        GTEST_SKIP() << "DeleteSimStatsInfo requires root and the netsys BPF maps";
    }
    int32_t ret = instance_->DeleteSimStatsInfo(TEST_UID);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetIptablesCommandForResTest001, TestSize.Level1)
{
    std::string iptableCmd = "-Sabbbb";
    std::string iptableOutput = "";
    IptablesType ipType = IptablesType::IPTYPE_IPV4;
    auto ret = instance_->SetIptablesCommandForRes(iptableCmd, iptableOutput, ipType);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetIptablesCommandForResTest002, TestSize.Level1)
{
    std::string iptableCmd = "Sabbbb";
    std::string iptableOutput = "";
    IptablesType ipType = IptablesType::IPTYPE_IPV4;
    auto ret = instance_->SetIptablesCommandForRes(iptableCmd, iptableOutput, ipType);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_INVALID_PARAMETER);
}

HWTEST_F(NetsysNativeServiceTest, SetIptablesCommandForResTest003, TestSize.Level1)
{
    instance_->manager_ = nullptr;
    instance_->OnNetManagerRestart();
    instance_->netsysService_ = nullptr;
    instance_->OnNetManagerRestart();
    std::string iptableCmd = "-Sabbbb";
    std::string iptableOutput = "";
    IptablesType ipType = IptablesType::IPTYPE_IPV4;
    auto backup = std::move(instance_->iptablesWrapper_);
    auto ret = instance_->SetIptablesCommandForRes(iptableCmd, iptableOutput, ipType);
    instance_->iptablesWrapper_ = std::move(backup);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, SetIpCommandForResTest001, TestSize.Level1)
{
    std::string ipCmd = "/system/bin/ip rule list";
    std::string ipOutput = "";
    auto ret = instance_->SetIpCommandForRes(ipCmd, ipOutput);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, StaticArpTest001, TestSize.Level1)
{
    std::string ipAddr = "192.168.1.100";
    std::string macAddr = "aa:bb:cc:dd:ee:ff";
    std::string ifName = "wlan0";
    if (instance_->netsysService_ == nullptr) {
        instance_->Init();
        return;
    }
    int32_t ret = instance_->AddStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);

    ret = instance_->DelStaticArp(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, StaticIpv6AddrTest001, TestSize.Level1)
{
    std::string ipAddr = "2001:0db8:85a3:0000:0000:8a2e:0370:7334";
    std::string macAddr = "aa:bb:cc:dd:ee:ff";
    std::string ifName = "chba0";
    int32_t ret = instance_->AddStaticIpv6Addr(ipAddr, macAddr, ifName);

    ret = instance_->DelStaticIpv6Addr(ipAddr, macAddr, ifName);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, GetCookieStatsTest001, TestSize.Level1)
{
    uint64_t stats = 0;
    int32_t ret = instance_->GetCookieStats(stats, TEST_STATS_TYPE1, TEST_COOKIE);
    EXPECT_NE(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, GetCookieStatsTest002, TestSize.Level1)
{
    uint64_t stats = 0;
    auto ret = instance_->GetCookieStats(stats, TEST_STATS_TYPE1, TEST_COOKIE);
    EXPECT_EQ(stats, 0);
    auto backup = std::move(instance_->bpfStats_);
    ret = instance_->GetCookieStats(stats, TEST_STATS_TYPE1, TEST_COOKIE);
    instance_->bpfStats_ = std::move(backup);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, NetsysNativeServiceBranchTest001, TestSize.Level1)
{
    int32_t netId = 0;
    int32_t ret = instance_->NetworkCreateVirtual(netId, false);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    int32_t systemAbilityId = 0;
    std::string deviceId = "";
    instance_->OnRemoveSystemAbility(systemAbilityId, deviceId);
    systemAbilityId = COMM_NET_CONN_MANAGER_SYS_ABILITY_ID;
    instance_->OnRemoveSystemAbility(systemAbilityId, deviceId);

    std::vector<UidRange> uidRanges;
    ret = instance_->NetworkAddUids(netId, uidRanges);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NetworkDelUids(netId, uidRanges);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    NetDiagPingOption pingOption;
    sptr<INetDiagCallback> callback = nullptr;
    ret = instance_->NetDiagPingHost(pingOption, callback);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_INVALID_PARAMETER);

    pingOption.destination_ = "test";
    ret = instance_->NetDiagPingHost(pingOption, callback);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    std::list<NetDiagRouteTable> routeTables;
    ret = instance_->NetDiagGetRouteTable(routeTables);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    NetDiagProtocolType socketType = NetDiagProtocolType::PROTOCOL_TYPE_ALL;
    NetDiagSocketsInfo socketsInfo;
    ret = instance_->NetDiagGetSocketsInfo(socketType, socketsInfo);
    EXPECT_GE(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    std::list<NetDiagIfaceConfig> configs;
    std::string ifaceName = "test";
    ret = instance_->NetDiagGetInterfaceConfig(configs, ifaceName);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    NetDiagIfaceConfig ifConfig;
    ret = instance_->NetDiagUpdateInterfaceConfig(ifConfig, ifaceName, false);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NetDiagSetInterfaceActiveState(ifaceName, false);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NetsysNativeServiceBranchTest002, TestSize.Level1)
{
    NetDiagPingOption pingOption;
    sptr<INetDiagCallback> callback = nullptr;
    instance_->netDiagWrapper = nullptr;
    int32_t ret = instance_->NetDiagPingHost(pingOption, callback);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_LOCAL_PTR_NULL);

    std::list<NetDiagRouteTable> routeTables;
    ret = instance_->NetDiagGetRouteTable(routeTables);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_LOCAL_PTR_NULL);

    NetDiagProtocolType socketType = NetDiagProtocolType::PROTOCOL_TYPE_ALL;
    NetDiagSocketsInfo socketsInfo;
    ret = instance_->NetDiagGetSocketsInfo(socketType, socketsInfo);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_LOCAL_PTR_NULL);

    std::list<NetDiagIfaceConfig> configs;
    std::string ifaceName = "test";
    ret = instance_->NetDiagGetInterfaceConfig(configs, ifaceName);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_LOCAL_PTR_NULL);

    NetDiagIfaceConfig ifConfig;
    ret = instance_->NetDiagUpdateInterfaceConfig(ifConfig, ifaceName, false);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_LOCAL_PTR_NULL);

    ret = instance_->NetDiagSetInterfaceActiveState(ifaceName, false);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetsysNativeServiceTest, NetsysNativeServiceBranchTest003, TestSize.Level1)
{
    sptr<INetDnsResultCallback> dnsResultCallback = nullptr;
    uint32_t timeStep = 0;
    int32_t ret = instance_->RegisterDnsResultCallback(dnsResultCallback, timeStep);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->UnregisterDnsResultCallback(dnsResultCallback);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, GetNetworkSharingTypeTest001, TestSize.Level1)
{
    uint32_t type = 0;
    int32_t ret = instance_->UpdateNetworkSharingType(type, true);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
    std::set<uint32_t> sharingTypeIsOn;
    ret = instance_->GetNetworkSharingType(sharingTypeIsOn);
    EXPECT_EQ(sharingTypeIsOn.size(), 1);

    ret = instance_->UpdateNetworkSharingType(type, false);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
    sharingTypeIsOn.clear();
    ret = instance_->GetNetworkSharingType(sharingTypeIsOn);
    EXPECT_EQ(sharingTypeIsOn.size(), 0);
}

HWTEST_F(NetsysNativeServiceTest, UpdateNetworkSharingTypeTest001, TestSize.Level1)
{
    uint32_t type = 0;
    int32_t ret = instance_->UpdateNetworkSharingType(type, true);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->UpdateNetworkSharingType(type, false);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetIpv6PrivacyExtensionsTest001, TestSize.Level1)
{
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::HasInterface("wlan0")) {
        GTEST_SKIP() << "SetIpv6PrivacyExtensions requires root and iface wlan0";
    }
    uint32_t on = 0;
    std::string interface = "wlan0";
    int32_t ret = instance_->SetIpv6PrivacyExtensions(interface, on);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
    ret = instance_->SetEnableIpv6(interface, on, false);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetEnableIpv6Test001, TestSize.Level1)
{
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::HasInterface("wlan0")) {
        GTEST_SKIP() << "SetEnableIpv6 requires root and iface wlan0";
    }
    uint32_t on = 0;
    std::string interface = "wlan0";
    int32_t ret = instance_->SetEnableIpv6(interface, on, false);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
    ret = instance_->SetEnableIpv6(interface, on, true);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetIpv6UidBlackListTest001, TestSize.Level1)
{
    int32_t uid = 0;
    std::vector<int32_t> netIds = {};
    int32_t ret = instance_->SetIpv6UidBlackList(netIds, uid);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetIpv6AutoConfTest001, TestSize.Level1)
{
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::HasInterface("wlan0")) {
        GTEST_SKIP() << "SetIpv6AutoConf requires root and iface wlan0";
    }
    auto instance = std::make_shared<NetsysNativeService>(COMM_NETSYS_NATIVE_SYS_ABILITY_ID);
    uint32_t on = 0;
    std::string interface = "wlan0";
    int32_t ret = instance->SetIpv6AutoConf(interface, on);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetNetworkAccessPolicyTest001, TestSize.Level1)
{
    // Writing the access policy requires the netsys BPF maps, which only exist on a device
    // where the netsysnative BPF programs have been loaded.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists(OHOS::NetManagerStandard::APP_UID_PERMISSION_MAP_PATH)) {
        GTEST_SKIP() << "SetNetworkAccessPolicy requires root and the netsys BPF maps";
    }
    uint32_t uid = 0;
    NetworkAccessPolicy netAccessPolicy;
    netAccessPolicy.wifiAllow = false;
    netAccessPolicy.cellularAllow = false;
    bool reconfirmFlag = true;
    int32_t ret = instance_->SetNetworkAccessPolicy(uid, netAccessPolicy, reconfirmFlag);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, DeleteNetworkAccessPolicyTest001, TestSize.Level1)
{
    // Deleting the access policy requires the netsys BPF maps, which only exist on a device
    // where the netsysnative BPF programs have been loaded.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists(OHOS::NetManagerStandard::APP_UID_PERMISSION_MAP_PATH)) {
        GTEST_SKIP() << "DeleteNetworkAccessPolicy requires root and the netsys BPF maps";
    }
    uint32_t uid = 0;
    int32_t ret = instance_->DeleteNetworkAccessPolicy(uid);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NotifyNetBearerTypeChangeTest001, TestSize.Level1)
{
    // Notifying the bearer type writes the netsys BPF maps, which only exist on a device
    // where the netsysnative BPF programs have been loaded.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists(OHOS::NetManagerStandard::NET_BEAR_TYPE_MAP_PATH)) {
        GTEST_SKIP() << "NotifyNetBearerTypeChange requires root and the netsys BPF maps";
    }
    std::set<NetManagerStandard::NetBearType> bearerTypes;
    bearerTypes.insert(NetManagerStandard::NetBearType::BEARER_CELLULAR);
    int32_t ret = instance_->NotifyNetBearerTypeChange(bearerTypes);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, CreateVnic001, TestSize.Level1)
{
    uint16_t mtu = 1500;
    std::string tunAddr = "192.168.1.100";
    int32_t prefix = 24;
    std::set<int32_t> uids;
    int32_t ret = instance_->CreateVnic(mtu, tunAddr, prefix, uids);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, DestroyVnic001, TestSize.Level1)
{
    int32_t ret = instance_->DestroyVnic();
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, CloseSocketsUid001, TestSize.Level1)
{
    std::string ipAddr = "";
    uint32_t uid = 1000;
    int32_t ret = instance_->CloseSocketsUid(ipAddr, uid);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceTest, SetBrokerUidAccessPolicyMapTest001, TestSize.Level1)
{
    std::unordered_map<uint32_t, uint32_t> params;
    int32_t ret = instance_->SetBrokerUidAccessPolicyMap(params);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetBrokerUidAccessPolicyMapTest002, TestSize.Level1)
{
    // Writing broker uid policies requires the netsys BPF maps, which only exist on a
    // device where the netsysnative BPF programs have been loaded.
    if (!OHOS::NetManagerStandard::TestEnvCheck::IsRoot() ||
        !OHOS::NetManagerStandard::TestEnvCheck::FileExists(
            OHOS::NetManagerStandard::BROKER_UID_ACCESS_POLICY_MAP_PATH)) {
        GTEST_SKIP() << "SetBrokerUidAccessPolicyMap requires root and the netsys BPF maps";
    }
    std::unordered_map<uint32_t, uint32_t> params;
    params.emplace(TEST_UID, TEST_UID);
    int32_t ret = instance_->SetBrokerUidAccessPolicyMap(params);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

#ifdef FEATURE_WEARABLE_DISTRIBUTED_NET_ENABLE
HWTEST_F(NetsysNativeServiceTest, DisableWearableDistributedNetForward, TestSize.Level1)
{
    int32_t ret = instance_->EnableWearableDistributedNetForward(8001, 8002);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
    ret = instance_->DisableWearableDistributedNetForward();
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}
#endif

HWTEST_F(NetsysNativeServiceTest, SetNetStatusMapTest001, TestSize.Level1)
{
    int32_t ret = instance_->SetNetStatusMap(0, 0);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetIptablesCommandForResTest004, TestSize.Level1)
{
    std::string iptableCmd = "-Sabbbb";
    std::string iptableOutput = "";
    IptablesType ipType = IptablesType::IPTYPE_IPV6;
    auto ret = instance_->SetIptablesCommandForRes(iptableCmd, iptableOutput, ipType);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetIptablesCommandForResTest005, TestSize.Level1)
{
    std::string iptableCmd = "-Sabbbb";
    std::string iptableOutput = "";
    IptablesType ipType = IptablesType::IPTYPE_IPV4V6;
    auto ret = instance_->SetIptablesCommandForRes(iptableCmd, iptableOutput, ipType);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetIptablesCommandForResTest006, TestSize.Level1)
{
    std::string iptableCmd = "-Sabbbb";
    std::string iptableOutput = "";
    IptablesType ipType = IptablesType::IPTYPE_NONE;
    auto ret = instance_->SetIptablesCommandForRes(iptableCmd, iptableOutput, ipType);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_INVALID_PARAMETER);
}

HWTEST_F(NetsysNativeServiceTest, SetNicTrafficAllowedTest001, TestSize.Level1)
{
    const std::vector<std::string> ifaceNames;
    bool allowed = true;
    auto ret = instance_->SetNicTrafficAllowed(ifaceNames, allowed);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetNicTrafficAllowedTest002, TestSize.Level1)
{
    NetsysNativeService temp;
    const std::vector<std::string> ifaceNames;
    bool allowed = true;
    temp.iptablesWrapper_ = nullptr;
    auto ret = temp.SetNicTrafficAllowed(ifaceNames, allowed);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERROR);
}

HWTEST_F(NetsysNativeServiceTest, SetNicTrafficAllowedTest003, TestSize.Level1)
{
    const std::vector<std::string> ifaceNames;
    bool allowed = false;
    auto ret = instance_->SetNicTrafficAllowed(ifaceNames, allowed);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetBrokerUidAccessPolicyMapTest003, TestSize.Level1)
{
    NetsysNativeService temp;
    std::unordered_map<uint32_t, uint32_t> uidMaps = {};
    auto ret = temp.SetBrokerUidAccessPolicyMap(uidMaps);
    EXPECT_EQ(ret, NetManagerStandard::NETSYS_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetInternetAccessByIpForWifiShare001, TestSize.Level1)
{
    std::string iptest = "1.1.1.1";
    uint8_t family = 2;
    bool access = true;
    std::string ifname = "test";

    auto ret = instance_->SetInternetAccessByIpForWifiShare(iptest, family, access, ifname);
    EXPECT_LE(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetInternetAccessByIpForWifiShare002, TestSize.Level1)
{
    std::string iptest = "1.1.1.1";
    uint8_t family = 2;
    bool access = true;
    std::string ifname = "test";

    auto backup = std::move(instance_->netsysService_);
    instance_->netsysService_ = nullptr;
    auto ret = instance_->SetInternetAccessByIpForWifiShare(iptest, family, access, ifname);
    EXPECT_NE(ret, NetManagerStandard::NETMANAGER_SUCCESS);
    instance_->netsysService_ = std::move(backup);
}

#ifdef FEATURE_ENTERPRISE_ROUTE_CUSTOM
HWTEST_F(NetsysNativeServiceTest, UpdateEnterpriseRouteTest001, TestSize.Level1)
{
    uint32_t uid = 20000138;
    std::string ifname = "wlan0";
    bool add = true;
    auto ret = instance_->UpdateEnterpriseRoute(ifname, uid, add);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, UpdateEnterpriseRouteTest002, TestSize.Level1)
{
    uint32_t uid = 0;
    std::string ifname = "wlan0";
    bool add = true;
    auto ret = instance_->UpdateEnterpriseRoute(ifname, uid, add);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, UpdateEnterpriseRouteTest003, TestSize.Level1)
{
    uint32_t uid = 20000138;
    std::string ifname = "notexist";
    bool add = true;
    auto ret = instance_->UpdateEnterpriseRoute(ifname, uid, add);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_PARAMETER_ERROR);
}
#endif

HWTEST_F(NetsysNativeServiceTest, GetIpNeighTableTest001, TestSize.Level1)
{
    std::vector<NetIpMacInfo> ipMacInfo;
    int32_t ret = instance_->GetIpNeighTable(ipMacInfo);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, CreateVlanTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    int32_t ret = instance_->CreateVlan(ifName, vlanId);
    EXPECT_NE(ret, NETMANAGER_ERR_OPERATION_FAILED);
}

HWTEST_F(NetsysNativeServiceTest, DestroyVlanTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    int32_t ret = instance_->DestroyVlan(ifName, vlanId);
    EXPECT_TRUE(ret == NETMANAGER_ERR_OPERATION_FAILED || ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, AddVlanIpTest001, TestSize.Level1)
{
    std::string ifName = "eth0";
    uint32_t vlanId = 1;
    std::string ip = "192.148.1.1";
    uint32_t mask = 24;
    int32_t ret = instance_->AddVlanIp(ifName, vlanId, ip, mask);
    EXPECT_TRUE(ret == NETMANAGER_ERR_OPERATION_FAILED || ret == NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, GetConnectOwnerUidTest001, TestSize.Level1)
{
    int32_t uid = 0;
    NetConnInfo info;
    info.protocolType_ = IPPROTO_TCP;
    info.family_ = NetConnInfo::Family::IPv4;
    info.localAddress_ = "192.168.1.100";
    info.localPort_ = 1111;
    info.remoteAddress_ = "192.168.1.200";
    info.remotePort_ = 2222;
    int32_t ret = instance_->GetConnectOwnerUid(info, uid);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, GetSystemNetPortStatesTest001, TestSize.Level1)
{
    NetPortStatesInfo netPortStatesInfo;
    int32_t ret = instance_->GetSystemNetPortStates(netPortStatesInfo);
    EXPECT_EQ(ret, NETMANAGER_SUCCESS);
    instance_->netsysService_  = nullptr;
    ret = instance_->GetSystemNetPortStates(netPortStatesInfo);
    EXPECT_EQ(ret, NETMANAGER_ERR_LOCAL_PTR_NULL);
}

HWTEST_F(NetsysNativeServiceTest, GetUdpNetPortStatesInfo001, TestSize.Level1)
{
    NetPortStatesInfo netPortStatesInfo;
    inet_diag_msg msg;
    memset_s(&msg, sizeof(msg), 0, sizeof(msg));
    msg.idiag_family = AF_INET;
    NetLinkSocketDiag diag;
    bool result = diag.GetUdpNetPortStatesInfo(&msg, netPortStatesInfo, 0);

    EXPECT_EQ(result, true);
}

HWTEST_F(NetsysNativeServiceTest, GetTcpNetPortStatesInfo001, TestSize.Level1)
{
    NetPortStatesInfo netPortStatesInfo;
    inet_diag_msg msg;
    memset_s(&msg, sizeof(msg), 0, sizeof(msg));
    msg.idiag_family = AF_INET;
    NetLinkSocketDiag diag;
    bool result = diag.GetTcpNetPortStatesInfo(&msg, netPortStatesInfo, 0);

    EXPECT_EQ(result, true);
}

HWTEST_F(NetsysNativeServiceTest, IsMatchNetwork001, TestSize.Level1)
{
    NetLinkSocketDiag netLinkSocketDiag;
    inet_diag_msg msg;
    msg.idiag_family = AF_INET6;
    msg.id.idiag_src[0] = 0;
    msg.id.idiag_src[1] = 0;
    msg.id.idiag_src[2] = htonl(0xffff);
    msg.id.idiag_src[3] = inet_addr("192.168.1.10");
    EXPECT_TRUE(netLinkSocketDiag.IsMatchNetwork(&msg, "192.168.1.10"));
}

HWTEST_F(NetsysNativeServiceTest, StopClat001, TestSize.Level1)
{
    std::string ifname = "testifname";
    auto ret = instance_->StopClat(ifname);
    EXPECT_GE(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetPresetDomainsTest001, TestSize.Level1)
{
    std::map<uint32_t, std::vector<std::string>> presetDomains;
    presetDomains[20000138] = {"example.com", "test.com"};
    int32_t ret = instance_->SetPresetDomains(presetDomains);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, SetPresetDomainsTest002, TestSize.Level1)
{
    // Empty preset domains map - covers SetPresetDomains with empty input
    std::map<uint32_t, std::vector<std::string>> presetDomains;
    int32_t ret = instance_->SetPresetDomains(presetDomains);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

#ifdef FEATURE_NET_FIREWALL_ENABLE
HWTEST_F(NetsysNativeServiceTest, NfqOpenTest001, TestSize.Level1)
{
    auto ctx = instance_->NfqOpen();
    if (ctx != nullptr) {
        instance_->NfqClose(ctx);
    }
    EXPECT_TRUE(true);
}

HWTEST_F(NetsysNativeServiceTest, NfqCloseNullCtx001, TestSize.Level1)
{
    sptr<NetsysNative::NfqCtx> ctx = nullptr;
    int32_t ret = instance_->NfqClose(ctx);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(NetsysNativeServiceTest, NfqBindPfNullCtx001, TestSize.Level1)
{
    sptr<NetManagerStandard::NfqCtx> ctx = nullptr;
    int32_t ret = instance_->NfqBindPf(ctx, AF_INET);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(NetsysNativeServiceTest, NfqUnbindPfNullCtx001, TestSize.Level1)
{
    sptr<NetManagerStandard::NfqCtx> ctx = nullptr;
    int32_t ret = instance_->NfqUnbindPf(ctx, AF_INET);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(NetsysNativeServiceTest, NfqQueueCreateNullCtx001, TestSize.Level1)
{
    sptr<NetManagerStandard::NfqCtx> ctx = nullptr;
    sptr<NetManagerStandard::NfqQueue> q = instance_->NfqQueueCreate(ctx, 0);
    EXPECT_EQ(q, nullptr);
}

HWTEST_F(NetsysNativeServiceTest, NfqQueueDestroyNullQ001, TestSize.Level1)
{
    sptr<NetManagerStandard::NfqCtx> ctx = new (std::nothrow) NetManagerStandard::NfqCtx();
    ASSERT_NE(ctx, nullptr);
    int32_t ret = instance_->NfqQueueDestroy(ctx, nullptr);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(NetsysNativeServiceTest, NfqQueueSetModeNullCtx001, TestSize.Level1)
{
    sptr<NetsysNative::NfqCtx> ctx = nullptr;
    int32_t ret = instance_->NfqQueueSetMode(ctx, nullptr, 0, 0);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(NetsysNativeServiceTest, NfqQueueSetMaxLenNullCtx001, TestSize.Level1)
{
    sptr<NetsysNative::NfqCtx> ctx = nullptr;
    int32_t ret = instance_->NfqQueueSetMaxLen(ctx, nullptr, 0);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(NetsysNativeServiceTest, NfqQueueSetFlagNullCtx001, TestSize.Level1)
{
    sptr<NetsysNative::NfqCtx> ctx = nullptr;
    int32_t ret = instance_->NfqQueueSetFlag(ctx, nullptr, 0, 0);
    EXPECT_EQ(ret, -1);
}

HWTEST_F(NetsysNativeServiceTest, NfqPktVerdictMarkNullCtx001, TestSize.Level1)
{
    sptr<NetsysNative::NfqCtx> ctx = nullptr;
    int32_t ret = instance_->NfqPktVerdictMark(ctx, nullptr, 0, 0, 0);
    EXPECT_NE(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NfqFullFlowTest001, TestSize.Level1)
{
    auto ctx = instance_->NfqOpen();
    ASSERT_NE(ctx, nullptr);
    int32_t ret = instance_->NfqBindPf(ctx, AF_INET);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
    ret = instance_->NfqUnbindPf(ctx, AF_INET);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    auto q = instance_->NfqQueueCreate(ctx, 1);
    ASSERT_NE(q, nullptr);
    EXPECT_EQ(q->queueNum, 1);

    ret = instance_->NfqQueueSetMode(ctx, q, NFQ_COPY_PACKET, 0xFFFF);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NfqQueueSetMaxLen(ctx, q, 1024);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NfqQueueSetFlag(ctx, q, 1, 1);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NfqPktVerdictMark(ctx, q, 1, 1, 0);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NfqPktVerdictMark(ctx, q, 1, 1, 0x12345678);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NfqQueueDestroy(ctx, q);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NfqClose(ctx);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NfqRegisterQueueFullTest001, TestSize.Level1)
{
    auto ctx = instance_->NfqOpen();
    ASSERT_NE(ctx, nullptr);
    std::vector<sptr<NetManagerStandard::NfqQueue>> dummyQueues;
    for (uint32_t i = 0; i < NetManagerStandard::NFQ_MAX_QUEUES; i++) {
        auto q = new (std::nothrow) NetManagerStandard::NfqQueue();
        ASSERT_NE(q, nullptr);
        q->queueNum = static_cast<uint16_t>(i + 100);
        ctx->queues[i] = q;
        dummyQueues.push_back(q);
    }
    auto qExtra = instance_->NfqQueueCreate(ctx, 200);
    EXPECT_EQ(qExtra, nullptr);
    instance_->NfqClose(ctx);
}

HWTEST_F(NetsysNativeServiceTest, NfqUnregisterQueueNotFoundTest001, TestSize.Level1)
{
    auto ctx = instance_->NfqOpen();
    ASSERT_NE(ctx, nullptr);
    auto q = instance_->NfqQueueCreate(ctx, 2);
    ASSERT_NE(q, nullptr);

    auto qNotRegistered = new (std::nothrow) NetManagerStandard::NfqQueue();
    ASSERT_NE(qNotRegistered, nullptr);
    qNotRegistered->queueNum = 3;
    int32_t ret = instance_->NfqQueueDestroy(ctx, qNotRegistered);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NfqQueueDestroy(ctx, q);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NfqClose(ctx);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NfqCloseWithQueuesTest001, TestSize.Level1)
{
    auto ctx = instance_->NfqOpen();
    ASSERT_NE(ctx, nullptr);
    auto q = instance_->NfqQueueCreate(ctx, 4);
    ASSERT_NE(q, nullptr);
    int32_t ret = instance_->NfqClose(ctx);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, NfqInvalidFdTest001, TestSize.Level1)
{
    sptr<NetManagerStandard::NfqCtx> ctx = new (std::nothrow) NetManagerStandard::NfqCtx();
    ASSERT_NE(ctx, nullptr);
    ctx->fd = -1;
    ctx->seq = 0;

    int32_t ret = instance_->NfqBindPf(ctx, AF_INET);
    EXPECT_EQ(ret, -1);

    ret = instance_->NfqUnbindPf(ctx, AF_INET);
    EXPECT_EQ(ret, -1);

    auto q = instance_->NfqQueueCreate(ctx, 5);
    EXPECT_EQ(q, nullptr);

    sptr<NetManagerStandard::NfqQueue> qMock = new (std::nothrow) NetManagerStandard::NfqQueue();
    ASSERT_NE(qMock, nullptr);
    qMock->queueNum = 5;

    ret = instance_->NfqQueueSetMode(ctx, qMock, NFQ_COPY_PACKET, 0xFFFF);
    EXPECT_EQ(ret, -1);

    ret = instance_->NfqQueueSetMaxLen(ctx, qMock, 1024);
    EXPECT_EQ(ret, -1);

    ret = instance_->NfqQueueSetFlag(ctx, qMock, 1, 1);
    EXPECT_EQ(ret, -1);

    ret = instance_->NfqPktVerdictMark(ctx, qMock, 1, 1, 0);
    EXPECT_NE(ret, NetManagerStandard::NETMANAGER_SUCCESS);

    ret = instance_->NfqQueueDestroy(ctx, qMock);
    EXPECT_EQ(ret, -1);

    ret = instance_->NfqClose(ctx);
    EXPECT_EQ(ret, -1);
}
#endif

HWTEST_F(NetsysNativeServiceTest, RenewDhcpClientTest001, TestSize.Level1)
{
    std::string iface(64, 'a');
    int32_t ret = instance_->RenewDhcpClient(iface, false);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetsysNativeServiceTest, RenewDhcpClientTest002, TestSize.Level1)
{
    std::string iface(64, 'b');
    int32_t ret = instance_->RenewDhcpClient(iface, true);
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_INTERNAL);
}

HWTEST_F(NetsysNativeServiceTest, RenewDhcpClientTest003, TestSize.Level1)
{
    std::string iface = "test0";
    int32_t ret = instance_->RenewDhcpClient(iface, false);
    EXPECT_EQ(ret, ERR_NONE);
}

HWTEST_F(NetsysNativeServiceTest, SetNetworkWaterMarkInvalidTest001, TestSize.Level1)
{
    EXPECT_EQ(instance_->SetNetworkWaterMark(-1), NetManagerStandard::NETMANAGER_ERR_INVALID_PARAMETER);
    EXPECT_EQ(instance_->SetNetworkWaterMark(-100), NetManagerStandard::NETMANAGER_ERR_INVALID_PARAMETER);
    EXPECT_EQ(instance_->SetNetworkWaterMark(NETWORK_WATER_MARK_DISABLED + 1),
              NetManagerStandard::NETMANAGER_ERR_INVALID_PARAMETER);
    EXPECT_EQ(instance_->SetNetworkWaterMark(100), NetManagerStandard::NETMANAGER_ERR_INVALID_PARAMETER);
}

namespace {
// The watermark is a product feature: when it is compiled out the service reports the request as
// unsupported, so the expectations follow the compiled state instead of the feature assumption.
constexpr int32_t WATERMARK_APPLY_RESULT =
#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
    NetManagerStandard::NETMANAGER_SUCCESS;
#else
    NetManagerStandard::NETMANAGER_ERR_CAPABILITY_NOT_SUPPORTED;
#endif
constexpr int32_t WATERMARK_NOT_READY_RESULT =
#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
    NetManagerStandard::NETMANAGER_ERR_INTERNAL;
#else
    NetManagerStandard::NETMANAGER_ERR_CAPABILITY_NOT_SUPPORTED;
#endif

void SetWatermarkReadyState(bool ready)
{
#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
    auto &watermark = NetManagerStandard::WatermarkManager::GetInstance();
    watermark.ready_ = ready;
    watermark.mapFd_ = ready ? 0 : -1;
#else
    (void)ready;
#endif
}
} // namespace

HWTEST_F(NetsysNativeServiceTest, SetNetworkWaterMarkNotReadyTest001, TestSize.Level1)
{
    // The bpf map is never opened in UT, so WatermarkManager::SetMark returns -1 for valid marks.
    SetWatermarkReadyState(false);
    EXPECT_EQ(instance_->SetNetworkWaterMark(0), WATERMARK_NOT_READY_RESULT);
    EXPECT_EQ(instance_->SetNetworkWaterMark(3), WATERMARK_NOT_READY_RESULT);
    EXPECT_EQ(instance_->SetNetworkWaterMark(8), WATERMARK_NOT_READY_RESULT);
}

HWTEST_F(NetsysNativeServiceTest, InitElfLoadFailureTest001, TestSize.Level1)
{
    // LoadElf() failing must skip the watermark init instead of aborting the service init.
    NetsysNativeService service;
    g_failElfLoad = true;
    EXPECT_TRUE(service.Init());
    g_failElfLoad = false;
}

#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
HWTEST_F(NetsysNativeServiceTest, InitWatermarkFailureTest001, TestSize.Level1)
{
    // A failing watermark init only logs: the rest of netsysnative (DNS, routes, firewall) must still
    // come up, otherwise a board without usable bpf pins would lose every network service.
    // The watermark Init is injected through the link wrapper, so the branch is taken deterministically
    // and the test process never opens the real bpf pins or attaches a program to the device links.
    NetsysNativeService service;
    g_watermarkInitMode = WATERMARK_INIT_FAIL;
    EXPECT_TRUE(service.Init());
    g_watermarkInitMode = WATERMARK_INIT_REAL;
    // a failed init must not publish a ready manager, so a later SetNetworkWaterMark cannot write
    // into a map this process never opened
    EXPECT_FALSE(NetManagerStandard::WatermarkManager::GetInstance().ready_);
    service.OnStop();
}

HWTEST_F(NetsysNativeServiceTest, InitWatermarkSkipTest001, TestSize.Level1)
{
    // InitWatermark(false): a board whose bpf object could not be loaded has no map and no program to
    // initialize, so the manager must not be touched at all.
    NetsysNativeService service;
    SetWatermarkReadyState(false);
    ResetWatermarkInitCalls();
    service.InitWatermark(false);
    EXPECT_EQ(GetWatermarkInitCalls(), 0);
    EXPECT_FALSE(NetManagerStandard::WatermarkManager::GetInstance().ready_);
}

HWTEST_F(NetsysNativeServiceTest, InitWatermarkAppliedTest001, TestSize.Level1)
{
    // InitWatermark(true) with a successful manager init: called exactly once, no error path.
    NetsysNativeService service;
    g_watermarkInitMode = WATERMARK_INIT_OK;
    ResetWatermarkInitCalls();
    service.InitWatermark(true);
    EXPECT_EQ(GetWatermarkInitCalls(), 1);
    g_watermarkInitMode = WATERMARK_INIT_REAL;
}

HWTEST_F(NetsysNativeServiceTest, InitWatermarkApplyFailureTest001, TestSize.Level1)
{
    // InitWatermark(true) with a failing manager init: only logged, the caller keeps going and the
    // manager is left not ready.
    NetsysNativeService service;
    SetWatermarkReadyState(false);
    g_watermarkInitMode = WATERMARK_INIT_FAIL;
    ResetWatermarkInitCalls();
    service.InitWatermark(true);
    EXPECT_EQ(GetWatermarkInitCalls(), 1);
    g_watermarkInitMode = WATERMARK_INIT_REAL;
    EXPECT_FALSE(NetManagerStandard::WatermarkManager::GetInstance().ready_);
}
#endif // FEATURE_NETWORK_WATERMARK_ENABLE

HWTEST_F(NetsysNativeServiceTest, CreateSubManagersTest001, TestSize.Level1)
{
    // The step extracted from Init() must publish every sub manager the rest of the service assumes;
    // a null member here would surface much later as a crash in an unrelated command handler.
    NetsysNativeService service;
    ASSERT_TRUE(service.CreateSubManagers());
    EXPECT_NE(service.netsysService_, nullptr);
    EXPECT_NE(service.manager_, nullptr);
    EXPECT_NE(service.bpfStats_, nullptr);
    EXPECT_NE(service.dhcpController_, nullptr);
    EXPECT_NE(service.fwmarkNetwork_, nullptr);
    EXPECT_NE(service.sharingManager_, nullptr);
    EXPECT_NE(service.iptablesWrapper_, nullptr);
    EXPECT_NE(service.netDiagWrapper, nullptr);
    EXPECT_NE(service.clatManager_, nullptr);
}

HWTEST_F(NetsysNativeServiceTest, SetNetworkWaterMarkSuccessTest001, TestSize.Level1)
{
    SetWatermarkReadyState(true);
#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
    g_watermarkSetMarkMode = WATERMARK_SET_MARK_OK;
#endif
    EXPECT_EQ(instance_->SetNetworkWaterMark(3), WATERMARK_APPLY_RESULT);
    EXPECT_EQ(instance_->SetNetworkWaterMark(0), WATERMARK_APPLY_RESULT);
    EXPECT_EQ(instance_->SetNetworkWaterMark(8), WATERMARK_APPLY_RESULT);
#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
    g_watermarkSetMarkMode = WATERMARK_SET_MARK_REAL;
#endif
    SetWatermarkReadyState(false);
}

HWTEST_F(NetsysNativeServiceTest, OnStopStopsWatermarkTest001, TestSize.Level1)
{
    NetsysNativeService service;
    ASSERT_TRUE(service.Init());
    service.OnStop();
    EXPECT_EQ(service.state_, NetsysNativeService::ServiceRunningState::STATE_STOPPED);
#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
    EXPECT_FALSE(NetManagerStandard::WatermarkManager::GetInstance().ready_);
#endif
}

namespace {
class FailingReplyAllocator : public Allocator {
public:
    void *Alloc(size_t size) override
    {
        return nullptr;
    }
    void *Realloc(void *data, size_t size) override
    {
        return nullptr;
    }
    void Dealloc(void *data) override {}
};
} // namespace

HWTEST_F(NetsysNativeServiceTest, CmdSetNetworkWaterMarkPermissionDeniedTest001, TestSize.Level1)
{
    NetsysNativeService service;
    NetManagerStandard::SetMockNetSysInternalPermissionResult(false);
    SetWatermarkReadyState(true);
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(3));
    EXPECT_EQ(service.CmdSetNetworkWaterMark(data, reply), NetManagerStandard::NETMANAGER_ERR_PERMISSION_DENIED);
    EXPECT_EQ(reply.GetDataSize(), 0u);
    SetWatermarkReadyState(false);
    NetManagerStandard::SetMockNetSysInternalPermissionResult(true);
}

HWTEST_F(NetsysNativeServiceTest, CmdSetNetworkWaterMarkReadFailTest001, TestSize.Level1)
{
    NetsysNativeService service;
    NetManagerStandard::SetMockNetSysInternalPermissionResult(true);
    MessageParcel data;
    MessageParcel reply;
    EXPECT_EQ(service.CmdSetNetworkWaterMark(data, reply), NetManagerStandard::NETMANAGER_ERR_READ_DATA_FAIL);
    EXPECT_EQ(reply.GetDataSize(), 0u);
}

HWTEST_F(NetsysNativeServiceTest, CmdSetNetworkWaterMarkReplyFailTest001, TestSize.Level1)
{
    NetsysNativeService service;
    NetManagerStandard::SetMockNetSysInternalPermissionResult(true);
    SetWatermarkReadyState(false);
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(3));
    ASSERT_TRUE(reply.SetAllocator(new FailingReplyAllocator()));
    EXPECT_EQ(service.CmdSetNetworkWaterMark(data, reply), NetManagerStandard::NETMANAGER_ERR_WRITE_REPLY_FAIL);
}

HWTEST_F(NetsysNativeServiceTest, CmdSetNetworkWaterMarkSuccessTest001, TestSize.Level1)
{
    NetsysNativeService service;
    NetManagerStandard::SetMockNetSysInternalPermissionResult(true);
    SetWatermarkReadyState(true);
#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
    g_watermarkSetMarkMode = WATERMARK_SET_MARK_OK;
#endif
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(3));
    EXPECT_EQ(service.CmdSetNetworkWaterMark(data, reply), WATERMARK_APPLY_RESULT);
    int32_t result = -1;
    ASSERT_TRUE(reply.ReadInt32(result));
    EXPECT_EQ(result, WATERMARK_APPLY_RESULT);
#ifdef FEATURE_NETWORK_WATERMARK_ENABLE
    g_watermarkSetMarkMode = WATERMARK_SET_MARK_REAL;
#endif
    SetWatermarkReadyState(false);
}

HWTEST_F(NetsysNativeServiceTest, CmdSetNetworkWaterMarkServiceErrorTest001, TestSize.Level1)
{
    NetsysNativeService service;
    NetManagerStandard::SetMockNetSysInternalPermissionResult(true);
    SetWatermarkReadyState(false);
    MessageParcel data;
    MessageParcel reply;
    ASSERT_TRUE(data.WriteInt32(8));
    EXPECT_EQ(service.CmdSetNetworkWaterMark(data, reply), WATERMARK_NOT_READY_RESULT);
    int32_t result = 0;
    ASSERT_TRUE(reply.ReadInt32(result));
    EXPECT_EQ(result, WATERMARK_NOT_READY_RESULT);
}

HWTEST_F(NetsysNativeServiceTest, SetPrivateDnsConfigTest001, TestSize.Level1)
{
    if (instance_->netsysService_ == nullptr) {
        instance_->Init();
    }
    ASSERT_NE(instance_->netsysService_, nullptr);
    int32_t ret = instance_->SetPrivateDnsConfig(NetManagerStandard::PRIVATE_DNS_MODE_OFF, "");
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
}

/**
 * @tc.name: TproxySocketOpen001
 * @tc.desc: Invalid family is rejected by the manager and surfaced unchanged.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysNativeServiceTest, TproxySocketOpen001, TestSize.Level1)
{
    NetsysNativeService service;
    int32_t tproxyId = -1;
    int32_t fd = -1;
    EXPECT_EQ(service.TproxySocketOpen(60123, AF_UNSPEC, tproxyId, fd),
              NetManagerStandard::NETMANAGER_ERR_INVALID_PARAMETER);
    EXPECT_EQ(tproxyId, -1);
    EXPECT_EQ(fd, -1);
}

/**
 * @tc.name: TproxySocketOpen002
 * @tc.desc: Port 0 is rejected (port must be allocated by the ext allocator).
 * @tc.type: FUNC
 */
HWTEST_F(NetsysNativeServiceTest, TproxySocketOpen002, TestSize.Level1)
{
    NetsysNativeService service;
    int32_t tproxyId = -1;
    int32_t fd = -1;
    EXPECT_EQ(service.TproxySocketOpen(0, AF_INET, tproxyId, fd), NetManagerStandard::NETMANAGER_ERR_INVALID_PARAMETER);
    EXPECT_TRUE(tproxyId == -1 && fd == -1);
}

/**
 * @tc.name: TproxySocketOpen003
 * @tc.desc: Valid parameters reach the manager and a successful open returns id/fd.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysNativeServiceTest, TproxySocketOpen003, TestSize.Level1)
{
    NetsysNativeService service;
    int32_t tproxyId = -1;
    int32_t fd = -1;
    int32_t ret = service.TproxySocketOpen(60124, AF_INET, tproxyId, fd);
    if (ret == NetManagerStandard::NETMANAGER_ERR_TPROXY_SOCKET_CREATE) {
        GTEST_SKIP() << "Tproxy not supported due to permission";
    }
    ASSERT_EQ(ret, NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_GT(tproxyId, 0);
    ASSERT_GE(fd, 0);
    close(fd);
    EXPECT_EQ(service.TproxySocketClose(tproxyId), NetManagerStandard::NETMANAGER_SUCCESS);
}

/**
 * @tc.name: TproxySocketOpen004
 * @tc.desc: A port already in use is reported as a bind failure without touching out params.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysNativeServiceTest, TproxySocketOpen004, TestSize.Level1)
{
    int32_t holder = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(holder, 0);
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = 0;
    ASSERT_EQ(bind(holder, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
    socklen_t len = sizeof(addr);
    ASSERT_EQ(getsockname(holder, reinterpret_cast<struct sockaddr *>(&addr), &len), 0);
    uint16_t occupiedPort = ntohs(addr.sin_port);
    ASSERT_GT(occupiedPort, 0);

    NetsysNativeService service;
    int32_t tproxyId = -1;
    int32_t fd = -1;
    int32_t ret = service.TproxySocketOpen(occupiedPort, AF_INET, tproxyId, fd);
    close(holder);
    if (ret == NetManagerStandard::NETMANAGER_ERR_TPROXY_SOCKET_CREATE) {
        GTEST_SKIP() << "Tproxy not supported due to permission";
    }
    EXPECT_EQ(ret, NetManagerStandard::NETMANAGER_ERR_TPROXY_PORT_BIND);
    EXPECT_EQ(tproxyId, -1);
    EXPECT_EQ(fd, -1);
}

/**
 * @tc.name: TproxySocketClose001
 * @tc.desc: Closing an unknown id is idempotent and succeeds.
 * @tc.type: FUNC
 */
HWTEST_F(NetsysNativeServiceTest, TproxySocketClose001, TestSize.Level1)
{
    NetsysNativeService service;
    EXPECT_EQ(service.TproxySocketClose(-1), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(service.TproxySocketClose(0), NetManagerStandard::NETMANAGER_SUCCESS);
}

HWTEST_F(NetsysNativeServiceTest, TproxySocketCloseAll001, TestSize.Level1)
{
    NetsysNativeService service;
    int32_t fd = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(fd, 0);
    NetManagerStandard::TproxySocketInfo info;
    NetManagerStandard::TproxySocketManager::GetInstance().RegisterSocketLocked(fd, 60125, AF_INET,
        getuid(), info);

    EXPECT_EQ(service.TproxySocketCloseAll(), NetManagerStandard::NETMANAGER_SUCCESS);
    EXPECT_EQ(fcntl(fd, F_GETFD), -1);
    EXPECT_EQ(service.TproxySocketCloseAll(), NetManagerStandard::NETMANAGER_SUCCESS);
}
} // namespace NetsysNative
} // namespace OHOS
