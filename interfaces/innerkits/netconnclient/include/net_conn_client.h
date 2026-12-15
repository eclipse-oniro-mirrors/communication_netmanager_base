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

#ifndef NET_CONN_MANAGER_H
#define NET_CONN_MANAGER_H

#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

#include "parcel.h"
#include "singleton.h"

#include "http_proxy.h"
#include "i_net_conn_service.h"
#include "i_net_interface_callback.h"
#include "i_net_supplier_callback.h"
#include "net_conn_info.h"
#include "net_handle.h"
#include "net_link_info.h"
#include "net_specifier.h"
#include "net_supplier_callback_base.h"
#include "i_net_factoryreset_callback.h"
#include "safe_map.h"
#include "net_conn_callback_stub.h"
#include "refresh_http_proxy_callback_stub.h"
#include "http_proxy_callback_stub.h"
#include "net_trace_route_info.h"

namespace ffrt {
class queue;
class mutex;
class condition_variable;
}; // namespace ffrt
namespace OHOS {
class ISystemAbilityStatusChange;
namespace nmd {
class FwmarkClient;
}
namespace NetManagerStandard {
constexpr uint32_t RESERVED_BUFFER_SIZE = 512;

class NetConnClient : public std::enable_shared_from_this<NetConnClient> {
public:
    /**
     * Do not use constor directly to create instance, it just for std::make_shared in `GetInstance()`
     */
    NetConnClient();
    ~NetConnClient();
    static NetConnClient &GetInstance();

    /**
     * The interface in NetConnService can be called when the system is ready
     *
     * @return Returns 0, the system is ready, otherwise the system is not ready
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t SystemReady();

    /**
     * The interface is set permission for network
     *
     * @param The specified UID of app
     * @param allow internet permission
     * @return Returns 0, unregister the network successfully, otherwise it will fail
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t SetInternetPermission(uint32_t uid, uint8_t allow);

    /**
     * The interface is register the network
     *
     * @param bearerType Bearer Network Type
     * @param ident Unique identification of mobile phone card
     * @param netCaps Network capabilities registered by the network supplier
     * @param supplierId out param, return supplier id
     * @return Returns 0, unregister the network successfully, otherwise it will fail
     */
    int32_t RegisterNetSupplier(NetBearType bearerType, const std::string &ident, const std::set<NetCap> &netCaps,
                                uint32_t &supplierId);

