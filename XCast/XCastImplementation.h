/*
 * If not stated otherwise in this file or this component's LICENSE file the
 * following copyright and licenses apply:
 *
 * Copyright 2024 RDK Management
 *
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

#pragma once

#include "Module.h"
#include <interfaces/Ids.h>
#include <interfaces/IXCast.h>
#include <interfaces/IPowerManager.h>
#include <interfaces/IConfiguration.h>
#include <interfaces/INetworkManager.h>
#include <interfaces/ISystemServices.h>
#include <interfaces/IAppManager.h>
#include <interfaces/IAppActions.h>
 
#include <com/com.h>
#include <core/core.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#include <glib.h> 

#include "XCastManager.h"
#include "XCastNotifier.h"

#include "libIBus.h"
#include "PowerManagerInterface.h"


#define SECURITY_TOKEN_LEN_MAX 1024

using PowerState = WPEFramework::Exchange::IPowerManager::PowerState;

namespace WPEFramework
{
    namespace Plugin
    {
        class XCastImplementation : public Exchange::IXCast,public Exchange::IConfiguration, public XCastNotifier 
        {
         public:
            enum PluginState
            {
                PLUGIN_DEACTIVATED,
                PLUGIN_ACTIVATED
            };

             // We do not allow this plugin to be copied !!
             XCastImplementation();
             ~XCastImplementation() override;

              enum Event {
                    LAUNCH_REQUEST_WITH_PARAMS,
                    LAUNCH_REQUEST,
                    STOP_REQUEST,
                    HIDE_REQUEST,
                    STATE_REQUEST,
                    RESUME_REQUEST,
                    UPDATE_POWERSTATE,
                    PROCESS_POWER_EVENTS,
                    PROCESS_FRIENDLY_NAME
            };
 
             static XCastImplementation *instance(XCastImplementation *XCastImpl = nullptr);
 
             // We do not allow this plugin to be copied !!
             XCastImplementation(const XCastImplementation &) = delete;
             XCastImplementation &operator=(const XCastImplementation &) = delete;

        public:
             class EXTERNAL Job : public Core::IDispatch {
                protected:
                    Job(XCastImplementation *tts, Event event,string callsign,JsonObject &params)
                        : _xcast(tts)
                        , _event(event)
                        , _callsign(std::move(callsign))
                        , _params(params) {
                        if (_xcast != nullptr) {
                            _xcast->AddRef();
                        }
                    }

                public:
                    Job() = delete;
                    Job(const Job&) = delete;
                    Job& operator=(const Job&) = delete;
                    ~Job() {
                        if (_xcast != nullptr) {
                            _xcast->Release();
                        }
                    }

                public:
                    static Core::ProxyType<Core::IDispatch> Create(XCastImplementation *tts, Event event,string callsign,JsonObject params) {
                        #ifndef USE_THUNDER_R4
                            return (Core::proxy_cast<Core::IDispatch>(Core::ProxyType<Job>::Create(tts, event, callsign, params)));
                        #else
                            return (Core::ProxyType<Core::IDispatch>(Core::ProxyType<Job>::Create(tts, event, callsign, params)));
                        #endif
                    }

                    virtual void Dispatch() {
                        _xcast->Dispatch(_event, _callsign, _params);
                    }

                private:
                    XCastImplementation *_xcast;
                    const Event _event;
                    const string _callsign;
                    const JsonObject _params;
            };

        private:
            class PluginStateNotification : public PluginHost::IPlugin::INotification
            {
                public:
                    explicit PluginStateNotification(XCastImplementation& parent) : _parent(parent) {}
                    ~PluginStateNotification() override = default;

                    void Activated(const string& callsign, PluginHost::IShell* plugin) override
                    {
                        _parent.onPluginActivated(callsign, plugin);
                    }

                    void Deactivated(const string& callsign, PluginHost::IShell* plugin) override
                    {
                        _parent.onPluginDeactivated(callsign, plugin);
                    }

                    void Unavailable(const string& callsign, PluginHost::IShell* plugin) override
                    {
                        _parent.onPluginDeactivated(callsign, plugin);
                    }

                    BEGIN_INTERFACE_MAP(PluginStateNotification)
                    INTERFACE_ENTRY(PluginHost::IPlugin::INotification)
                    END_INTERFACE_MAP

                private:
                    XCastImplementation& _parent;
            };

            class PowerManagerNotification : public Exchange::IPowerManager::INetworkStandbyModeChangedNotification,
                                                     public Exchange::IPowerManager::IModePreChangeNotification {
                private:
                    PowerManagerNotification(const PowerManagerNotification&) = delete;
                    PowerManagerNotification& operator=(const PowerManagerNotification&) = delete;

                public:
                    explicit PowerManagerNotification(XCastImplementation& parent)
                    : _parent(parent)
                    {
                    }
                    ~PowerManagerNotification() override = default;

                public:
                    // Called with PowerManager's callback lock held: only enqueue, never block.
                    void OnPowerModePreChange(const PowerState currentState, const PowerState newState, const int transactionId, const int stateChangeAfter) override
                    {
                        LOGINFO("OnPowerModePreChange: [%d] -- > [%d] transactionId[%d] stateChangeAfter[%d]", currentState, newState, transactionId, stateChangeAfter);
                        _parent.onPowerModePreChange(currentState, newState, transactionId);
                    }

                    void OnNetworkStandbyModeChanged(const bool enabled) override
                    {
                        LOGINFO("OnNetworkStandbyModeChanged: [%u]", enabled);
                        PowerEvent event;
                        event.type = PowerEvent::NETWORK_STANDBY_CHANGED;
                        event.networkStandbyMode = enabled;
                        _parent.enqueuePowerEvent(event);
                    }

                    template <typename T>
                    T* baseInterface()
                    {
                        static_assert(std::is_base_of<T, PowerManagerNotification>(), "base type mismatch");
                        return static_cast<T*>(this);
                    }

                    BEGIN_INTERFACE_MAP(PowerManagerNotification)
                    INTERFACE_ENTRY(Exchange::IPowerManager::INetworkStandbyModeChangedNotification)
                    INTERFACE_ENTRY(Exchange::IPowerManager::IModePreChangeNotification)
                    END_INTERFACE_MAP

                private:
                    XCastImplementation& _parent;
            };

            class NetworkManagerNotification : public Exchange::INetworkManager::INotification
            {
                private:
                    NetworkManagerNotification(const NetworkManagerNotification&) = delete;
                    NetworkManagerNotification& operator=(const NetworkManagerNotification&) = delete;

                public:
                    explicit NetworkManagerNotification(XCastImplementation& parent)
                    : _parent(parent)
                    {
                    }
                    ~NetworkManagerNotification() override = default;

                public:
                    void onActiveInterfaceChange(const string prevActiveInterface, const string currentActiveinterface) override
                    {
                        LOGINFO("Active interface changed [%s] -- > [%s]",prevActiveInterface.c_str(), currentActiveinterface.c_str());
                        _parent.onActiveInterfaceChange(std::move(prevActiveInterface), std::move(currentActiveinterface));
                    }

                    void onIPAddressChange(const string interface, const string ipversion, const string ipaddress, const Exchange::INetworkManager::IPStatus status) override
                    {
                        LOGINFO("IP Address changed: Interface [%s] IP Version [%s] Address [%s] Status [%d]", interface.c_str(), ipversion.c_str(), ipaddress.c_str(), status);
                        _parent.onIPAddressChange(std::move(interface), std::move(ipversion), std::move(ipaddress), status);
                    }

                    BEGIN_INTERFACE_MAP(NetworkManagerNotification)
                    INTERFACE_ENTRY(Exchange::INetworkManager::INotification)
                    END_INTERFACE_MAP

                private:
                    XCastImplementation& _parent;
            };

            class SystemServicesNotification : public Exchange::ISystemServices::INotification
            {
                private:
                    SystemServicesNotification(const SystemServicesNotification&) = delete;
                    SystemServicesNotification& operator=(const SystemServicesNotification&) = delete;

                public:
                    explicit SystemServicesNotification(XCastImplementation& parent)
                    : _parent(parent)
                    {
                    }
                    ~SystemServicesNotification() override = default;

                public:
                    void OnFriendlyNameChanged(const string& friendlyName) override
                    {
                        LOGINFO("OnFriendlyNameChanged [%s]", friendlyName.c_str());
                        _parent.onFriendlyNameUpdateHandler(friendlyName);
                    }

                    BEGIN_INTERFACE_MAP(SystemServicesNotification)
                    INTERFACE_ENTRY(Exchange::ISystemServices::INotification)
                    END_INTERFACE_MAP

                private:
                    XCastImplementation& _parent;
           };

            class AppManagerNotification : public Exchange::IAppManager::INotification
            {
                private:
                    AppManagerNotification(const AppManagerNotification&) = delete;
                    AppManagerNotification& operator=(const AppManagerNotification&) = delete;

                public:
                    explicit AppManagerNotification(XCastImplementation& parent)
                    : _parent(parent)
                    {
                    }
                    ~AppManagerNotification() override = default;

                public:
                    void OnAppLifecycleStateChanged(const string& appId, const string& appInstanceId,
                        const Exchange::IAppManager::AppLifecycleState newState,
                        const Exchange::IAppManager::AppLifecycleState oldState,
                        const Exchange::IAppManager::AppErrorReason errorReason) override
                    {
                        LOGINFO("OnAppLifecycleStateChanged appId[%s] instanceId[%s] state[%d -> %d] error[%d]",
                            appId.c_str(), appInstanceId.c_str(),
                            static_cast<int>(oldState), static_cast<int>(newState),
                            static_cast<int>(errorReason));
                        _parent.onAppLifecycleStateChanged(appId, appInstanceId, newState, oldState, errorReason);
                    }

                    BEGIN_INTERFACE_MAP(AppManagerNotification)
                    INTERFACE_ENTRY(Exchange::IAppManager::INotification)
                    END_INTERFACE_MAP

                private:
                    XCastImplementation& _parent;
           };
 
        public:
            Core::hresult Register(Exchange::IXCast::INotification *notification) override;
            Core::hresult Unregister(Exchange::IXCast::INotification *notification) override; 
            
            Core::hresult SetApplicationState(const string& applicationName, const Exchange::IXCast::State& state, const string& applicationId, const Exchange::IXCast::ErrorCode& error,  Exchange::IXCast::XCastSuccess &success) override;
            Core::hresult GetProtocolVersion(string &protocolVersion, bool &success) override;
            Core::hresult GetAdditionalDataURL(const string& applicationName, string& additionalDataURL, bool& success) override;
            Core::hresult SetManufacturerName(const string &manufacturername,  Exchange::IXCast::XCastSuccess &success) override;
            Core::hresult GetManufacturerName(string &manufacturername, bool &success) override;
            Core::hresult SetModelName(const string &modelname,  Exchange::IXCast::XCastSuccess &success) override;
            Core::hresult GetModelName(string &modelname, bool &success) override;
            Core::hresult SetEnabled(const bool& enabled,  Exchange::IXCast::XCastSuccess &success) override;
            Core::hresult GetEnabled(bool &enabled , bool &success ) override;
            Core::hresult SetStandbyBehavior(const Exchange::IXCast::StandbyBehavior &standbybehavior,  Exchange::IXCast::XCastSuccess &success) override;
            Core::hresult GetStandbyBehavior(Exchange::IXCast::StandbyBehavior &standbybehavior, bool &success) override;
            Core::hresult SetFriendlyName(const string &friendlyname,  Exchange::IXCast::XCastSuccess &success) override;
            Core::hresult GetFriendlyName(string &friendlyname , bool &success ) override;
            Core::hresult RegisterApplications(Exchange::IXCast::IApplicationInfoIterator* const appInfoList,  Exchange::IXCast::XCastSuccess &success) override;
            Core::hresult UnregisterApplications(Exchange::IXCast::IStringIterator* const apps,  Exchange::IXCast::XCastSuccess &success) override;

            virtual void onXcastApplicationLaunchRequestWithParam (string appName, string strPayLoad, string strQuery, string strAddDataUrl) override ;
            virtual void onXcastApplicationLaunchRequest(string appName, string parameter) override ;
            virtual void onXcastApplicationStopRequest(string appName, string appId) override ;
            virtual void onXcastApplicationHideRequest(string appName, string appId) override ;
            virtual void onXcastApplicationResumeRequest(string appName, string appId) override ;
            virtual void onXcastApplicationStateRequest(string appName, string appId) override ;

            BEGIN_INTERFACE_MAP(XCastImplementation)
            INTERFACE_ENTRY(Exchange::IXCast)
            INTERFACE_ENTRY(Exchange::IConfiguration)
            END_INTERFACE_MAP

        private:
            static XCastManager* m_xcast_manager;
            TpTimer m_locateCastTimer;
            
            PluginHost::IShell* _service;
            Core::Sink<PluginStateNotification> _pluginStateNotification;
            std::mutex _pluginStateCallbackLock;

            struct PowerEvent {
                enum Type { PRE_CHANGE, NETWORK_STANDBY_CHANGED };
                Type type = PRE_CHANGE;
                PowerState currentState = WPEFramework::Exchange::IPowerManager::POWER_STATE_UNKNOWN;
                PowerState newState = WPEFramework::Exchange::IPowerManager::POWER_STATE_UNKNOWN;
                int transactionId = 0;
                bool networkStandbyMode = false;
            };

            PowerManagerInterfaceRef _powerManagerPlugin;
            Core::Sink<PowerManagerNotification> _pwrMgrNotification;
            std::atomic<PowerState> m_powerState;
            static std::atomic<bool> m_xcastEnable;
            static std::atomic<bool> m_standbyBehavior;
            std::atomic<bool> m_networkStandbyMode;
            bool _registeredPowerEventHandlers;
            // Guards _powerManagerPlugin and the pre-change client id/flag against Deinitialize().
            std::mutex _powerManagerLock;
            uint32_t _preChangeClientId;
            bool _preChangeClientAdded;

            // Power events are queued and drained in order by a single WorkerPool job at a time.
            std::mutex _powerEventQueueLock;
            std::deque<PowerEvent> _powerEventQueue;
            bool _powerEventJobQueued;
            bool _powerEventsAccepted;
            // Held while an asynchronous state event is being handled; Deinitialize() waits for completion.
            std::mutex _powerEventHandlerLock;
            // Set once the cast service is torn down ahead of deep sleep; cleared when restarted.
            std::atomic<bool> _castSuspended;

            // Keeps the pre-change delay reservation alive while teardown is still running.
            std::mutex _delayMonitorCtrlLock;
            std::mutex _delayMonitorLock;
            std::condition_variable _delayMonitorCv;
            bool _delayMonitorDone;
            int _delayMonitorTransactionId;
            std::thread _delayMonitorThread;

            void onPowerModePreChange(const PowerState currentState, const PowerState newState, const int transactionId);
            bool enqueuePowerEvent(const PowerEvent& event);
            void processPowerEvents();
            void handlePowerModePreChange(const PowerEvent& event);
            void stopPowerEventProcessing();
            void requestPowerModeChangeDelay(int transactionId, int delaySec);
            void startPowerDelayMonitor(int transactionId);
            void stopPowerDelayMonitor(int transactionId, bool force = false);
            void powerDelayMonitor(int transactionId);

        private:
            Exchange::INetworkManager* _networkManagerPlugin;
            mutable Core::CriticalSection _adminLock;
             
            std::list<Exchange::IXCast::INotification *> _xcastNotification; // List of registered notifications
            Core::Sink<NetworkManagerNotification> _networkManagerNotification;

            Exchange::ISystemServices* _systemServicesPlugin;
            Core::Sink<SystemServicesNotification> _systemServicesNotification;

            Exchange::IAppManager* _appManagerPlugin;
            Core::Sink<AppManagerNotification> _appManagerNotification;
            // Serializes in-flight OnAppLifecycleStateChanged callbacks with Deinitialize's teardown
            // of m_xcast_manager/_appManagerPlugin to prevent a use-after-free.
            std::mutex _appManagerCallbackLock;
            std::mutex _networkManagerCallbackLock;
            std::mutex _systemServicesCallbackLock;

            void dumpDynamicAppCacheList(string strListName, std::vector<DynamicAppConfig*>& appConfigList);
            bool deleteFromDynamicAppCache(vector<string>& appsToDelete);

            void dispatchEvent(Event,string callsign, const JsonObject &params);
            void Dispatch(Event event,string callsign, const JsonObject params);

            uint32_t Initialize(bool networkStandbyMode);
            void Deinitialize(void);

            void onActiveInterfaceChange(const string prevActiveInterface, const string currentActiveinterface);
            void onIPAddressChange(const string interface, const string ipversion, const string ipaddress, const Exchange::INetworkManager::IPStatus status);

            void onLocateCastTimer();
            void startTimer(int interval);
            void stopTimer();
            bool isTimerActive();

            void registerPowerEventHandlers();
            void unregisterPowerEventHandlers();
            void checkPowerAndNetworkStandbyStates();
            void InitializePowerManager(PluginHost::IShell *service);

            void registerNetworkEventHandlers();
            void unregisterNetworkEventHandlers();
            void InitializeNetworkManager(PluginHost::IShell *service);
            string getInterfaceNameToType(const string & interface);

            bool connectToGDialService(void);
            bool getDefaultNameAndIPAddress(std::string& interface, std::string& ipaddress);
            void updateNWConnectivityStatus(std::string nwInterface, bool nwConnected, std::string ipaddress = "");
            uint32_t enableCastService(string friendlyname,bool enableService);
            uint32_t Configure(PluginHost::IShell* shell);
            
            void registerSystemEventHandlers();
            void unregisterSystemEventHandlers();
            void InitializeSystemServices(PluginHost::IShell* service);
            int updateSystemFriendlyName();
            void threadSystemFriendlyNameChangeEvent(void);
            void onFriendlyNameUpdateHandler(const string& friendlyName);

            void registerAppManagerEventHandlers();
            void unregisterAppManagerEventHandlers();
            void InitializeAppManager(PluginHost::IShell* service);
            void onAppLifecycleStateChanged(const string& appId, const string& appInstanceId,
                const Exchange::IAppManager::AppLifecycleState newState,
                const Exchange::IAppManager::AppLifecycleState oldState,
                const Exchange::IAppManager::AppErrorReason errorReason);
            void onPluginActivated(const string& callsign, PluginHost::IShell* plugin);
            void onPluginDeactivated(const string& callsign, PluginHost::IShell* plugin);

            void notifyAppActions(const string& appId, const string& appContentData);
            
            void onXcastUpdatePowerStateRequest(string powerState);
            uint32_t SetNetworkStandbyMode(bool networkStandbyMode);
            bool setPowerState(const std::string& powerState);
            void updateDynamicAppCache(Exchange::IXCast::IApplicationInfoIterator* const appInfoList);
            
        public:
            static XCastImplementation* _instance;
            friend class Job;
        };
    } // namespace Plugin
} // namespace WPEFramework
