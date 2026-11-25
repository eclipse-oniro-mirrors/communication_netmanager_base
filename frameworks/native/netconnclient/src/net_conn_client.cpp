/*
 * Copyright (c) 2021-2024 Huawei Device Co., Ltd.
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

#include "net_conn_client.h"
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <dlfcn.h>
#include <exception>
#include <thread>
#include <utility>
#include <vector>

#include "iservice_registry.h"
#include "system_ability_definition.h"

#include "ffrt.h"
#include "fwmark_client.h"
#include "net_bundle.h"
#include "net_conn_service_proxy.h"
#include "net_manager_constants.h"
#include "net_mgr_log_wrapper.h"
#include "net_supplier_callback_stub.h"
#include "netmanager_base_permission.h"
#include "netsys_sock_client.h"
#include "system_ability_status_change_stub.h"

static constexpr const int32_t MIN_VALID_NETID = 100;
static constexpr const int32_t MIN_VALID_INTERNAL_NETID = 1;
static constexpr const int32_t MAX_VALID_INTERNAL_NETID = 50;
static constexpr const int32_t MAX_NETWORK_ROUTE_PARAM_LEN = 256;
static constexpr const int32_t MAX_INTERFACE_NAME_LEN = 16;
static constexpr const int32_t MAX_IP_ADDR_LEN = 45;
static constexpr int32_t NET_CONN_CALLBACK_QUIESCE_TIMEOUT_MS = 3000;
static const std::string LIB_NET_BUNDLE_UTILS_PATH = "libnet_bundle_utils.z.so";

namespace OHOS {
namespace NetManagerStandard {
namespace {
HttpProxy MakePublicHttpProxy(const HttpProxy &source)
{
    HttpProxy result;
    result.SetHost(source.GetHost());
    result.SetPort(source.GetPort());
    result.SetExclusionList(source.GetExclusionList());
    return result;
}

template <typename CallbackMap>
uint32_t AllocateCallbackId(uint32_t &nextId, const CallbackMap &callbacks)
{
    uint32_t callbackId = nextId++;
    while (callbacks.find(callbackId) != callbacks.end()) {
        callbackId = nextId++;
    }
    return callbackId;
}
} // namespace

class NetConnAbilityListener : public SystemAbilityStatusChangeStub {
public:
    void OnAddSystemAbility(int32_t systemAbilityId, const std::string &deviceId) override;
    void OnRemoveSystemAbility(int32_t systemAbilityId, const std::string &deviceId) override;

private:
    std::mutex mutex_;
};
NetConnClient::NetConnClient() : NetConnService_(nullptr), deathRecipient_(nullptr), saStatusListener_(nullptr)
{
    buffer_[RESERVED_BUFFER_SIZE - 1] = '\0';
    defaultNetSpecifier_ = sptr<NetSpecifier>::MakeSptr();
    defaultNetSpecifier_->SetCapabilities({NET_CAPABILITY_INTERNET, NET_CAPABILITY_NOT_VPN});
    // Initialized in the body: as the last declared member it must come last in a ctor init list
    // (-Wreorder-ctor), a plain body assignment avoids the ordering constraint.
    cleanupEmptyManagersMutex_ = std::make_unique<ffrt::mutex>();
    ffrtQueue_ = std::make_shared<ffrt::queue>("NetConnClient");
}

NetConnClient::~NetConnClient()
{
    sptr<HttpProxyCallbackStub> callbackStub;
    {
        std::lock_guard<std::mutex> lock(defaultHttpProxyCbMutex_);
        callbackStub = defaultHttpProxyCallbackStub_;
        defaultHttpProxyCallbackStub_ = nullptr;
        defaultHttpProxyCbMap_.clear();
        hasLastDefaultHttpProxy_ = false;
    }
    if (callbackStub != nullptr) {
        callbackStub->ClearCallbackAndWait();
        sptr<INetConnService> proxy;
        {
            std::lock_guard<std::mutex> proxyLock(mutex_);
            proxy = NetConnService_;
        }
        if (proxy != nullptr) {
            proxy->UnregisterHttpProxyCallback(callbackStub);
        }
    }
    DlCloseRemoveDeathRecipient();
}

NetConnClient &NetConnClient::GetInstance()
{
    auto temp = std::atomic_load_explicit(&instance_, std::memory_order_acquire);
    if (temp == nullptr) {
        std::lock_guard locker(instanceMtx_);
        temp = std::atomic_load_explicit(&instance_, std::memory_order_relaxed);
        if (temp == nullptr) {
            temp = std::make_shared<NetConnClient>();
            std::atomic_store_explicit(&instance_, temp, std::memory_order_release);
        }
    }
    return *temp;
}

void NetConnClient::SubscribeSystemAbility()
{
    if (saStatusListener_ == nullptr) {
        saStatusListener_ = sptr<NetConnAbilityListener>::MakeSptr();
    }
    if (saStatusListener_ == nullptr) {
        NETMGR_LOG_E("NetConnAbilityListener create failed.");
        return;
    }
    auto sam = SystemAbilityManagerClient::GetInstance().GetSystemAbilityManager();
    if (sam == nullptr) {
        NETMGR_LOG_E("SubscribeSystemAbility sam is null.");
        return;
    }
    int32_t result =
        sam->SubscribeSystemAbility(static_cast<int32_t>(COMM_NET_CONN_MANAGER_SYS_ABILITY_ID), saStatusListener_);
    if (result != ERR_OK) {
        NETMGR_LOG_E("NetConnAbilityListener subscribe failed, code %{public}d.", result);
    }
}

void NetConnClient::UnsubscribeSystemAbility()
{
    if (saStatusListener_ == nullptr) {
        NETMGR_LOG_I("NetConnAbilityListener is nullptr.");
        return;
    }
    auto sam = SystemAbilityManagerClient::GetInstance().GetSystemAbilityManager();
    if (sam == nullptr) {
        NETMGR_LOG_E("UnsubscribeSystemAbility sam is null.");
        return;
    }
    int32_t result =
        sam->UnSubscribeSystemAbility(static_cast<int32_t>(COMM_NET_CONN_MANAGER_SYS_ABILITY_ID), saStatusListener_);
    if (result != ERR_OK) {
        NETMGR_LOG_E("NetConnAbilityListener Unsubscribe failed, code %{public}d.", result);
    }
}

void NetConnAbilityListener::OnAddSystemAbility(int32_t systemAbilityId, const std::string &deviceId)
{
    std::lock_guard<std::mutex> lock(this->mutex_);
    if (systemAbilityId == COMM_NET_CONN_MANAGER_SYS_ABILITY_ID) {
        NETMGR_LOG_I("net conn manager sa is added.");
        NetConnClient::GetInstance().RecoverCallbackAndGlobalProxy();
        NetConnClient::GetInstance().UnsubscribeSystemAbility();
    }
}

void NetConnAbilityListener::OnRemoveSystemAbility(int32_t systemAbilityId, const std::string &deviceId)
{
    std::lock_guard<std::mutex> lock(this->mutex_);
    if (systemAbilityId == COMM_NET_CONN_MANAGER_SYS_ABILITY_ID) {
        NETMGR_LOG_I("net conn manager sa is removed.");
    }
}

int32_t NetConnClient::SystemReady()
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->SystemReady();
}

int32_t NetConnClient::SetInternetPermission(uint32_t uid, uint8_t allow)
{
    std::lock_guard<std::mutex> lock(permissionMutex_);
    uint8_t oldAllow;
    bool ret = netPermissionMap_.Find(uid, oldAllow);
    if (ret && allow == oldAllow) {
        return NETMANAGER_SUCCESS;
    }

    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    int32_t result = proxy->SetInternetPermission(uid, allow);
    if (result == NETMANAGER_SUCCESS) {
        netPermissionMap_.EnsureInsert(uid, allow);
    }
    return result;
}

int32_t NetConnClient::EnableVnicNetwork(const sptr<NetLinkInfo> &netLinkInfo, const std::set<int32_t> &uids)
{
    NETMGR_LOG_D("EnableVnicNetwork client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->EnableVnicNetwork(netLinkInfo, uids);
}

int32_t NetConnClient::DisableVnicNetwork()
{
    NETMGR_LOG_D("DisableVnicNetwork client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->DisableVnicNetwork();
}

int32_t NetConnClient::EnableDistributedClientNet(const std::string &virnicAddr, const std::string &virnicName,
                                                  const std::string &iif)
{
    NETMGR_LOG_D("EnableDistributedClientNet client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->EnableDistributedClientNet(virnicAddr, virnicName, iif);
}

int32_t NetConnClient::EnableDistributedServerNet(const std::string &iif, const std::string &devIface,
                                                  const std::string &dstAddr, const std::string &gw)
{
    NETMGR_LOG_D("EnableDistributedServerNet client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->EnableDistributedServerNet(iif, devIface, dstAddr, gw);
}

int32_t NetConnClient::DisableDistributedNet(bool isServer, const std::string &virnicName, const std::string &dstAddr)
{
    NETMGR_LOG_D("DisableDistributedNet client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->DisableDistributedNet(isServer, virnicName, dstAddr);
}

int32_t NetConnClient::RegisterNetSupplier(NetBearType bearerType, const std::string &ident,
                                           const std::set<NetCap> &netCaps, uint32_t &supplierId)
{
    NETMGR_LOG_D("RegisterNetSupplier client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->RegisterNetSupplier(bearerType, ident, netCaps, supplierId);
}

int32_t NetConnClient::UnregisterNetSupplier(uint32_t supplierId)
{
    NETMGR_LOG_D("UnregisterNetSupplier client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    {
        std::lock_guard<std::mutex> lock(netSupplierCallbackMutex_);
        netSupplierCallback_.erase(supplierId);
    }
    return proxy->UnregisterNetSupplier(supplierId);
}

int32_t NetConnClient::RegisterNetSupplierCallback(uint32_t supplierId, const sptr<NetSupplierCallbackBase> &callback)
{
    NETMGR_LOG_D("RegisterNetSupplierCallback client in.");
    if (callback == nullptr) {
        NETMGR_LOG_E("callback is nullptr");
        return NETMANAGER_ERR_LOCAL_PTR_NULL;
    }
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    sptr<NetSupplierCallbackStub> ptr = sptr<NetSupplierCallbackStub>::MakeSptr();
    ptr->RegisterSupplierCallbackImpl(callback);
    int32_t ret = proxy->RegisterNetSupplierCallback(supplierId, ptr);
    if (ret == NETMANAGER_SUCCESS) {
        std::lock_guard<std::mutex> lock(netSupplierCallbackMutex_);
        netSupplierCallback_[supplierId] = ptr;
    }
    return ret;
}

int32_t NetConnClient::RegisterNetConnCallback(const sptr<INetConnCallback> callback)
{
    return RegisterNetConnCallback(defaultNetSpecifier_, callback, 0);
}

sptr<NetConnClient::NetConnCallbackManager> NetConnClient::FindConnCallbackManager(
    NetConnCallbackManagerMap &managerMap, const sptr<NetSpecifier> &netSpecifier)
{
    for (const auto &pair : managerMap) {
        if (pair.first == nullptr) {
            continue;
        }
        std::string ident_ = pair.first->ident_;
        sptr<NetConnCallbackManager> connCallbackManager = pair.second;
        NetAllCapabilities netAllCapabilities = pair.first->netCapabilities_;
        if (netSpecifier != nullptr && ident_ == netSpecifier->ident_ &&
            netAllCapabilities.bearerTypes_ == netSpecifier->netCapabilities_.bearerTypes_ &&
            netAllCapabilities.netCaps_ == netSpecifier->netCapabilities_.netCaps_) {
            return connCallbackManager;
        }
    }
    return nullptr;
}

int32_t NetConnClient::RegisterNetConnCallback(const sptr<NetSpecifier> &netSpecifier,
                                               const sptr<INetConnCallback> callback, const uint32_t &timeoutMS)
{
    NETMGR_LOG_D("RegisterNetConnCallback with timeout client in.");
    if (netSpecifier == nullptr || !netSpecifier->SpecifierIsValid()) {
        NETMGR_LOG_E("The parameter of netSpecifier is invalid");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("The parameter of proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    int32_t ret = NETMANAGER_SUCCESS;
    std::unique_lock<std::shared_mutex> locker(netConnCallbackManagerMapMutex_);
    sptr<NetConnCallbackManager> connCallbackManager =
        FindConnCallbackManager(netConnCallbackManagerMap_, netSpecifier);
    if (connCallbackManager != nullptr) {
        ret = connCallbackManager->AddNetConnCallback(callback);
    } else {
        auto cb = sptr<NetConnCallbackManager>::MakeSptr(ffrtQueue_);
        ret = cb->AddNetConnCallback(callback);
        if (ret != NETMANAGER_SUCCESS) {
            NETMGR_LOG_E("AddNetConnCallback failed, ret = %{public}d", ret);
            return ret;
        }
        ret = proxy->RegisterNetConnCallback(netSpecifier, cb, timeoutMS);
        if (ret == NETMANAGER_SUCCESS) {
            netConnCallbackManagerMap_.emplace(netSpecifier, cb);
            NETMGR_LOG_D("RegisterNetConnCallback success, save callback.");
        }
    }

    return ret;
}

int32_t NetConnClient::RequestNetConnection(const sptr<NetSpecifier> netSpecifier,
                                            const sptr<INetConnCallback> callback, const uint32_t timeoutMS)
{
    NETMGR_LOG_D("RequestNetConnection with timeout client in.");
    if (netSpecifier == nullptr || !netSpecifier->SpecifierIsValid()) {
        NETMGR_LOG_E("The parameter of netSpecifier is invalid");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("The parameter of proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    int32_t ret = NETMANAGER_SUCCESS;
    std::unique_lock<std::shared_mutex> locker(netConnCallbackManagerMapMutex_);
    sptr<NetConnCallbackManager> connCallbackManager =
        FindConnCallbackManager(systemNetConnCallbackManagerMap_, netSpecifier);
    if (connCallbackManager != nullptr) {
        ret = connCallbackManager->AddNetConnCallback(callback);
    } else {
        auto cb = sptr<NetConnCallbackManager>::MakeSptr(ffrtQueue_);
        ret = cb->AddNetConnCallback(callback);
        if (ret != NETMANAGER_SUCCESS) {
            NETMGR_LOG_E("AddNetConnCallback failed, ret = %{public}d", ret);
            return ret;
        }
        ret = proxy->RequestNetConnection(netSpecifier, cb, timeoutMS);
        if (ret == NETMANAGER_SUCCESS) {
            systemNetConnCallbackManagerMap_.emplace(netSpecifier, cb);
            NETMGR_LOG_D("RequestNetConnection success, save callback.");
        }
    }
    return ret;
}

bool NetConnClient::IsCallbackExist(const sptr<INetConnCallback> &callback)
{
    for (const auto &pair : netConnCallbackManagerMap_) {
        if (pair.second->HasExistCallback(callback)) {
            return true;
        }
    }
    for (const auto &pair : systemNetConnCallbackManagerMap_) {
        if (pair.second->HasExistCallback(callback)) {
            return true;
        }
    }
    return false;
}

int32_t NetConnClient::UnregisterNetConnCallback(const sptr<INetConnCallback> &callback)
{
    NETMGR_LOG_D("UnregisterNetConnCallback client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    std::vector<sptr<NetConnCallbackManager>> quiesceManagers;
    bool callbackExist = false;
    {
        std::unique_lock<std::shared_mutex> locker(netConnCallbackManagerMapMutex_);
        callbackExist = IsCallbackExist(callback);
        if (!callbackExist) {
#ifndef NETMANAGER_TEST
            if (!NetManagerPermission::CheckPermission(Permission::GET_NETWORK_INFO)) {
                NETMGR_LOG_I("Permission deny: Request with INTERNAL_DEFAULT But not has CONNECTIVITY_INTERNAL");
                return NETMANAGER_ERR_PERMISSION_DENIED;
            }
#endif
            for (const auto &item : netConnCallbackManagerMap_) {
                quiesceManagers.push_back(item.second);
            }
            for (const auto &item : systemNetConnCallbackManagerMap_) {
                quiesceManagers.push_back(item.second);
            }
        }
    }
    if (!callbackExist) {
        NETMGR_LOG_E("UnregisterNetConnCallback NET_CONN_ERR_CALLBACK_NOT_FOUND");
        int32_t quiesceRet = WaitCallbackQuiesce(quiesceManagers, callback);
        // The twin sweeps are only run for caller-side threads: on the shared serial queue worker
        // (callback body re-entry or destructor re-entry) the synchronous unregister/restore IPC
        // would block the whole process callback dispatch, while the swept entries are simply
        // collected by the next caller-side sweep -- the WaitCallbackQuiesce above has already
        // provided the quiesce answer this re-entrant caller needs.
        if (!IsOnDispatchThread()) {
            int32_t cleanupMain = CleanupEmptyManagers(netConnCallbackManagerMap_);
            int32_t cleanupSys = CleanupEmptyManagers(systemNetConnCallbackManagerMap_);
            // Best-effort housekeeping only: a cleanup failure of unrelated idle managers must
            // not mask the NOT_FOUND result of this callback either.
            if (cleanupMain != NETMANAGER_SUCCESS) {
                NETMGR_LOG_E("CleanupEmptyManagers(main) failed on NOT_FOUND path, ret=%{public}d", cleanupMain);
            }
            if (cleanupSys != NETMANAGER_SUCCESS) {
                NETMGR_LOG_E("CleanupEmptyManagers(system) failed on NOT_FOUND path, ret=%{public}d", cleanupSys);
            }
        }
        return quiesceRet != NETMANAGER_SUCCESS ? quiesceRet : NET_CONN_ERR_CALLBACK_NOT_FOUND;
    }
    int32_t ret1 = UnRegisterNetConnCallbackManager(callback, netConnCallbackManagerMap_);
    int32_t ret2 = UnRegisterNetConnCallbackManager(callback, systemNetConnCallbackManagerMap_);

    return (ret1 == NETMANAGER_SUCCESS && ret2 == NETMANAGER_SUCCESS) ? NETMANAGER_SUCCESS
                                                                      : (ret1 == NETMANAGER_SUCCESS ? ret2 : ret1);
}

int32_t NetConnClient::RegisterNetDetectionCallback(int32_t netId, const sptr<INetDetectionCallback> &callback)
{
    NETMGR_LOG_I("RegisterNetDetectionCallback client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->RegisterNetDetectionCallback(netId, callback);
}

int32_t NetConnClient::UnRegisterNetDetectionCallback(int32_t netId, const sptr<INetDetectionCallback> &callback)
{
    NETMGR_LOG_I("UnRegisterNetDetectionCallback client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->UnRegisterNetDetectionCallback(netId, callback);
}

int32_t NetConnClient::UpdateNetCaps(const std::set<NetCap> &netCaps, const uint32_t supplierId)
{
    NETMGR_LOG_I("Update net caps.");
    auto proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->UpdateNetCaps(netCaps, supplierId);
}

int32_t NetConnClient::UpdateNetSupplierInfo(uint32_t supplierId, const sptr<NetSupplierInfo> &netSupplierInfo)
{
    NETMGR_LOG_D("UpdateNetSupplierInfo client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->UpdateNetSupplierInfo(supplierId, netSupplierInfo);
}

int32_t NetConnClient::UpdateNetLinkInfo(uint32_t supplierId, const sptr<NetLinkInfo> &netLinkInfo)
{
    NETMGR_LOG_I("UpdateNetLinkInfo client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->UpdateNetLinkInfo(supplierId, netLinkInfo);
}

int32_t NetConnClient::GetDefaultNet(NetHandle &netHandle)
{
    NETMGR_LOG_D("GetDefaultNet client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    int32_t netId = 0;
    int32_t result = proxy->GetDefaultNet(netId);
    if (result != NETMANAGER_SUCCESS) {
        NETMGR_LOG_D("fail to get default net.");
        return result;
    }
    netHandle.SetNetId(netId);
    NETMGR_LOG_D("GetDefaultNet client out.");
    return NETMANAGER_SUCCESS;
}

int32_t NetConnClient::HasDefaultNet(bool &flag)
{
    NETMGR_LOG_D("HasDefaultNet client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->HasDefaultNet(flag);
}

int32_t NetConnClient::GetAllNets(std::list<sptr<NetHandle>> &netList)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    std::list<int32_t> netIdList;
    int32_t result = proxy->GetAllNets(netIdList);
    if (result != NETMANAGER_SUCCESS) {
        return result;
    }
    std::list<int32_t>::iterator iter;
    for (iter = netIdList.begin(); iter != netIdList.end(); ++iter) {
        sptr<NetHandle> netHandle = std::make_unique<NetHandle>(*iter).release();
        if (netHandle != nullptr) {
            netList.push_back(netHandle);
        }
    }
    return NETMANAGER_SUCCESS;
}

int32_t NetConnClient::GetConnectionProperties(const NetHandle &netHandle, NetLinkInfo &info)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->GetConnectionProperties(netHandle.GetNetId(), info);
}

int32_t NetConnClient::GetNetCapabilities(const NetHandle &netHandle, NetAllCapabilities &netAllCap)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->GetNetCapabilities(netHandle.GetNetId(), netAllCap);
}

int32_t NetConnClient::GetIfaceNameIdentMaps(NetBearType bearerType,
                                             SafeMap<std::string, std::string> &ifaceNameIdentMaps)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetIfaceNameIdentMaps(bearerType, ifaceNameIdentMaps);
}

int32_t NetConnClient::BindSocket(int32_t socketFd, int32_t netId)
{
    if (socketFd < 0) {
        NETMGR_LOG_E("socketFd is invalid.");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    if (netId < MIN_VALID_INTERNAL_NETID || (netId > MAX_VALID_INTERNAL_NETID && netId < MIN_VALID_NETID)) {
        NETMGR_LOG_E("netId is invalid.");
        return NET_CONN_ERR_INVALID_NETWORK;
    }
    std::shared_ptr<nmd::FwmarkClient> fwmarkClient_ = std::make_shared<nmd::FwmarkClient>();
    if (fwmarkClient_ == nullptr) {
        NETMGR_LOG_E("fwmarkClient_ is nullptr");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    int32_t ret = fwmarkClient_->BindSocket(socketFd, netId);
    if (ret != NETMANAGER_SUCCESS) {
        NETMGR_LOG_E("BindSocket failed, ret = %{public}d", ret);
        return ret;
    }
    return NETMANAGER_SUCCESS;
}

int32_t NetConnClient::NetDetection(const NetHandle &netHandle)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->NetDetection(netHandle.GetNetId());
}

int32_t NetConnClient::NetDetection(const std::string &rawUrl, PortalResponse &resp)
{
    sptr<INetConnService> proxy = GetProxy();
    // LCOV_EXCL_START
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    // LCOV_EXCL_STOP
    return proxy->NetDetection(rawUrl, resp);
}

sptr<INetConnService> NetConnClient::GetProxy()
{
    std::lock_guard lock(mutex_);

    if (NetConnService_) {
        NETMGR_LOG_D("get proxy is ok");
        return NetConnService_;
    }

    NETMGR_LOG_D("execute GetSystemAbilityManager");
    sptr<ISystemAbilityManager> sam = SystemAbilityManagerClient::GetInstance().GetSystemAbilityManager();
    if (sam == nullptr) {
        NETMGR_LOG_E("GetProxy(), get SystemAbilityManager failed");
        return nullptr;
    }

    sptr<IRemoteObject> remote = sam->CheckSystemAbility(COMM_NET_CONN_MANAGER_SYS_ABILITY_ID);
    if (remote == nullptr) {
        NETMGR_LOG_D("get Remote service failed");
        return nullptr;
    }

    deathRecipient_ = new (std::nothrow) NetConnDeathRecipient(*this);
    if (deathRecipient_ == nullptr) {
        NETMGR_LOG_E("get deathRecipient_ failed");
        return nullptr;
    }
    if ((remote->IsProxyObject()) && (!remote->AddDeathRecipient(deathRecipient_))) {
        NETMGR_LOG_E("add death recipient failed");
        return nullptr;
    }

    NetConnService_ = iface_cast<INetConnService>(remote);
    if (NetConnService_ == nullptr) {
        NETMGR_LOG_E("get Remote service proxy failed");
        return nullptr;
    }

    return NetConnService_;
}

int32_t NetConnClient::SetAirplaneMode(bool state)
{
    NETMGR_LOG_I("SetAirplaneMode client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->SetAirplaneMode(state);
}

void NetConnClient::RecoverCallbackAndGlobalProxy()
{
    {
        std::shared_lock<std::shared_mutex> locker(netConnCallbackManagerMapMutex_);
        RecoverCallbackAndGlobalProxy(netConnCallbackManagerMap_);
        RecoverCallbackAndGlobalProxy(systemNetConnCallbackManagerMap_);
    }
    auto proxy = GetProxy();
    NETMGR_LOG_W("Get proxy %{public}s", proxy == nullptr ? "failed" : "success");
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return;
    }
    sptr<IPreAirplaneCallback> preAirplaneCallback = nullptr;
    {
        std::shared_lock<std::shared_mutex> airLock(preAirplaneCallbackMutex_);
        preAirplaneCallback = preAirplaneCallback_;
    }
    if (preAirplaneCallback != nullptr) {
        int32_t ret = proxy->RegisterPreAirplaneCallback(preAirplaneCallback);
        NETMGR_LOG_D("Register pre airplane result %{public}d", ret);
    }

    {
        std::lock_guard<std::recursive_mutex> notifyLock(httpProxyNotifyMutex_);
        sptr<HttpProxyCallbackStub> callbackStub;
        {
            std::lock_guard<std::mutex> lock(defaultHttpProxyCbMutex_);
            callbackStub = defaultHttpProxyCallbackStub_;
        }
        if (callbackStub != nullptr) {
            int32_t ret = proxy->RegisterHttpProxyCallback(callbackStub);
            if (ret != NETMANAGER_SUCCESS) {
                NETMGR_LOG_W("Retry restoring HTTP proxy callback, result %{public}d", ret);
                ret = proxy->RegisterHttpProxyCallback(callbackStub);
                if (ret != NETMANAGER_SUCCESS) {
                    NETMGR_LOG_E("Failed to restore HTTP proxy callback, result %{public}d", ret);
                }
            }
        }
    }
    NotifyDefaultHttpProxyCallback();

    std::lock_guard<std::mutex> httpProxyLock(globalHttpProxyMutex_);
    if (!globalHttpProxy_.GetHost().empty()) {
        int32_t ret = proxy->SetGlobalHttpProxy(globalHttpProxy_);
        NETMGR_LOG_D("globalHttpProxy_ Register result %{public}d", ret);
    }
}

void NetConnClient::OnRemoteDied(const wptr<IRemoteObject> &remote)
{
    NETMGR_LOG_D("on remote died");
    if (remote == nullptr) {
        NETMGR_LOG_E("remote object is nullptr");
        return;
    }

    std::lock_guard lock(mutex_);
    if (NetConnService_ == nullptr) {
        NETMGR_LOG_E("NetConnService_ is nullptr");
        return;
    }

    sptr<IRemoteObject> local = NetConnService_->AsObject();
    if (local != remote.promote()) {
        NETMGR_LOG_E("proxy and stub is not same remote object");
        return;
    }

    local->RemoveDeathRecipient(deathRecipient_);
    NetConnService_ = nullptr;
    SubscribeSystemAbility();
}

void NetConnClient::DlCloseRemoveDeathRecipient()
{
    UnsubscribeSystemAbility();
    sptr<IRemoteObject::DeathRecipient> deathRecipient = nullptr;
    {
        std::lock_guard lock(mutex_);
        deathRecipient = deathRecipient_;
    }
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return;
    }

    auto serviceRemote = proxy->AsObject();
    if (serviceRemote == nullptr) {
        NETMGR_LOG_E("serviceRemote is nullptr");
        return;
    }

    if (deathRecipient_) {
        serviceRemote->RemoveDeathRecipient(deathRecipient_);
    }
    NETMGR_LOG_I("RemoveDeathRecipient success");
}

int32_t NetConnClient::IsDefaultNetMetered(bool &isMetered)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->IsDefaultNetMetered(isMetered);
}

int32_t NetConnClient::SetGlobalHttpProxy(const HttpProxy &httpProxy)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    if (globalHttpProxy_ != httpProxy) {
        globalHttpProxy_ = httpProxy;
    }
    return proxy->SetGlobalHttpProxy(httpProxy);
}

void NetConnClient::RegisterAppHttpProxyCallback(std::function<void(const HttpProxy &httpProxy)> callback,
                                                 uint32_t &callbackid)
{
    RegisterAppHttpProxyCallback(callback, callbackid, false);
}

void NetConnClient::RegisterAppHttpProxyCallback(std::function<void(const HttpProxy &httpProxy)> callback,
                                                 uint32_t &callbackid, bool notifyEmptyProxy)
{
    std::unique_lock<std::recursive_mutex> notifyLock(httpProxyNotifyMutex_);
    HttpProxy current;
    {
        std::lock_guard<std::mutex> lock(appHttpProxyCbMapMutex_);
        callbackid = AllocateCallbackId(currentCallbackId_, appHttpProxyCbMap_);
        appHttpProxyCbMap_[callbackid] = callback;
        current = appHttpProxy_;
    }
    notifyLock.unlock();
    if (callback && (notifyEmptyProxy || !current.GetHost().empty())) {
        callback(current);
    }
    NETMGR_LOG_I("registerCallback id:%{public}d.", callbackid);
}

void NetConnClient::UnregisterAppHttpProxyCallback(uint32_t callbackid)
{
    NETMGR_LOG_I("unregisterCallback callbackid:%{public}d.", callbackid);
    std::lock_guard<std::recursive_mutex> notifyLock(httpProxyNotifyMutex_);
    std::lock_guard<std::mutex> lock(appHttpProxyCbMapMutex_);
    appHttpProxyCbMap_.erase(callbackid);
}

HttpProxy NetConnClient::GetAppHttpProxy()
{
    std::lock_guard<std::mutex> lock(appHttpProxyCbMapMutex_);
    return appHttpProxy_;
}

int32_t NetConnClient::SetAppHttpProxy(const HttpProxy &httpProxy)
{
    NETMGR_LOG_I("Enter AppHttpProxy");
    std::unique_lock<std::recursive_mutex> notifyLock(httpProxyNotifyMutex_);
    std::vector<std::pair<uint32_t, std::function<void(const HttpProxy &)>>> callbacks;
    uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(appHttpProxyCbMapMutex_);
        if (appHttpProxy_ == httpProxy) {
            return NETMANAGER_SUCCESS;
        }
        appHttpProxy_ = httpProxy;
        generation = ++appHttpProxyValueGeneration_;
        for (const auto &pair : appHttpProxyCbMap_) {
            callbacks.emplace_back(pair);
        }
    }
    notifyLock.unlock();
    for (const auto &[callbackId, callback] : callbacks) {
        {
            std::lock_guard<std::mutex> lock(appHttpProxyCbMapMutex_);
            if (generation != appHttpProxyValueGeneration_) {
                break;
            }
            if (appHttpProxyCbMap_.find(callbackId) == appHttpProxyCbMap_.end()) {
                continue;
            }
        }
        if (callback) {
            callback(httpProxy);
        }
    }
    NotifyDefaultHttpProxyCallback();
    return NETMANAGER_SUCCESS;
}

int32_t NetConnClient::GetGlobalHttpProxy(HttpProxy &httpProxy)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetGlobalHttpProxy(httpProxy);
}

int32_t NetConnClient::GetDefaultHttpProxy(HttpProxy &httpProxy)
{
    bool appProxySet = false;
    {
        std::lock_guard<std::mutex> lock(appHttpProxyCbMapMutex_);
        if (!appHttpProxy_.GetHost().empty()) {
            httpProxy = appHttpProxy_;
            appProxySet = true;
        }
    }
    if (appProxySet) {
        NETMGR_LOG_D("Return AppHttpProxy:%{public}s:%{public}d",
                     httpProxy.GetHost().c_str(), httpProxy.GetPort());
        return NETMANAGER_SUCCESS;
    }

    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    int32_t bindNetId = 0;
    GetAppNet(bindNetId);
    return proxy->GetDefaultHttpProxy(bindNetId, httpProxy);
}

int32_t NetConnClient::RegisterDefaultHttpProxyStub()
{
    sptr<HttpProxyCallbackStub> stub = new (std::nothrow) HttpProxyCallbackStub();
    if (stub == nullptr) {
        return NETMANAGER_ERR_LOCAL_PTR_NULL;
    }
    stub->SetCallback([this]() { NotifyDefaultHttpProxyCallback(); });
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    int32_t ret = proxy->RegisterHttpProxyCallback(stub);
    if (ret == NETMANAGER_SUCCESS) {
        std::lock_guard<std::mutex> lock(defaultHttpProxyCbMutex_);
        defaultHttpProxyCallbackStub_ = stub;
    }
    return ret;
}

void NetConnClient::NotifyRegisteredDefaultHttpProxyCallbacks(
    const std::vector<std::pair<uint32_t, std::function<void(const HttpProxy &)>>> &callbacks,
    const HttpProxy &httpProxy,
    uint64_t generation)
{
    for (const auto &[callbackId, registeredCallback] : callbacks) {
        {
            std::lock_guard<std::mutex> lock(defaultHttpProxyCbMutex_);
            if (generation != defaultHttpProxyValueGeneration_) {
                break;
            }
            if (defaultHttpProxyCbMap_.find(callbackId) == defaultHttpProxyCbMap_.end()) {
                continue;
            }
        }
        registeredCallback(httpProxy);
    }
}

void NetConnClient::RegisterDefaultHttpProxyCallbackWithCurrent(
    const std::function<void(const HttpProxy &)> &callback, uint32_t &callbackId, bool firstCallback,
    const HttpProxy &current, std::unique_lock<std::mutex> &lock,
    std::unique_lock<std::recursive_mutex> &notifyLock)
{
    HttpProxy publicProxy = MakePublicHttpProxy(current);
    std::vector<std::pair<uint32_t, std::function<void(const HttpProxy &)>>> callbacksToNotify;
    bool changed = !hasLastDefaultHttpProxy_ || lastDefaultHttpProxy_ != publicProxy;
    if (!firstCallback && changed) {
        for (const auto &item : defaultHttpProxyCbMap_) {
            callbacksToNotify.emplace_back(item);
        }
    }
    lastDefaultHttpProxy_ = publicProxy;
    hasLastDefaultHttpProxy_ = true;
    if (changed) {
        ++defaultHttpProxyValueGeneration_;
    }
    uint64_t generation = defaultHttpProxyValueGeneration_;
    callbackId = AllocateCallbackId(currentDefaultCallbackId_, defaultHttpProxyCbMap_);
    defaultHttpProxyCbMap_[callbackId] = callback;
    lock.unlock();
    notifyLock.unlock();
    callback(publicProxy);
    NotifyRegisteredDefaultHttpProxyCallbacks(callbacksToNotify, publicProxy, generation);
}

int32_t NetConnClient::RegisterDefaultHttpProxyCallback(std::function<void(const HttpProxy &)> callback,
    uint32_t &callbackId)
{
    if (!callback) {
        return NETMANAGER_ERR_LOCAL_PTR_NULL;
    }
    std::unique_lock<std::recursive_mutex> notifyLock(httpProxyNotifyMutex_);
    bool firstCallback = false;
    {
        std::lock_guard<std::mutex> lock(defaultHttpProxyCbMutex_);
        firstCallback = defaultHttpProxyCbMap_.empty();
    }
    if (firstCallback) {
        int32_t ret = RegisterDefaultHttpProxyStub();
        if (ret != NETMANAGER_SUCCESS) {
            return ret;
        }
    }
    HttpProxy current;
    int32_t ret = GetDefaultHttpProxy(current);
    std::unique_lock<std::mutex> lock(defaultHttpProxyCbMutex_);
    if (ret != NETMANAGER_SUCCESS) {
        callbackId = AllocateCallbackId(currentDefaultCallbackId_, defaultHttpProxyCbMap_);
        defaultHttpProxyCbMap_[callbackId] = callback;
        return NETMANAGER_SUCCESS;
    }
    RegisterDefaultHttpProxyCallbackWithCurrent(callback, callbackId, firstCallback, current, lock, notifyLock);
    return NETMANAGER_SUCCESS;
}

void NetConnClient::UnregisterDefaultHttpProxyCallback(uint32_t callbackId)
{
    std::lock_guard<std::recursive_mutex> notifyLock(httpProxyNotifyMutex_);
    sptr<HttpProxyCallbackStub> callbackStub;
    {
        std::lock_guard<std::mutex> lock(defaultHttpProxyCbMutex_);
        defaultHttpProxyCbMap_.erase(callbackId);
        if (!defaultHttpProxyCbMap_.empty() || defaultHttpProxyCallbackStub_ == nullptr) {
            return;
        }
        callbackStub = defaultHttpProxyCallbackStub_;
        defaultHttpProxyCallbackStub_ = nullptr;
        hasLastDefaultHttpProxy_ = false;
    }
    callbackStub->SetCallback(nullptr);
    sptr<INetConnService> proxy = GetProxy();
    if (proxy != nullptr) {
        proxy->UnregisterHttpProxyCallback(callbackStub);
    }
}

void NetConnClient::NotifyDefaultHttpProxyCallback()
{
    std::unique_lock<std::recursive_mutex> notifyLock(httpProxyNotifyMutex_);
    {
        std::lock_guard<std::mutex> lock(defaultHttpProxyCbMutex_);
        if (defaultHttpProxyCbMap_.empty()) {
            return;
        }
    }
    HttpProxy current;
    if (GetDefaultHttpProxy(current) != NETMANAGER_SUCCESS) {
        return;
    }
    HttpProxy publicProxy = MakePublicHttpProxy(current);
    std::vector<std::pair<uint32_t, std::function<void(const HttpProxy &)>>> callbacks;
    uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(defaultHttpProxyCbMutex_);
        if (defaultHttpProxyCbMap_.empty()) {
            return;
        }
        if (hasLastDefaultHttpProxy_ && lastDefaultHttpProxy_ == publicProxy) {
            return;
        }
        lastDefaultHttpProxy_ = publicProxy;
        hasLastDefaultHttpProxy_ = true;
        generation = ++defaultHttpProxyValueGeneration_;
        for (const auto &item : defaultHttpProxyCbMap_) {
            callbacks.emplace_back(item);
        }
    }
    notifyLock.unlock();
    for (const auto &[callbackId, callback] : callbacks) {
        {
            std::lock_guard<std::mutex> lock(defaultHttpProxyCbMutex_);
            if (generation != defaultHttpProxyValueGeneration_) {
                break;
            }
            if (defaultHttpProxyCbMap_.find(callbackId) == defaultHttpProxyCbMap_.end()) {
                continue;
            }
        }
        callback(publicProxy);
    }
}

void NetConnClient::ResetRefreshState()
{
    std::lock_guard<std::mutex> innerLock(refreshCbMutex_);
    refreshInProgress_ = false;
    refreshCallbackStub_ = nullptr;
    pendingRefreshCallbacks_.clear();
}

int32_t NetConnClient::PrepareRefreshCallback(const std::function<void(int32_t, const HttpProxy &)> &callback,
                                              bool &needSendRequest)
{
    std::unique_lock<std::mutex> lock(refreshCbMutex_);
    needSendRequest = !refreshInProgress_;
    refreshInProgress_ = true;
    pendingRefreshCallbacks_.push_back(callback);

    if (!needSendRequest) {
        NETMGR_LOG_I("RefreshGlobalHttpProxy: reuse existing refresh");
        return NETMANAGER_SUCCESS;
    }

    refreshCallbackStub_ = new (std::nothrow) RefreshHttpProxyCallbackStub();
    if (refreshCallbackStub_ == nullptr) {
        NETMGR_LOG_E("RefreshGlobalHttpProxy: create stub failed");
        refreshInProgress_ = false;
        pendingRefreshCallbacks_.clear();
        return NETMANAGER_ERR_INTERNAL;
    }
    refreshCallbackStub_->SetRefreshCallback([this](int32_t result, const HttpProxy &httpProxy) {
        std::vector<std::function<void(int32_t, const HttpProxy &)>> callbacks;
        {
            std::lock_guard<std::mutex> innerLock(refreshCbMutex_);
            callbacks = std::move(pendingRefreshCallbacks_);
            pendingRefreshCallbacks_.clear();
            refreshInProgress_ = false;
            refreshCallbackStub_ = nullptr;
        }
        for (auto &cb : callbacks) {
            cb(result, httpProxy);
        }
    });
    lock.unlock();
    return NETMANAGER_SUCCESS;
}

int32_t NetConnClient::SendRefreshHttpProxyRequest(const sptr<IRefreshHttpProxyCallback> &stub)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        ResetRefreshState();
        return NETMANAGER_ERR_INTERNAL;
    }
    int32_t ret = proxy->RefreshGlobalHttpProxy(stub);
    if (ret != NETMANAGER_SUCCESS) {
        NETMGR_LOG_E("RefreshGlobalHttpProxy failed: %{public}d", ret);
        ResetRefreshState();
    }
    return ret;
}

int32_t NetConnClient::RefreshGlobalHttpProxy(const std::function<void(int32_t, const HttpProxy &)> &callback)
{
    if (callback == nullptr) {
        NETMGR_LOG_E("callback is nullptr");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    bool needSendRequest = false;
    int32_t ret = PrepareRefreshCallback(callback, needSendRequest);
    if (ret != NETMANAGER_SUCCESS || !needSendRequest) {
        return ret;
    }
    return SendRefreshHttpProxyRequest(refreshCallbackStub_);
}

int32_t NetConnClient::SetPacUrl(const std::string &pacUrl)
{
    NETMGR_LOG_I("Enter SetPacUrl");

    if (pacUrl.empty() || pacUrl.length() > MAX_URL_LEN) {
        NETMGR_LOG_E("pacUrl is invalid.");
        return NETMANAGER_ERR_INVALID_PARAMETER;
    }
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->SetPacUrl(pacUrl);
}

int32_t NetConnClient::GetPacUrl(std::string &pacUrl)
{
    NETMGR_LOG_I("Enter GetPacUrl");

    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetPacUrl(pacUrl);
}

int32_t NetConnClient::QueryTraceRoute(const std::string &destination, int32_t maxJumpNumber, int32_t packetsType,
                                       std::string &traceRouteInfo, bool isCallerNative)
{
    if (!isCallerNative) {
        if (destination == "" || maxJumpNumber <= 0 || maxJumpNumber > NETCONN_MAX_JUMP_NUM) {
            return NETMANAGER_ERR_INVALID_PARAMETER;
        }
        if (packetsType != NETCONN_PACKETS_ICMP && packetsType != NETCONN_PACKETS_UDP) {
            return NETMANAGER_ERR_INVALID_PARAMETER;
        }
    }
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->QueryTraceRoute(destination, maxJumpNumber, packetsType, traceRouteInfo, isCallerNative);
}

int32_t NetConnClient::SetProxyMode(const OHOS::NetManagerStandard::ProxyModeType mode)
{
    NETMGR_LOG_I("Enter SetProxyMode");

    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->SetProxyMode(mode);
}

int32_t NetConnClient::GetProxyMode(OHOS::NetManagerStandard::ProxyModeType &mode)
{
    NETMGR_LOG_I("Enter GetProxyMode");

    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetProxyMode(mode);
}

int32_t NetConnClient::SetPacFileUrl(const std::string &pacUrl)
{
    NETMGR_LOG_I("Enter SetPacFileUrl");

    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->SetPacFileUrl(pacUrl);
}

int32_t NetConnClient::GetPacFileUrl(std::string &pacUrl)
{
    NETMGR_LOG_I("Enter GetPacFileUrl");

    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetPacFileUrl(pacUrl);
}

int32_t NetConnClient::FindProxyForURL(const std::string &url, std::string &proxyStr, const std::string host)
{
    NETMGR_LOG_I("Enter FindProxyForURL");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->FindProxyForURL(url, host, proxyStr);
}

int32_t NetConnClient::GetNetIdByIdentifier(const std::string &ident, std::list<int32_t> &netIdList)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetNetIdByIdentifier(ident, netIdList);
}

int32_t NetConnClient::SetAppNet(int32_t netId)
{
    if (netId < MIN_VALID_NETID && netId != 0) {
        return NET_CONN_ERR_INVALID_NETWORK;
    }
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    int32_t ret = proxy->SetAppNet(netId);
    if (ret != NETMANAGER_SUCCESS) {
        return ret;
    }

    SetNetForApp(netId);
    NotifyDefaultHttpProxyCallback();
    return NETMANAGER_SUCCESS;
}

int32_t NetConnClient::GetAppNet(int32_t &netId)
{
    netId = GetNetForApp();
    return NETMANAGER_SUCCESS;
}

int32_t NetConnClient::ProtectProcessNet()
{
    SetProtectFromVpn();
    return NETMANAGER_SUCCESS;
}

int32_t NetConnClient::RegisterNetInterfaceCallback(const sptr<INetInterfaceStateCallback> &callback)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->RegisterNetInterfaceCallback(callback);
}

int32_t NetConnClient::UnregisterNetInterfaceCallback(const sptr<INetInterfaceStateCallback> &callback)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->UnregisterNetInterfaceCallback(callback);
}

int32_t NetConnClient::GetNetInterfaceConfiguration(const std::string &iface, NetInterfaceConfiguration &config)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetNetInterfaceConfiguration(iface, config);
}

int32_t NetConnClient::SetNetInterfaceIpAddress(const std::string &iface, const std::string &ipAddress)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->SetNetInterfaceIpAddress(iface, ipAddress);
}

int32_t NetConnClient::SetInterfaceUp(const std::string &iface)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->SetInterfaceUp(iface);
}

int32_t NetConnClient::SetInterfaceDown(const std::string &iface)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->SetInterfaceDown(iface);
}

int32_t NetConnClient::AddNetworkRoute(int32_t netId, const std::string &ifName, const std::string &destination,
                                       const std::string &nextHop)
{
    NETMGR_LOG_I("AddNetworkRoute client in.");
    if (ifName.empty() || ifName.length() >= MAX_INTERFACE_NAME_LEN) {
        NETMGR_LOG_E("ifName is invalid.");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    if (destination.empty() || destination.length() >= MAX_NETWORK_ROUTE_PARAM_LEN) {
        NETMGR_LOG_E("destination is invalid.");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    if (nextHop.length() >= MAX_IP_ADDR_LEN) {
        NETMGR_LOG_E("nextHop is invalid.");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->AddNetworkRoute(netId, ifName, destination, nextHop);
}

int32_t NetConnClient::RemoveNetworkRoute(int32_t netId, const std::string &ifName, const std::string &destination,
                                          const std::string &nextHop)
{
    NETMGR_LOG_I("RemoveNetworkRoute client in.");
    if (ifName.empty() || ifName.length() >= MAX_INTERFACE_NAME_LEN) {
        NETMGR_LOG_E("ifName is invalid.");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    if (destination.empty() || destination.length() >= MAX_NETWORK_ROUTE_PARAM_LEN) {
        NETMGR_LOG_E("destination is invalid.");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    if (nextHop.length() >= MAX_IP_ADDR_LEN) {
        NETMGR_LOG_E("nextHop is invalid.");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->RemoveNetworkRoute(netId, ifName, destination, nextHop);
}

int32_t NetConnClient::AddInterfaceAddress(const std::string &ifName, const std::string &ipAddr, int32_t prefixLength)
{
    NETMGR_LOG_I("AddInterfaceAddress client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->AddInterfaceAddress(ifName, ipAddr, prefixLength);
}

int32_t NetConnClient::DelInterfaceAddress(const std::string &ifName, const std::string &ipAddr, int32_t prefixLength)
{
    NETMGR_LOG_I("DelInterfaceAddress client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->DelInterfaceAddress(ifName, ipAddr, prefixLength);
}

int32_t NetConnClient::AddStaticArp(const std::string &ipAddr, const std::string &macAddr, const std::string &ifName)
{
    NETMGR_LOG_I("AddStaticArp client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->AddStaticArp(ipAddr, macAddr, ifName);
}

int32_t NetConnClient::DelStaticArp(const std::string &ipAddr, const std::string &macAddr, const std::string &ifName)
{
    NETMGR_LOG_I("DelStaticArp client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->DelStaticArp(ipAddr, macAddr, ifName);
}

int32_t NetConnClient::AddStaticIpv6Addr(const std::string &ipv6Addr, const std::string &macAddr,
                                         const std::string &ifName)
{
    NETMGR_LOG_I("AddStaticIpv6Addr client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->AddStaticIpv6Addr(ipv6Addr, macAddr, ifName);
}

int32_t NetConnClient::DelStaticIpv6Addr(const std::string &ipv6Addr, const std::string &macAddr,
                                         const std::string &ifName)
{
    NETMGR_LOG_I("DelStaticIpv6Addr client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->DelStaticIpv6Addr(ipv6Addr, macAddr, ifName);
}

int32_t NetConnClient::RegisterSlotType(uint32_t supplierId, int32_t type)
{
    NETMGR_LOG_I("RegisterSlotType client in.supplierId[%{public}d] type[%{public}d]", supplierId, type);
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->RegisterSlotType(supplierId, type);
}

int32_t NetConnClient::GetSlotType(std::string &type)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->GetSlotType(type);
}

int32_t NetConnClient::FactoryResetNetwork()
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    return proxy->FactoryResetNetwork();
}

int32_t NetConnClient::RegisterNetFactoryResetCallback(const sptr<INetFactoryResetCallback> &callback)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->RegisterNetFactoryResetCallback(callback);
}

int32_t NetConnClient::IsPreferCellularUrl(const std::string &url, PreferCellularType &preferCellular)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->IsPreferCellularUrl(url, preferCellular);
}

int32_t NetConnClient::RegisterPreAirplaneCallback(const sptr<IPreAirplaneCallback> callback)
{
    NETMGR_LOG_D("RegisterPreAirplaneCallback client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    int32_t ret = proxy->RegisterPreAirplaneCallback(callback);
    if (ret == NETMANAGER_SUCCESS) {
        NETMGR_LOG_D("RegisterPreAirplaneCallback success, save callback.");
        std::unique_lock<std::shared_mutex> lock(preAirplaneCallbackMutex_);
        preAirplaneCallback_ = callback;
    }

    return ret;
}

int32_t NetConnClient::UnregisterPreAirplaneCallback(const sptr<IPreAirplaneCallback> callback)
{
    NETMGR_LOG_D("UnregisterPreAirplaneCallback client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }

    int32_t ret = proxy->UnregisterPreAirplaneCallback(callback);
    if (ret == NETMANAGER_SUCCESS) {
        NETMGR_LOG_D("UnregisterPreAirplaneCallback success,delete callback.");
        std::unique_lock<std::shared_mutex> lock(preAirplaneCallbackMutex_);
        preAirplaneCallback_ = nullptr;
    }

    return ret;
}

int32_t NetConnClient::UpdateSupplierScore(uint32_t supplierId, uint32_t detectionStatus)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr.");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->UpdateSupplierScore(supplierId, detectionStatus);
}

int32_t NetConnClient::GetDefaultSupplierId(NetBearType bearerType, const std::string &ident, uint32_t &supplierId)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr.");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetDefaultSupplierId(bearerType, ident, supplierId);
}

std::optional<int32_t> NetConnClient::ObtainTargetApiVersionForSelf()
{
    void *handler = dlopen(LIB_NET_BUNDLE_UTILS_PATH.c_str(), RTLD_LAZY | RTLD_NODELETE);
    if (handler == nullptr) {
        NETMGR_LOG_E("load lib failed, reason : %{public}s", dlerror());
        return std::nullopt;
    }
    struct DlCloseDeleter {
        void operator()(void *h) const
        {
            dlclose(h);
        }
    };
    std::unique_ptr<void, DlCloseDeleter> handlerGuard(handler);
    using GetNetBundleClass = INetBundle *(*)();
    auto getNetBundle = (GetNetBundleClass)dlsym(handler, "GetNetBundle");
    if (getNetBundle == nullptr) {
        NETMGR_LOG_E("GetNetBundle failed, reason : %{public}s", dlerror());
        return std::nullopt;
    }
    auto netBundle = getNetBundle();
    if (netBundle == nullptr) {
        NETMGR_LOG_E("netBundle is nullptr");
        return std::nullopt;
    }
    auto result = netBundle->ObtainTargetApiVersionForSelf();
    return result;
}

bool NetConnClient::IsAPIVersionSupported(int targetApiVersion)
{
    auto currentApiVersion = ObtainTargetApiVersionForSelf();
    if (!currentApiVersion.has_value()) {
        NETMGR_LOG_W("Failed to get API version, using fail-secure default");
        return false;
    }
    return currentApiVersion.value() >= targetApiVersion;
}

std::optional<std::string> NetConnClient::ObtainBundleNameForSelf()
{
    static auto bundleName = ObtainBundleNameFromBundleMgr();
    return bundleName;
}

std::optional<std::string> NetConnClient::ObtainBundleNameFromBundleMgr()
{
    void *handler = dlopen(LIB_NET_BUNDLE_UTILS_PATH.c_str(), RTLD_LAZY | RTLD_NODELETE);
    if (handler == nullptr) {
        NETMGR_LOG_E("load lib failed, reason : %{public}s", dlerror());
        return std::nullopt;
    }
    struct DlCloseDeleter {
        void operator()(void *h) const
        {
            dlclose(h);
        }
    };
    std::unique_ptr<void, DlCloseDeleter> handlerGuard(handler);
    using GetNetBundleClass = INetBundle *(*)();
    auto getNetBundle = (GetNetBundleClass)dlsym(handler, "GetNetBundle");
    if (getNetBundle == nullptr) {
        NETMGR_LOG_E("GetNetBundle failed, reason : %{public}s", dlerror());
        return std::nullopt;
    }
    auto netBundle = getNetBundle();
    if (netBundle == nullptr) {
        NETMGR_LOG_E("netBundle is nullptr");
        return std::nullopt;
    }
    auto result = netBundle->ObtainBundleNameForSelf();
    return result;
}

int32_t NetConnClient::CloseSocketsUid(int32_t netId, uint32_t uid)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->CloseSocketsUid(netId, uid);
}

int32_t NetConnClient::GetSpecificNet(NetBearType bearerType, std::list<int32_t> &netIdList)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetSpecificNet(bearerType, netIdList);
}

int32_t NetConnClient::GetSpecificNetByIdent(NetBearType bearerType, const std::string &ident,
                                             std::list<int32_t> &netIdList)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("GetSpecificNetByIdent proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetSpecificNetByIdent(bearerType, ident, netIdList);
}

int32_t NetConnClient::SetAppIsFrozened(uint32_t uid, bool isFrozened)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->SetAppIsFrozened(uid, isFrozened);
}

int32_t NetConnClient::IsDeadFlowResetTargetBundle(const std::string &bundleName, bool &flag)
{
    sptr<INetConnService> proxy = GetProxy();
    // LCOV_EXCL_START
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    // LCOV_EXCL_STOP
    return proxy->IsDeadFlowResetTargetBundle(bundleName, flag);
}

int32_t NetConnClient::EnableAppFrozenedCallbackLimitation(bool flag)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->EnableAppFrozenedCallbackLimitation(flag);
}

int32_t NetConnClient::SetReuseSupplierId(uint32_t supplierId, uint32_t reuseSupplierId, bool isReused)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->SetReuseSupplierId(supplierId, reuseSupplierId, isReused);
}

int32_t NetConnClient::GetNetExtAttribute(const NetHandle &netHandle, std::string &netExtAttribute)
{
    NETMGR_LOG_D("GetNetExtAttribute client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("GetNetExtAttribute proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetNetExtAttribute(netHandle.GetNetId(), netExtAttribute);
}

int32_t NetConnClient::SetNetExtAttribute(const NetHandle &netHandle, const std::string &netExtAttribute)
{
    NETMGR_LOG_D("SetNetExtAttribute client in.");
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("GetSpecificNetByIdent proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->SetNetExtAttribute(netHandle.GetNetId(), netExtAttribute);
}

int32_t NetConnClient::RenewDhcp(const NetHandle &netHandle)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("RenewDhcp proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->RenewDhcp(netHandle.GetNetId());
}

NetConnClient::NetConnCallbackManager::NetConnCallbackManager(std::shared_ptr<ffrt::queue> &ffrtQueue)
    : quiesceMutex_(std::make_unique<ffrt::mutex>()),
      quiesceCv_(std::make_unique<ffrt::condition_variable>()),
      ffrtQueue_(ffrtQueue)
{
}

NetConnClient::NetConnCallbackManager::~NetConnCallbackManager() = default;

NetConnClient::NetConnCallbackManager::DispatchContext &NetConnClient::NetConnCallbackManager::CurrentDispatchCtx()
{
    static thread_local DispatchContext currentDispatchCtx;
    return currentDispatchCtx;
}

// RAII guard (per callback): the guard owns the sole in-task strong reference to the callback
// object, takes the in-flight count via Acquire() inside the same critical section as the
// registration re-check, and on any exit path (including exception unwinding) clears the
// per-thread dispatch context, releases the strong reference and only then returns the count via
// FinishDispatch. The release-then-notify order is what the dlclose safety contract relies on:
// the callback object destructor may run user .so code, so it must finish while the in-flight
// count is still held; a quiesce waiter must never observe quiescence while the callback object
// is still pending destruction.
NetConnClient::NetConnCallbackManager::DispatchGuard::DispatchGuard(const sptr<NetConnCallbackManager> &mgr,
                                                                    const sptr<INetConnCallback> &cb)
    : mgr_(mgr), cb_(cb), key_(cb.GetRefPtr())
{
}

bool NetConnClient::NetConnCallbackManager::DispatchGuard::Acquire()
{
    if (cb_ == nullptr || key_ == nullptr) {
        return false;
    }
    std::lock_guard<ffrt::mutex> lock(*mgr_->quiesceMutex_);
    ++mgr_->activeCount_[key_];
    acquired_ = true;
    return true;
}

NetConnClient::NetConnCallbackManager::DispatchGuard::~DispatchGuard()
{
    // The dispatch context must stay alive across the user callback destruction: when this guard
    // releases the last strong reference the user destructor runs, and a re-entry
    // UnregisterNetConnCallback(this) from that destructor must still hit the TLS fast path -- the
    // in-flight count held by THIS thread has not been returned yet, so the quiesce predicate
    // would otherwise spin to the timeout on the shared serial queue worker and falsely report
    // NET_CONN_ERR_CALLBACK_QUIESCE_TIMEOUT. Guards on one thread never nest (dispatch tasks are
    // serialized on the queue), so the single context entry equals a per-thread held-key set.
    // The strong reference is still released before the count is returned, preserving the
    // release-then-notify order of the dlclose contract, and the context is cleared last so no
    // stale entry leaks to the next task on this worker thread.
    cb_ = nullptr;
    if (acquired_) {
        mgr_->FinishDispatch(key_);
    }
    CurrentDispatchCtx() = DispatchContext{};
}

void NetConnClient::NetConnCallbackManager::FinishDispatch(const INetConnCallback *key)
{
    std::lock_guard<ffrt::mutex> lock(*quiesceMutex_);
    auto it = activeCount_.find(key);
    if (it == activeCount_.end()) {
        return;
    }
    if (--(it->second) == 0) {
        activeCount_.erase(it);
        quiesceCv_->notify_all();
    }
}

int32_t NetConnClient::NetConnCallbackManager::WaitQuiesce(const sptr<INetConnCallback> &callback)
{
    const INetConnCallback *key = callback.GetRefPtr();
    if (CurrentDispatchCtx().manager == this && CurrentDispatchCtx().callback == key) {
        return NETMANAGER_SUCCESS;
    }
    std::unique_lock<ffrt::mutex> lock(*quiesceMutex_);
    bool quiesced =
        quiesceCv_->wait_for(lock, std::chrono::milliseconds(NET_CONN_CALLBACK_QUIESCE_TIMEOUT_MS), [this, key]() {
            auto it = activeCount_.find(key);
            return it == activeCount_.end() || it->second == 0;
        });
    if (!quiesced) {
        NETMGR_LOG_E("Callback quiesce timeout, cb=%{private}p", key);
        return NET_CONN_ERR_CALLBACK_QUIESCE_TIMEOUT;
    }
    return NETMANAGER_SUCCESS;
}

bool NetConnClient::NetConnCallbackManager::TryAcquireForDispatch(DispatchGuard &guard, uint64_t snapshotVersion)
{
    std::shared_lock<std::shared_mutex> lock(netConnCallbackListMutex_);
    bool registered = false;
    if (netConnCallbackListVersion_ == snapshotVersion) {
        // Fast path (review 3): the callback list has not changed under this lock since the
        // snapshot was taken, so every snapshot member is still registered and the per-callback
        // O(n) re-scan is skipped -- event dispatch stays O(n) in the registration-stable case
        // instead of O(n^2). Any Add/Remove/Unregister bumps the version and falls back to the
        // exact linear re-scan below.
        registered = true;
    } else {
        for (const auto &item : netConnCallbackList_) {
            if (item.GetRefPtr() == guard.Key()) {
                registered = true;
                break;
            }
        }
    }
    // Take the in-flight count in the same critical section as the existence check: a concurrent
    // unregister removes the callback from this list before waiting for quiesce, so once the count
    // is taken here the waiter can never miss it, and a counted callback can never be dispatched
    // to after unregister returned. Per-callback counting also keeps the quiesce window equal to
    // the execution window of THIS callback only, so unregistering a same-batch peer that has not
    // started executing does not wait for it.
    if (registered) {
        guard.Acquire();
    }
    return registered;
}

template <typename Invoke> int32_t NetConnClient::NetConnCallbackManager::SubmitDispatch(Invoke &&invoke)
{
    if (ffrtQueue_ == nullptr) {
        NETMGR_LOG_E("ffrtQueue_ is nullptr");
        return NETMANAGER_ERR_LOCAL_PTR_NULL;
    }
    sptr<NetConnCallbackManager> self = this;
    ffrtQueue_->submit([self, invoke = std::forward<Invoke>(invoke)]() {
        std::list<sptr<INetConnCallback>> live;
        uint64_t snapshotVersion = 0;
        {
            std::shared_lock<std::shared_mutex> lock(self->netConnCallbackListMutex_);
            live = self->netConnCallbackList_;
            snapshotVersion = self->netConnCallbackListVersion_;
        }
        while (!live.empty()) {
            DispatchGuard guard{self, live.front()};
            live.pop_front();
            if (!self->TryAcquireForDispatch(guard, snapshotVersion)) {
                continue;
            }
            self->CurrentDispatchCtx() = DispatchContext{self.GetRefPtr(), guard.Key()};
            invoke(guard.Cb());
        }
    });
    return NETMANAGER_SUCCESS;
}

int32_t NetConnClient::NetConnCallbackManager::NetAvailable(sptr<NetHandle> &netHandle)
{
    if (netHandle == nullptr) {
        NETMGR_LOG_E("netHandle is nullptr");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    std::unique_lock<std::mutex> handlerLock(netHandlerMutex_);
    netHandle_ = sptr<NetHandle>::MakeSptr(netHandle->GetNetId());
    isNetStateUpdated_ = true;
    handlerLock.unlock();
    return SubmitDispatch([netId = netHandle->GetNetId()](const sptr<INetConnCallback> &cb) {
        sptr<NetHandle> tmpNetHandler = sptr<NetHandle>::MakeSptr(netId);
        cb->NetAvailable(tmpNetHandler);
    });
}

int32_t NetConnClient::NetConnCallbackManager::NetCapabilitiesChange(sptr<NetHandle> &netHandle,
                                                                     const sptr<NetAllCapabilities> &netAllCap)
{
    if (netHandle == nullptr) {
        NETMGR_LOG_E("netHandle is nullptr");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    std::unique_lock<std::mutex> handlerLock(netHandlerMutex_);
    if (netHandle_ != nullptr && netHandle->GetNetId() == netHandle_->GetNetId()) {
        netAllCap_ = netAllCap;
    }
    handlerLock.unlock();
    sptr<NetAllCapabilities> tmpNetAllCap = nullptr;
    if (netAllCap != nullptr) {
        tmpNetAllCap = sptr<NetAllCapabilities>::MakeSptr(*netAllCap);
    }
    return SubmitDispatch([netId = netHandle->GetNetId(), tmpNetAllCap](const sptr<INetConnCallback> &cb) {
        sptr<NetHandle> tmpNetHandler = sptr<NetHandle>::MakeSptr(netId);
        cb->NetCapabilitiesChange(tmpNetHandler, tmpNetAllCap);
    });
}

int32_t NetConnClient::NetConnCallbackManager::NetConnectionPropertiesChange(sptr<NetHandle> &netHandle,
                                                                             const sptr<NetLinkInfo> &info)
{
    if (netHandle == nullptr) {
        NETMGR_LOG_E("netHandle is nullptr");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    std::unique_lock<std::mutex> handlerLock(netHandlerMutex_);
    if (netHandle_ != nullptr && netHandle->GetNetId() == netHandle_->GetNetId()) {
        netLinkInfo_ = info;
    }
    handlerLock.unlock();
    sptr<NetLinkInfo> tmpInfo = nullptr;
    if (info != nullptr) {
        tmpInfo = sptr<NetLinkInfo>::MakeSptr(*info);
    }
    return SubmitDispatch([netId = netHandle->GetNetId(), tmpInfo](const sptr<INetConnCallback> &cb) {
        sptr<NetHandle> tmpNetHandler = sptr<NetHandle>::MakeSptr(netId);
        cb->NetConnectionPropertiesChange(tmpNetHandler, tmpInfo);
    });
}

int32_t NetConnClient::NetConnCallbackManager::NetLost(sptr<NetHandle> &netHandle)
{
    if (netHandle == nullptr) {
        NETMGR_LOG_E("netHandle is nullptr");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    std::unique_lock<std::mutex> handlerLock(netHandlerMutex_);
    if (netHandle_ != nullptr && netHandle->GetNetId() == netHandle_->GetNetId()) {
        netHandle_ = nullptr;
        netAllCap_ = nullptr;
        netLinkInfo_ = nullptr;
    }
    isNetStateUpdated_ = true;
    handlerLock.unlock();
    return SubmitDispatch([netId = netHandle->GetNetId()](const sptr<INetConnCallback> &cb) {
        sptr<NetHandle> tmpNetHandler = sptr<NetHandle>::MakeSptr(netId);
        cb->NetLost(tmpNetHandler);
    });
}

int32_t NetConnClient::NetConnCallbackManager::NetUnavailable()
{
    std::unique_lock<std::mutex> handlerLock(netHandlerMutex_);
    netHandle_ = nullptr;
    isNetStateUpdated_ = true;
    handlerLock.unlock();
    return SubmitDispatch([](const sptr<INetConnCallback> &cb) { cb->NetUnavailable(); });
}

int32_t NetConnClient::NetConnCallbackManager::NetBlockStatusChange(sptr<NetHandle> &netHandle, bool blocked)
{
   if (netHandle == nullptr) {
        NETMGR_LOG_E("netHandle is nullptr");
        return NETMANAGER_ERR_PARAMETER_ERROR;
    }
    return SubmitDispatch([netId = netHandle->GetNetId(), blocked](const sptr<INetConnCallback> &cb) {
        sptr<NetHandle> tmpNetHandler = sptr<NetHandle>::MakeSptr(netId);
        cb->NetBlockStatusChange(tmpNetHandler, blocked);
    });
}

int32_t NetConnClient::NetConnCallbackManager::AddNetConnCallback(const sptr<INetConnCallback> &callback)
{
    if (callback == nullptr) {
        return NETMANAGER_ERR_LOCAL_PTR_NULL;
    }
    std::unique_lock<std::shared_mutex> lock(netConnCallbackListMutex_);
    for (auto &cb : netConnCallbackList_) {
        if (cb == callback) {
            return NET_CONN_ERR_SAME_CALLBACK;
        }
    }
    netConnCallbackList_.push_back(callback);
    // Bump the registration-list version on every actual membership change (review 3): SubmitDispatch
    // snapshots it to skip the per-callback re-scan while the list stays unchanged.
    ++netConnCallbackListVersion_;
    lock.unlock();
    std::unique_lock<std::mutex> handlerLock(netHandlerMutex_);
    if (!isNetStateUpdated_) {
        return NETMANAGER_SUCCESS;
    }
    sptr<NetHandle> tempNetHandler(netHandle_);
    sptr<NetAllCapabilities> tempNetAllCap(netAllCap_);
    sptr<NetLinkInfo> tempNetLinkInfo(netLinkInfo_);
    handlerLock.unlock();
    return SubmitBackfillDispatch(callback, tempNetHandler, tempNetAllCap, tempNetLinkInfo);
}

int32_t NetConnClient::NetConnCallbackManager::SubmitBackfillDispatch(const sptr<INetConnCallback> &callback,
                                                                      const sptr<NetHandle> &tempNetHandler,
                                                                      const sptr<NetAllCapabilities> &tempNetAllCap,
                                                                      const sptr<NetLinkInfo> &tempNetLinkInfo)
{
// LCOV_EXCL_START
#ifndef NETMANAGER_TEST
    if (ffrtQueue_ == nullptr) {
        NETMGR_LOG_E("ffrtQueue_ is nullptr");
        return NETMANAGER_ERR_LOCAL_PTR_NULL;
    }
    sptr<NetConnCallbackManager> self = this;
    wptr<INetConnCallback> watchCb = callback;
    ffrtQueue_->submit([self, watchCb, tempNetHandler, tempNetAllCap, tempNetLinkInfo]() {
        sptr<INetConnCallback> target = watchCb.promote();
        if (target == nullptr) {
            return;
        }
        // The guard owns the sole in-task strong reference and keeps the same destruction order
        // contract as SubmitDispatch: release the user reference first, then return the count.
        DispatchGuard guard{self, target};
        target = nullptr;
        bool registered = false;
        {
            std::shared_lock<std::shared_mutex> lock(self->netConnCallbackListMutex_);
            for (const auto &cb : self->netConnCallbackList_) {
                if (cb.GetRefPtr() == guard.Key()) {
                    registered = true;
                    break;
                }
            }
            // Count inside the registration critical section, same ordering contract as
            // SubmitDispatch: a concurrent unregister either sees the entry removed from the list
            // before any count is taken, or must wait for the count to drop.
            if (registered) {
                guard.Acquire();
            }
        }
        if (!registered) {
            return;
        }
        self->CurrentDispatchCtx() = DispatchContext{self.GetRefPtr(), guard.Key()};
        if (tempNetHandler != nullptr) {
            sptr<NetHandle> netHandler = sptr<NetHandle>::MakeSptr(tempNetHandler->GetNetId());
            guard.Cb()->NetAvailable(netHandler);
            if (tempNetAllCap != nullptr) {
                guard.Cb()->NetCapabilitiesChange(netHandler, tempNetAllCap);
            }
            if (tempNetLinkInfo != nullptr) {
                guard.Cb()->NetConnectionPropertiesChange(netHandler, tempNetLinkInfo);
            }
        } else {
            guard.Cb()->NetUnavailable();
        }
    });
#endif
    // LCOV_EXCL_STOP
    return NETMANAGER_SUCCESS;
}

int32_t NetConnClient::NetConnCallbackManager::BackfillAllCallbacks()
{
    std::unique_lock<std::mutex> handlerLock(netHandlerMutex_);
    sptr<NetHandle> tempNetHandler(netHandle_);
    sptr<NetAllCapabilities> tempNetAllCap(netAllCap_);
    sptr<NetLinkInfo> tempNetLinkInfo(netLinkInfo_);
    bool netStateUpdated = isNetStateUpdated_;
    handlerLock.unlock();
    if (!netStateUpdated) {
        return NETMANAGER_SUCCESS;
    }
    std::list<sptr<INetConnCallback>> callbacks;
    {
        std::shared_lock<std::shared_mutex> lock(netConnCallbackListMutex_);
        callbacks = netConnCallbackList_;
    }
    int32_t ret = NETMANAGER_SUCCESS;
    for (const auto &callback : callbacks) {
        int32_t backfillRet = SubmitBackfillDispatch(callback, tempNetHandler, tempNetAllCap, tempNetLinkInfo);
        if (backfillRet != NETMANAGER_SUCCESS) {
            NETMGR_LOG_E("Backfill after restore failed, ret=%{public}d", backfillRet);
            ret = backfillRet;
        }
    }
    return ret;
}

int32_t NetConnClient::NetConnCallbackManager::RemoveNetConnCallback(const sptr<INetConnCallback> &callback)
{
    {
        std::unique_lock<std::shared_mutex> lock(netConnCallbackListMutex_);
        size_t before = netConnCallbackList_.size();
        netConnCallbackList_.remove(callback);
        if (netConnCallbackList_.size() != before) {
            // Bump the registration-list version on every actual membership change (review 3).
            ++netConnCallbackListVersion_;
        }
    }
    return WaitQuiesce(callback);
}

bool NetConnClient::NetConnCallbackManager::HasExistCallback(const sptr<INetConnCallback> &callback)
{
    std::unique_lock<std::shared_mutex> lock(netConnCallbackListMutex_);
    for (auto &cb : netConnCallbackList_) {
        if (cb == callback) {
            return true;
        }
    }
    return false;
}

int32_t NetConnClient::WaitCallbackQuiesce(const std::vector<sptr<NetConnCallbackManager>> &managers,
                                           const sptr<INetConnCallback> &callback)
{
    int32_t ret = NETMANAGER_SUCCESS;
    for (const auto &manager : managers) {
        ret = manager->WaitQuiesce(callback);
        if (ret != NETMANAGER_SUCCESS) {
            return ret;
        }
    }
    return ret;
}

void NetConnClient::SnapshotEmptyManagers(NetConnCallbackManagerMap &netConnCallbackManagerMap,
                                          std::vector<ManagerEntry> &candidates)
{
    std::shared_lock<std::shared_mutex> locker(netConnCallbackManagerMapMutex_);
    for (auto &item : netConnCallbackManagerMap) {
        std::shared_lock<std::shared_mutex> listLock(item.second->netConnCallbackListMutex_);
        if (!item.second->netConnCallbackList_.empty()) {
            continue;
        }
        std::lock_guard<ffrt::mutex> quiesceLock(*item.second->quiesceMutex_);
        // A manager that still has in-flight dispatch counts (for example one whose callback
        // quiesce wait just timed out) must not be unregistered or swept from the map: the retry
        // unregister walks the NOT_FOUND path and can only reach managers still present in the
        // map, so sweeping this entry now would close the only path able to wait for quiescence,
        // while the retry would then be told NOT_FOUND (contract: "safe to release the module")
        // with dispatches still running -- reopening the dlclose crash window.
        if (!item.second->activeCount_.empty()) {
            continue;
        }
        candidates.emplace_back(item.first, item.second);
    }
}

int32_t NetConnClient::UnregisterEmptyManagers(const sptr<INetConnService> &proxy,
                                               const std::vector<ManagerEntry> &candidates,
                                               std::vector<ManagerEntry> &unregistered)
{
    int32_t ret = NETMANAGER_SUCCESS;
    for (auto &candidate : candidates) {
        int32_t unregRet = proxy->UnregisterNetConnCallback(candidate.second);
        if (unregRet != NETMANAGER_SUCCESS) {
            ret = unregRet;
            continue;
        }
        unregistered.push_back(candidate);
    }
    return ret;
}

void NetConnClient::SweepUnregisteredManagers(NetConnCallbackManagerMap &netConnCallbackManagerMap,
                                              const std::vector<ManagerEntry> &unregistered,
                                              std::vector<ManagerEntry> &needRestore)
{
    std::unique_lock<std::shared_mutex> locker(netConnCallbackManagerMapMutex_);
    for (auto &item : unregistered) {
        for (auto iter = netConnCallbackManagerMap.begin(); iter != netConnCallbackManagerMap.end(); ++iter) {
            if (iter->second != item.second) {
                continue;
            }
            bool listEmpty = false;
            {
                std::shared_lock<std::shared_mutex> listLock(iter->second->netConnCallbackListMutex_);
                listEmpty = iter->second->netConnCallbackList_.empty();
            }
            bool hasInFlight = false;
            {
                std::lock_guard<ffrt::mutex> quiesceLock(*iter->second->quiesceMutex_);
                hasInFlight = !iter->second->activeCount_.empty();
            }
            // Same protection as SnapshotEmptyManagers: a manager whose callbacks were all removed
            // while an unregister IPC was in flight but whose dispatches are still running stays in
            // the map (reachable for the quiesce wait), and the entry is simply collected by the
            // next cleanup once the last dispatch finishes. If new callbacks arrived meanwhile, the
            // service subscription is restored instead.
            if (listEmpty && !hasInFlight) {
                netConnCallbackManagerMap.erase(iter);
            } else if (!listEmpty) {
                needRestore.emplace_back(iter->first, iter->second);
            }
            break;
        }
    }
}

int32_t NetConnClient::RestoreManagerSubscriptions(const sptr<INetConnService> &proxy,
                                                   const std::vector<ManagerEntry> &needRestore)
{
    int32_t ret = NETMANAGER_SUCCESS;
    for (auto &item : needRestore) {
        bool isInternalDefault =
            item.first->netCapabilities_.netCaps_.count(NetManagerStandard::NET_CAPABILITY_INTERNAL_DEFAULT) > 0;
        int32_t regRet = NETMANAGER_SUCCESS;
        if (isInternalDefault) {
            regRet = proxy->RequestNetConnection(item.first, item.second, 0);
        } else {
            regRet = proxy->RegisterNetConnCallback(item.first, item.second, 0);
        }
        if (regRet != NETMANAGER_SUCCESS) {
            NETMGR_LOG_E("Restore manager subscription failed, ret=%{public}d", regRet);
            ret = regRet;
            continue;
        }
        // Re-push the cached net state to all local callbacks of the restored manager (review 1d):
        // events routed server-side between the sweep unregister and this restore were lost for
        // them -- the sweep had removed the manager's registration, so the server had nowhere to
        // deliver -- and the manager skips the first-registration backfill path for pre-existing
        // callbacks, so without an explicit backfill they would hold a stale last-known state
        // until the next network change.
        int32_t backfillRet = item.second->BackfillAllCallbacks();
        if (backfillRet != NETMANAGER_SUCCESS) {
            NETMGR_LOG_E("Backfill after restore failed, ret=%{public}d", backfillRet);
        }
    }
    return ret;
}

bool NetConnClient::IsOnDispatchThread()
{
    // A non-empty TLS dispatch context marks this thread as the shared serial queue worker, either
    // running a user callback body or the user destructor / re-entry chain after it: any cleanup
    // IPC executed here would block the single dispatch lane of the whole process (and a
    // NOT_FOUND retry unregister from a destructor would do the sweep twice), so the empty-manager
    // sweep must be skipped on this thread and left to the next caller-side (main thread) path.
    return NetConnCallbackManager::CurrentDispatchCtx().manager != nullptr;
}

int32_t NetConnClient::CleanupEmptyManagers(NetConnCallbackManagerMap &netConnCallbackManagerMap)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("The parameter of proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    // Serialize concurrent sweeps: two threads snapshotting the same empty manager would both
    // issue the server unregister IPC for it (benign but noisy error returns); with the mutex the
    // second sweep re-snapshots after the first one finished and finds nothing left. The lock
    // order stays one-way: cleanupMutex -> managerMapMutex -> listMutex -> quiesceMutex, and no
    // path acquires cleanupEmptyManagersMutex_ while holding any of the inner ones.
    std::lock_guard<ffrt::mutex> sweepLock(*cleanupEmptyManagersMutex_);
    std::vector<ManagerEntry> candidates;
    SnapshotEmptyManagers(netConnCallbackManagerMap, candidates);
    std::vector<ManagerEntry> unregistered;
    int32_t ret = UnregisterEmptyManagers(proxy, candidates, unregistered);
    std::vector<ManagerEntry> needRestore;
    SweepUnregisteredManagers(netConnCallbackManagerMap, unregistered, needRestore);
    // Re-validate the restore targets before touching the service: between the sweep and this
    // point a manager entry may have been emptied again (all its new callbacks unregistered or
    // reaped by another thread), and restoring a subscription for such an entry would leave it
    // registered server-side with no local callbacks until a later unregister happens. Only
    // entries still present in the map with a non-empty callback list are restored.
    std::vector<ManagerEntry> restoreTargets;
    {
        std::shared_lock<std::shared_mutex> locker(netConnCallbackManagerMapMutex_);
        for (auto &item : needRestore) {
            bool stillPresent = false;
            for (auto &entry : netConnCallbackManagerMap) {
                if (entry.second == item.second) {
                    stillPresent = true;
                    break;
                }
            }
            if (!stillPresent) {
                continue;
            }
            std::shared_lock<std::shared_mutex> listLock(item.second->netConnCallbackListMutex_);
            if (item.second->netConnCallbackList_.empty()) {
                continue;
            }
            restoreTargets.emplace_back(item.first, item.second);
        }
    }
    int32_t restoreRet = RestoreManagerSubscriptions(proxy, restoreTargets);
    if (restoreRet != NETMANAGER_SUCCESS) {
        ret = restoreRet;
    }
    return ret;
}

int32_t NetConnClient::UnRegisterNetConnCallbackManager(const sptr<INetConnCallback> &callback,
                                                        NetConnCallbackManagerMap &netConnCallbackManagerMap)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("The parameter of proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    std::vector<sptr<NetConnCallbackManager>> affectedManagers;
    {
        std::unique_lock<std::shared_mutex> locker(netConnCallbackManagerMapMutex_);
        for (auto &item : netConnCallbackManagerMap) {
            if (!item.second->HasExistCallback(callback)) {
                continue;
            }
            {
                std::unique_lock<std::shared_mutex> listLock(item.second->netConnCallbackListMutex_);
                size_t before = item.second->netConnCallbackList_.size();
                item.second->netConnCallbackList_.remove(callback);
                if (item.second->netConnCallbackList_.size() != before) {
                    // Bump the registration-list version on every actual membership change (review 3).
                    ++item.second->netConnCallbackListVersion_;
                }
            }
            affectedManagers.push_back(item.second);
        }
    }
    bool hasQuiesceTimeout = false;
    for (const auto &manager : affectedManagers) {
        int32_t quiesceRet = manager->WaitQuiesce(callback);
        if (quiesceRet != NETMANAGER_SUCCESS) {
            hasQuiesceTimeout = true;
        }
    }
    if (!IsOnDispatchThread()) {
        int32_t cleanupRet = CleanupEmptyManagers(netConnCallbackManagerMap);
        if (cleanupRet != NETMANAGER_SUCCESS) {
            // Best-effort housekeeping for idle managers: its failure must not overwrite the
            // result of THIS unregister (the callback itself was removed and quiesce-checked
            // above), and the affected entry stays for the next sweep.
            NETMGR_LOG_E("CleanupEmptyManagers failed after unregister, ret=%{public}d", cleanupRet);
        }
    }
    return hasQuiesceTimeout ? NET_CONN_ERR_CALLBACK_QUIESCE_TIMEOUT : NETMANAGER_SUCCESS;
}

void NetConnClient::RecoverCallbackAndGlobalProxy(NetConnCallbackManagerMap &netConnCallbackManagerMap)
{
    auto proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return;
    }
    for (auto &it : netConnCallbackManagerMap) {
        bool isInternalDefault =
            it.first->netCapabilities_.netCaps_.count(NetManagerStandard::NET_CAPABILITY_INTERNAL_DEFAULT) > 0;
        int32_t ret = NETMANAGER_SUCCESS;
        if (isInternalDefault) {
            ret = proxy->RequestNetConnection(it.first, it.second, 0);
        } else {
            ret = proxy->RegisterNetConnCallback(it.first, it.second, 0);
        }
        NETMGR_LOG_D("Register result hasNetSpecifier_ %{public}d", ret);
    }
}

int32_t NetConnClient::GetIpNeighTable(std::vector<NetIpMacInfo> &ipMacInfo)
{
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetIpNeighTable(ipMacInfo);
}

int32_t NetConnClient::CreateVlan(const std::string &ifName, uint32_t vlanId)
{
    sptr<INetConnService> proxy = GetProxy();
    // LCOV_EXCL_START This will never happen.
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    // LCOV_EXCL_STOP
    return proxy->CreateVlan(ifName, vlanId);
}

int32_t NetConnClient::DestroyVlan(const std::string &ifName, uint32_t vlanId)
{
    sptr<INetConnService> proxy = GetProxy();
    // LCOV_EXCL_START This will never happen.
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    // LCOV_EXCL_STOP
    return proxy->DestroyVlan(ifName, vlanId);
}

int32_t NetConnClient::AddVlanIp(const std::string &ifName, uint32_t vlanId, const std::string &ip, uint32_t mask)
{
    sptr<INetConnService> proxy = GetProxy();
    // LCOV_EXCL_START This will never happen.
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    // LCOV_EXCL_STOP
    return proxy->AddVlanIp(ifName, vlanId, ip, mask);
}

int32_t NetConnClient::DeleteVlanIp(const std::string &ifName, uint32_t vlanId, const std::string &ip, uint32_t mask)
{
    sptr<INetConnService> proxy = GetProxy();
    // LCOV_EXCL_START This will never happen.
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    // LCOV_EXCL_STOP
    return proxy->DeleteVlanIp(ifName, vlanId, ip, mask);
}

int32_t NetConnClient::GetConnectOwnerUid(const NetConnInfo &netConnInfo, int32_t &ownerUid)
{
    if (!netConnInfo.CheckValid()) {
        NETMGR_LOG_E("netConnInfo is invalid");
        return NETMANAGER_ERR_INVALID_PARAMETER;
    }
    sptr<INetConnService> proxy = GetProxy();
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    return proxy->GetConnectOwnerUid(netConnInfo, ownerUid);
}

int32_t NetConnClient::GetSystemNetPortStates(NetPortStatesInfo &netPortStatesInfo)
{
    sptr<INetConnService> proxy = GetProxy();
    // LCOV_EXCL_START This will never happen.
    if (proxy == nullptr) {
        NETMGR_LOG_E("proxy is nullptr");
        return NETMANAGER_ERR_GET_PROXY_FAIL;
    }
    // LCOV_EXCL_STOP
    return proxy->GetSystemNetPortStates(netPortStatesInfo);
}
} // namespace NetManagerStandard
} // namespace OHOS