    /**
     * The interface is unregister the network
     *
     * @param supplierId The id of the network supplier
     * @return Returns 0, unregister the network successfully, otherwise it will fail
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t UnregisterNetSupplier(uint32_t supplierId);

    /**
     * Register supplier callback
     *
     * @param supplierId The id of the network supplier
     * @param callback INetSupplierCallback callback interface
     * @return Returns 0, unregister the network successfully, otherwise it will fail
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t RegisterNetSupplierCallback(uint32_t supplierId, const sptr<NetSupplierCallbackBase> &callback);

    /**
     * update net capabilities
     *
     * @param netCaps netcap set
     * @param supplierId The id of the network supplier
     * @return Returns 0, update net caps of the network successfully, otherwise it will fail
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t UpdateNetCaps(const std::set<NetCap> &netCaps, const uint32_t supplierId);

    /**
     * The interface is update network connection status information
     *
     * @param supplierId The id of the network supplier
     * @param netSupplierInfo network connection status information
     * @return Returns 0, successfully update the network connection status information, otherwise it will fail
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t UpdateNetSupplierInfo(uint32_t supplierId, const sptr<NetSupplierInfo> &netSupplierInfo);

    /**
     * The interface is update network link attribute information
     *
     * @param supplierId The id of the network supplier
     * @param netLinkInfo network link attribute information
     * @return Returns 0, successfully update the network link attribute information, otherwise it will fail
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t UpdateNetLinkInfo(uint32_t supplierId, const sptr<NetLinkInfo> &netLinkInfo);

    /**
     * @param supplierId The id of the network supplier
     * @param reuseSupplierId The id of the reused network supplier
     * @param isReused whether to reuse supplier id
     * @return Returns 0, successfully set reuse supplier id, otherwise it will fail
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t SetReuseSupplierId(uint32_t supplierId, uint32_t reuseSupplierId, bool isReused);

    /**
     * Register net connection callback
     *
     * @param callback The callback of INetConnCallback interface
     * @return Returns 0, successfully register net connection callback, otherwise it will failed
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t RegisterNetConnCallback(const sptr<INetConnCallback> callback);

    /**
     * Register net connection callback by NetSpecifier
     *
     * @param netSpecifier specifier information
     * @param callback The callback of INetConnCallback interface
     * @param timeoutMS net connection time out
     * @return Returns 0, successfully register net connection callback, otherwise it will failed
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t RegisterNetConnCallback(const sptr<NetSpecifier> &netSpecifier, const sptr<INetConnCallback> callback,
                                    const uint32_t &timeoutMS);

    /**
     * Request net connection callback by NetSpecifier
     *
     * @param netSpecifier specifier information
     * @param callback The callback of INetConnCallback interface
     * @param timeoutMS net connection time out
     * @return Returns 0, successfully register net connection callback, otherwise it will failed
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t RequestNetConnection(const sptr<NetSpecifier> netSpecifier, const sptr<INetConnCallback> callback,
                                    const uint32_t timeoutMS);
    /**
     * Unregister net connection callback
     *
     * @param callback The callback of INetConnCallback interface
     * @return Returns 0, successfully unregister net connection callback, otherwise it will fail.
     * NET_CONN_ERR_CALLBACK_QUIESCE_TIMEOUT is returned when an already dispatched invocation of the
     * callback is still running after the internal quiesce deadline. When it returns 0 or
     * NET_CONN_ERR_CALLBACK_NOT_FOUND, no further invocation of the callback will be dispatched, so
     * the code module providing the callback can be safely released by the caller. Exception: when
     * called from inside the callback body itself, returning 0 only guarantees that no new dispatch
     * will start; the currently running invocation keeps executing, and the module release must be
     * deferred until this callback invocation returns. On NET_CONN_ERR_CALLBACK_QUIESCE_TIMEOUT the
     * module release must be deferred and unregister retried later; managers with still-running
     * dispatches keep their bookkeeping entries, so the retry waits for quiescence instead of
     * failing fast and stays safe to release once it returns.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t UnregisterNetConnCallback(const sptr<INetConnCallback> &callback);

    /**
     * Register net detection callback by netId
     *
     * @param netSpecifier specifier information
     * @param callback The callback of INetDetectionCallback interface
     * @param timeoutMS net connection time out
     * @return Returns 0, successfully register net detection callback, otherwise it will failed
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t RegisterNetDetectionCallback(int32_t netId, const sptr<INetDetectionCallback> &callback);
    /**
     * Unregister net detection callback by netId
     *
     * @param callback The callback of INetDetectionCallback interface
     * @return Returns 0, successfully unregister net detection callback, otherwise it will fail
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t UnRegisterNetDetectionCallback(int32_t netId, const sptr<INetDetectionCallback> &callback);
    
    /**
     * The interface is to get default network
     *
     * @param netHandle network handle
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t GetDefaultNet(NetHandle &netHandle);

    /**
     * The interface is to check whether has default network
     *
     * @param flag has default network or not
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t HasDefaultNet(bool &flag);

    /**
     * The interface is to get all acvite network
     *
     * @param netList a list of network
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t GetAllNets(std::list<sptr<NetHandle>> &netList);

    /**
     * get the network link information of the connection
     *
     * @param netHandle network handle
     * @param info network link infomation
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t GetConnectionProperties(const NetHandle &netHandle, NetLinkInfo &info);

    /**
     * get all capabilities from network
     *
     * @param netHandle network handle
     * @param netAllCap network all of capabilities
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t GetNetCapabilities(const NetHandle &netHandle, NetAllCapabilities &netAllCap);

    /**
     * The interface is to get all iface and ident maps
     *
     * @param bearerType the type of network
     * @param ifaceNameIdentMaps the map of ifaceName and ident
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t GetIfaceNameIdentMaps(NetBearType bearerType, SafeMap<std::string, std::string> &ifaceNameIdentMaps);

    /**
     * The interface is to bind socket
     *
     * @param socketFd socket file description
     * @param netId network id
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t BindSocket(int32_t socketFd, int32_t netId);

    /**
     * The interface of network detection called by the application
     *
     * @param netHandle network handle
     * @return int32_t Whether the network probe is successful
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t NetDetection(const NetHandle &netHandle);

    /**
     * The interface of network detection called by the application
     *
     * @param rawUrl detection url
     * @param resp detection result
     * @return int32_t Whether the network probe is successful
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t NetDetection(const std::string &rawUrl, PortalResponse &resp);

    /**
     * set air plane mode on or off
     *
     * @param state air plane mode on or not
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t SetAirplaneMode(bool state);

    /**
     * check whether the network meter is default
     *
     * @param isMetered the network meter is default or not
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t IsDefaultNetMetered(bool &isMetered);

    /**
     * set global http proxy in the network
     *
     * @param httpProxy http proxy
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t SetGlobalHttpProxy(const HttpProxy &httpProxy);

    /**
     * get global http proxy in the network
     *
     * @param httpProxy http proxy
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t GetGlobalHttpProxy(HttpProxy &httpProxy);

    /**
     * set network id of app binding network
     *
     * @param netId network id
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t GetDefaultHttpProxy(HttpProxy &httpProxy);

    int32_t RefreshGlobalHttpProxy(const std::function<void(int32_t, const HttpProxy &)> &callback);
    void ResetRefreshState();
    int32_t PrepareRefreshCallback(const std::function<void(int32_t, const HttpProxy &)> &callback,
        bool &needSendRequest);
    int32_t SendRefreshHttpProxyRequest(const sptr<IRefreshHttpProxyCallback> &stub);

    /**
     * set network id of app binding network
     *
     * @param netId network id
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t SetAppNet(int32_t netId);

    /**
     * get network id of app binding network
     *
     * @param netId network id
     * @return Returns 0 success. Otherwise fail.
     * @systemapi Hide this for inner system use.
     */
    int32_t GetAppNet(int32_t &netId);

    /**
     * protect net by process for vpn
     *
     * @return Returns 0 success. Otherwise fail.
     * @systemapi Hide this for inner system use.
     */
    int32_t ProtectProcessNet();

    /**
     * Get network id by identifier
     *
     * @param ident identifier
     * @param netIdList  list of network id
     * @return Returns 0 success. Otherwise fail.
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t GetNetIdByIdentifier(const std::string &ident, std::list<int32_t> &netIdList);

    /**
     * Register network interface state change callback
     *
     * @param callback The callback of INetInterfaceStateCallback interface
     * @return Returns 0, successfully register net connection callback, otherwise it will failed
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t RegisterNetInterfaceCallback(const sptr<INetInterfaceStateCallback> &callback);

    /**
     * UnRegister network interface state change callback
     *
     * @param callback The callback of INetInterfaceStateCallback interface
     * @return Returns 0, successfully unregister net connection callback, otherwise it will failed
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t UnregisterNetInterfaceCallback(const sptr<INetInterfaceStateCallback> &callback);

    /**
     * Get network interface configuration
     *
     * @param ifaceName Network port device name
     * @param config Network interface configuration
     * @return Returns 0, successfully register net connection callback, otherwise it will failed
     * @permission ohos.permission.CONNECTIVITY_INTERNAL
     * @systemapi Hide this for inner system use.
     */
    int32_t GetNetInterfaceConfiguration(const std::string &iface, NetInterfaceConfiguration &config);
    
    int32_t SetNetInterfaceIpAddress(const std::string &iface, const std::string &ipAddress);
    int32_t SetInterfaceUp(const std::string &iface);
    int32_t SetInterfaceDown(const std::string &iface);
    int32_t GetAllInterfaceStatus(std::vector<InterfaceAdminStatus> &statusList);

    int32_t AddNetworkRoute(int32_t netId, const std::string &ifName, const std::string &destination,
                            const std::string &nextHop);
    int32_t RemoveNetworkRoute(int32_t netId, const std::string &ifName, const std::string &destination,
                               const std::string &nextHop);
    int32_t AddInterfaceAddress(const std::string &ifName, const std::string &ipAddr,
                                int32_t prefixLength);
    int32_t DelInterfaceAddress(const std::string &ifName, const std::string &ipAddr,
                                int32_t prefixLength);
    int32_t AddStaticArp(const std::string &ipAddr, const std::string &macAddr, const std::string &ifName);
    int32_t DelStaticArp(const std::string &ipAddr, const std::string &macAddr, const std::string &ifName);

    int32_t RegisterSlotType(uint32_t supplierId, int32_t type);
    int32_t GetSlotType(std::string &type);
    int32_t FactoryResetNetwork();
    int32_t RegisterNetFactoryResetCallback(const sptr<INetFactoryResetCallback> &callback);
    void RegisterAppHttpProxyCallback(std::function<void(const HttpProxy &httpProxy)> callback, uint32_t &callbackid);
    void RegisterAppHttpProxyCallback(std::function<void(const HttpProxy &httpProxy)> callback, uint32_t &callbackid,
        bool notifyEmptyProxy);
    void UnregisterAppHttpProxyCallback(uint32_t callbackid);
    HttpProxy GetAppHttpProxy();
    int32_t RegisterDefaultHttpProxyCallback(std::function<void(const HttpProxy &)> callback, uint32_t &callbackId);
    void UnregisterDefaultHttpProxyCallback(uint32_t callbackId);
    int32_t SetAppHttpProxy(const HttpProxy &httpProxy);
     /**
     * Whether this url prefer cellular
     *
     * @param url url input
     * @param preferCellular out param, whether prefer cellular
     * @return Returns 0, unregister the network successfully, otherwise it will fail
     */
    int32_t IsPreferCellularUrl(const std::string& url, PreferCellularType& preferCellular);

    int32_t RegisterPreAirplaneCallback(const sptr<IPreAirplaneCallback> callback);

    int32_t UnregisterPreAirplaneCallback(const sptr<IPreAirplaneCallback> callback);
    int32_t UpdateSupplierScore(uint32_t supplierId, uint32_t detectionStatus);
    int32_t GetDefaultSupplierId(NetBearType bearerType, const std::string &ident,
        uint32_t& supplierId);

    int32_t EnableVnicNetwork(const sptr<NetLinkInfo> &netLinkInfo, const std::set<int32_t> &uids);

    int32_t DisableVnicNetwork();

    /**
     * This function returns whether the caller process's API version is not earlier
     * than {@link targetApiVersion}, which meaning the caller process has same or later
     * target API version.
     *
     * @param targetApiVersion target API version.
     * @return true for supported and false for not, and true by default if cannot get
     * process bundle's information.
     */
    static bool IsAPIVersionSupported(int targetApiVersion);

    /**
     * This function returns the caller's bundle name.
     * This function is defined here because it is required in some Network Kit APIs.
     * Please do not use this function except Network Kit APIs.
     *
     * @return optional bundle name in string format, return empty if cannot get bundle
     * info from bundle manager.
     */
    static std::optional<std::string> ObtainBundleNameForSelf();

    int32_t EnableDistributedClientNet(const std::string &virnicAddr,
        const std::string &virnicName, const std::string &iif);

    int32_t EnableDistributedServerNet(const std::string &iif, const std::string &devIface, const std::string &dstAddr,
                                       const std::string &gw);

    int32_t DisableDistributedNet(bool isServer, const std::string &virnicName, const std::string &dstAddr);

    int32_t CloseSocketsUid(int32_t netId, uint32_t uid);

    void RecoverCallbackAndGlobalProxy();

    int32_t SetPacUrl(const std::string &pacUrl);

    int32_t GetPacUrl(std::string &pacUrl);

    int32_t SetPacFileUrl(const std::string &pacUrl);

    int32_t SetProxyMode(const OHOS::NetManagerStandard::ProxyModeType mode);

    int32_t GetProxyMode(OHOS::NetManagerStandard::ProxyModeType &mode);

    int32_t GetPacFileUrl(std::string &pacUrl);

    int32_t FindProxyForURL(const std::string &url, std::string &proxy, const std::string host = "");

    int32_t QueryTraceRoute(const std::string &destination, int32_t maxJumpNumber,
        int32_t packetsType, std::string &traceRouteInfo, bool isCallerNative = true);

    int32_t GetSpecificNet(NetBearType bearerType, std::list<int32_t> &netIdList);
    int32_t GetSpecificNetByIdent(NetBearType bearerType, const std::string &ident, std::list<int32_t> &netIdList);

    int32_t SetAppIsFrozened(uint32_t uid, bool isFrozened);
    int32_t IsDeadFlowResetTargetBundle(const std::string &bundleName, bool &flag);
    int32_t EnableAppFrozenedCallbackLimitation(bool flag);

    void UnsubscribeSystemAbility();

    int32_t GetNetExtAttribute(const NetHandle &netHandle, std::string &netExtAttribute);
    int32_t SetNetExtAttribute(const NetHandle &netHandle, const std::string &netExtAttribute);
    int32_t AddStaticIpv6Addr(const std::string &ipv6Addr, const std::string &macAddr, const std::string &ifName);
    int32_t DelStaticIpv6Addr(const std::string &ipv6Addr, const std::string &macAddr, const std::string &ifName);
    int32_t GetIpNeighTable(std::vector<NetIpMacInfo> &ipMacInfo);
    int32_t CreateVlan(const std::string &ifName, uint32_t vlanId);
    int32_t DestroyVlan(const std::string &ifName, uint32_t vlanId);
    int32_t AddVlanIp(const std::string &ifName, uint32_t vlanId, const std::string &ip, uint32_t mask);
    int32_t DeleteVlanIp(const std::string &ifName, uint32_t vlanId, const std::string &ip, uint32_t mask);
    int32_t GetConnectOwnerUid(const NetConnInfo &netConnInfo, int32_t &ownerUid);
    int32_t GetSystemNetPortStates(NetPortStatesInfo &netPortStatesInfo);
    int32_t RenewDhcp(const NetHandle &netHandle);

private:
    class NetConnDeathRecipient : public IRemoteObject::DeathRecipient {
    public:
        explicit NetConnDeathRecipient(NetConnClient &client) : client_(client) {}
        ~NetConnDeathRecipient() override = default;
        void OnRemoteDied(const wptr<IRemoteObject> &remote) override
        {
            client_.OnRemoteDied(remote);
        }

    private:
        NetConnClient &client_;
    };

    class NetConnCallbackManager : public NetConnCallbackStub {
        friend NetConnClient;
    public:
        NetConnCallbackManager(std::shared_ptr<ffrt::queue>& ffrtQueue);
        ~NetConnCallbackManager() override;
        int32_t NetAvailable(sptr<NetHandle> &netHandle) override;
        int32_t NetCapabilitiesChange(sptr<NetHandle> &netHandle, const sptr<NetAllCapabilities> &netAllCap) override;
        int32_t NetConnectionPropertiesChange(sptr<NetHandle> &netHandle, const sptr<NetLinkInfo> &info) override;
        int32_t NetLost(sptr<NetHandle> &netHandle) override;
        int32_t NetUnavailable() override;
        int32_t NetBlockStatusChange(sptr<NetHandle> &netHandle, bool blocked) override;
 
        int32_t AddNetConnCallback(const sptr<INetConnCallback>& callback);
        int32_t RemoveNetConnCallback(const sptr<INetConnCallback>& callback);
        bool HasExistCallback(const sptr<INetConnCallback>& callback);
    private:
        template <typename Invoke> int32_t SubmitDispatch(Invoke &&invoke);
        int32_t SubmitBackfillDispatch(const sptr<INetConnCallback> &callback, const sptr<NetHandle> &tempNetHandler,
            const sptr<NetAllCapabilities> &tempNetAllCap, const sptr<NetLinkInfo> &tempNetLinkInfo);
        int32_t BackfillAllCallbacks();
        class DispatchGuard {
        public:
            DispatchGuard(const sptr<NetConnCallbackManager> &mgr, const sptr<INetConnCallback> &cb);
            ~DispatchGuard();
            DispatchGuard(const DispatchGuard &) = delete;
            DispatchGuard &operator=(const DispatchGuard &) = delete;
            bool Acquire();
            const INetConnCallback *Key() const
            {
                return key_;
            }
            const sptr<INetConnCallback> &Cb() const
            {
                return cb_;
            }
        private:
            sptr<NetConnCallbackManager> mgr_;
            sptr<INetConnCallback> cb_;
            const INetConnCallback *key_ = nullptr;
            bool acquired_ = false;
        };
        struct DispatchContext {
            const NetConnCallbackManager *manager = nullptr;
            const INetConnCallback *callback = nullptr;
        };
        static DispatchContext &CurrentDispatchCtx();
        // Re-checks the registration of the guard's callback under netConnCallbackListMutex_ and
        // takes the in-flight count in the same critical section (snapshotVersion enables the
        // registration-stable fast path); extracted from SubmitDispatch to keep its nesting
        // depth within the project limit.
        bool TryAcquireForDispatch(DispatchGuard &guard, uint64_t snapshotVersion);
        void FinishDispatch(const INetConnCallback *key);
        int32_t WaitQuiesce(const sptr<INetConnCallback>& callback);
        std::mutex netHandlerMutex_;
        sptr<NetHandle> netHandle_ = nullptr;
        sptr<NetAllCapabilities> netAllCap_ = nullptr;
        sptr<NetLinkInfo> netLinkInfo_ = nullptr;
        std::shared_mutex netConnCallbackListMutex_;
        std::list<sptr<INetConnCallback>> netConnCallbackList_;
        // Bumped under netConnCallbackListMutex_ on every actual membership change of
        // netConnCallbackList_: SubmitDispatch snapshots it so registration-stable dispatches skip
        // the per-callback existence re-scan (O(n) instead of O(n^2)).
        uint64_t netConnCallbackListVersion_ = 0;
        // Key lifetime and re-entry contract (per callback): a DispatchGuard owns the sole in-task
        // strong reference to the callback object, and Acquire() takes the in-flight count inside
        // the same critical section as the registration re-check, so a concurrent unregister either
        // sees the entry removed from the list before any count is taken, or must wait for the
        // count to drop. On destruction the guard always releases the strong reference before
        // returning the count, so a quiesce waiter can never return while the user callback object
        // is still pending destruction; the thread-local dispatch context is only cleared after
        // FinishDispatch, so a re-entry UnregisterNetConnCallback(this) from the user destructor
        // still matches the fast path and returns immediately instead of timing out while the
        // count is held by this very thread. FinishDispatch erases the entry once the count drops to
        // zero and tolerates stale keys. After NET_CONN_ERR_CALLBACK_QUIESCE_TIMEOUT the caller
        // must defer the release of the callback and retry unregister (see the
        // UnregisterNetConnCallback contract above): managers whose callbacks still have in-flight
        // counts stay registered in the map, so the NOT_FOUND retry path can reach and wait for
        // them; a key whose count is still above zero must not be freed and re-created at the
        // same address.
        std::map<const INetConnCallback*, uint32_t> activeCount_;
        std::unique_ptr<ffrt::mutex> quiesceMutex_;
        std::unique_ptr<ffrt::condition_variable> quiesceCv_;
        bool isNetStateUpdated_ = false;
        std::shared_ptr<ffrt::queue> ffrtQueue_ = nullptr;
    };

private:
    NetConnClient& operator=(const NetConnClient&) = delete;
    NetConnClient(const NetConnClient&) = delete;

    sptr<INetConnService> GetProxy();
    void OnRemoteDied(const wptr<IRemoteObject> &remote);
    void DlCloseRemoveDeathRecipient();
    static std::optional<int32_t> ObtainTargetApiVersionForSelf();
    static std::optional<std::string> ObtainBundleNameFromBundleMgr();
    void SubscribeSystemAbility();
    using NetConnCallbackManagerMap = std::map<sptr<NetSpecifier>, sptr<NetConnCallbackManager>>;
    using ManagerEntry = std::pair<sptr<NetSpecifier>, sptr<NetConnCallbackManager>>;
    int32_t UnRegisterNetConnCallbackManager(const sptr<INetConnCallback>& callback,
        NetConnCallbackManagerMap& netConnCallbackManagerMap);
    void SnapshotEmptyManagers(NetConnCallbackManagerMap& netConnCallbackManagerMap,
        std::vector<ManagerEntry>& candidates);
    int32_t UnregisterEmptyManagers(const sptr<INetConnService>& proxy, const std::vector<ManagerEntry>& candidates,
        std::vector<ManagerEntry>& unregistered);
    void SweepUnregisteredManagers(NetConnCallbackManagerMap& netConnCallbackManagerMap,
        const std::vector<ManagerEntry>& unregistered, std::vector<ManagerEntry>& needRestore);
    int32_t RestoreManagerSubscriptions(const sptr<INetConnService>& proxy,
        const std::vector<ManagerEntry>& needRestore);
    int32_t CleanupEmptyManagers(NetConnCallbackManagerMap& netConnCallbackManagerMap);
    // True when the current thread is a shared serial queue worker (or a user callback /
    // destructor re-entry chain on it): CleanupEmptyManagers calls are skipped there, so no
    // synchronous sweep IPC ever runs on the single dispatch lane of the process.
    static bool IsOnDispatchThread();
    int32_t WaitCallbackQuiesce(const std::vector<sptr<NetConnCallbackManager>>& managers,
                                 const sptr<INetConnCallback>& callback);
    int32_t HandleCallbackNotFound(const std::vector<sptr<NetConnCallbackManager>>& quiesceManagers,
                                   const sptr<INetConnCallback>& callback);
    void RecoverCallbackAndGlobalProxy(NetConnCallbackManagerMap& netConnCallbackManagerMap);
    sptr<NetConnClient::NetConnCallbackManager> FindConnCallbackManager(NetConnCallbackManagerMap &managerMap,
        const sptr<NetSpecifier> &netSpecifier);
    bool IsCallbackExist(const sptr<INetConnCallback> &callback);

private:
    std::mutex appHttpProxyCbMapMutex_;
    uint32_t currentCallbackId_ = 0;
    std::map<uint32_t, std::function<void(const HttpProxy &httpProxy)>> appHttpProxyCbMap_;
    std::recursive_mutex httpProxyNotifyMutex_;
    uint64_t appHttpProxyValueGeneration_ = 0;
    std::mutex defaultHttpProxyCbMutex_;
    std::map<uint32_t, std::function<void(const HttpProxy &)>> defaultHttpProxyCbMap_;
    uint32_t currentDefaultCallbackId_ = 0;
    sptr<HttpProxyCallbackStub> defaultHttpProxyCallbackStub_;
    HttpProxy lastDefaultHttpProxy_;
    bool hasLastDefaultHttpProxy_ = false;
    uint64_t defaultHttpProxyValueGeneration_ = 0;
    int32_t RegisterDefaultHttpProxyStub();
    void RegisterDefaultHttpProxyCallbackWithCurrent(const std::function<void(const HttpProxy &)> &callback,
        uint32_t &callbackId, bool firstCallback, const HttpProxy &current, std::unique_lock<std::mutex> &lock,
        std::unique_lock<std::recursive_mutex> &notifyLock);
    void NotifyRegisteredDefaultHttpProxyCallbacks(
        const std::vector<std::pair<uint32_t, std::function<void(const HttpProxy &)>>> &callbacks,
        const HttpProxy &httpProxy,
        uint64_t generation);
    void NotifyDefaultHttpProxyCallback();
    HttpProxy appHttpProxy_;
    std::mutex globalHttpProxyMutex_;
    HttpProxy globalHttpProxy_;
    char buffer_[RESERVED_BUFFER_SIZE] = {0};
    std::mutex mutex_;
    sptr<INetConnService> NetConnService_;
    sptr<IRemoteObject::DeathRecipient> deathRecipient_;
    std::map<uint32_t, sptr<INetSupplierCallback>> netSupplierCallback_;
    std::list<std::tuple<sptr<NetSpecifier>, sptr<INetConnCallback>, uint32_t>> registerConnTupleList_;
    sptr<NetSpecifier> defaultNetSpecifier_ = nullptr;
    std::shared_mutex netConnCallbackManagerMapMutex_;
    NetConnCallbackManagerMap netConnCallbackManagerMap_;
    NetConnCallbackManagerMap systemNetConnCallbackManagerMap_;
    SafeMap<uint32_t, uint8_t> netPermissionMap_;
    std::mutex permissionMutex_;
    sptr<IPreAirplaneCallback> preAirplaneCallback_;
    std::shared_mutex preAirplaneCallbackMutex_;
    std::mutex registerConnTupleListMutex_;
    std::mutex netSupplierCallbackMutex_;
    // Serializes concurrent CleanupEmptyManagers sweeps so two threads cannot issue duplicate
    // unregister IPC for the same empty manager; see the lock-order note in the implementation.
    // Held as a unique_ptr like quiesceMutex_: the public header only forward-declares ffrt types.
    std::unique_ptr<ffrt::mutex> cleanupEmptyManagersMutex_;
    std::string pacUrl_;
    sptr<ISystemAbilityStatusChange> saStatusListener_;
    std::mutex refreshCbMutex_;
    sptr<RefreshHttpProxyCallbackStub> refreshCallbackStub_;
    bool refreshInProgress_ = false;
    std::vector<std::function<void(int32_t, const HttpProxy &)>> pendingRefreshCallbacks_;
    static inline std::mutex instanceMtx_;
    static inline std::shared_ptr<NetConnClient> instance_ = nullptr;
    std::shared_ptr<ffrt::queue> ffrtQueue_ = nullptr;
};
} // namespace NetManagerStandard
} // namespace OHOS

#endif // NET_CONN_MANAGER_H
