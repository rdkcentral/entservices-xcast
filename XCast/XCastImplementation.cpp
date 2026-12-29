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

#include "XCastImplementation.h"
#include <sys/prctl.h>

#include "UtilsJsonRpc.h"
#include "UtilsIarm.h"

#include "rfcapi.h"
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

#define SERVER_DETAILS "127.0.0.1:9998"
#define THUNDER_RPC_TIMEOUT 5000

#define API_VERSION_NUMBER_MAJOR 2
#define API_VERSION_NUMBER_MINOR 0
#define API_VERSION_NUMBER_PATCH 9

#define LOCATE_CAST_FIRST_TIMEOUT_IN_MILLIS  5000  //5 seconds
#define LOCATE_CAST_SECOND_TIMEOUT_IN_MILLIS 10000  //10 seconds

#define DIAL_MAX_ADDITIONALURL (1024)

#define POWER_PRECHANGE_CLIENT_NAME "XCast"
/* Initial reservation, sized to cover a normal teardown (timer stop + gdial shutdown). */
#define DEEP_SLEEP_TEARDOWN_BUDGET_SEC 5
/* How long before the current reservation expires the monitor checks whether more time is needed. */
#define DEEP_SLEEP_DELAY_RENEW_MARGIN_SEC 1
/* Extra time added per extension when teardown is still running. */
#define DEEP_SLEEP_DELAY_EXTENSION_SEC 2
/* Upper bound so a hung teardown cannot hold off deep sleep indefinitely. */
#define DEEP_SLEEP_MAX_DELAY_SEC 30

namespace WPEFramework
{
    namespace Plugin
    {
        SERVICE_REGISTRATION(XCastImplementation, 1, 0);
        XCastImplementation *XCastImplementation::_instance = nullptr;
        XCastManager* XCastImplementation::m_xcast_manager = nullptr;
        static std::vector <DynamicAppConfig*> m_appConfigCache;
        static std::mutex m_appConfigMutex;
        static std::mutex m_TimerMutexSync;
        #ifdef XCAST_ENABLED_BY_DEFAULT
        std::atomic<bool> XCastImplementation::m_xcastEnable(true);
        #else
        std::atomic<bool> XCastImplementation::m_xcastEnable(false);
        #endif

        #ifdef XCAST_ENABLED_BY_DEFAULT_IN_STANDBY
        std::atomic<bool> XCastImplementation::m_standbyBehavior(true);
        #else
        std::atomic<bool> XCastImplementation::m_standbyBehavior(false);
        #endif

        static std::mutex m_castStateMutex;
        static string m_friendlyName;
        static string friendlyNameCache = "Living Room";
        static string m_activeInterfaceName;
        static std::atomic<bool> m_isDynamicRegistrationsRequired(false);
        static std::atomic<bool> xcastEnableCache(false);

        static string getFriendlyName()
        {
            lock_guard<mutex> lck(m_castStateMutex);
            return m_friendlyName;
        }

        static void setFriendlyName(const string& value)
        {
            lock_guard<mutex> lck(m_castStateMutex);
            m_friendlyName = value;
        }

        static void getCastServiceCache(string& name, bool& enabled)
        {
            lock_guard<mutex> lck(m_castStateMutex);
            name = friendlyNameCache;
            enabled = xcastEnableCache.load();
        }

        static void setCastServiceCache(const string& name, bool enabled)
        {
            lock_guard<mutex> lck(m_castStateMutex);
            friendlyNameCache = name;
            xcastEnableCache = enabled;
        }

        static string getActiveInterface()
        {
            lock_guard<mutex> lck(m_castStateMutex);
            return m_activeInterfaceName;
        }

        static void setActiveInterface(const string& name)
        {
            lock_guard<mutex> lck(m_castStateMutex);
            m_activeInterfaceName = name;
        }

        XCastImplementation::XCastImplementation()
        : _service(nullptr),
        _pluginStateNotification(*this),
        _pwrMgrNotification(*this),
        m_powerState(WPEFramework::Exchange::IPowerManager::POWER_STATE_STANDBY),
        m_networkStandbyMode(false),
        _registeredPowerEventHandlers(false),
        _preChangeClientId(0),
        _preChangeClientAdded(false),
        _powerEventJobQueued(false),
        _powerEventsAccepted(false),
        _castSuspended(false),
        _delayMonitorDone(true),
        _delayMonitorTransactionId(0),
        _networkManagerPlugin(nullptr),
        _adminLock(),
        _networkManagerNotification(*this),
        _systemServicesPlugin(nullptr),
        _systemServicesNotification(*this),
        _appManagerPlugin(nullptr),
        _appManagerNotification(*this)
        {
            LOGINFO("Call constructor");
            m_locateCastTimer.connect( bind( &XCastImplementation::onLocateCastTimer, this ));
            XCastImplementation::_instance = this;
        }

        XCastImplementation::~XCastImplementation()
        {
            LOGINFO("Call destructor");
            // A joinable std::thread at destruction calls std::terminate.
            stopPowerDelayMonitor(0, true);
            XCastImplementation::_instance = nullptr;
            _service = nullptr;
        }

        /**
         * Register a notification callback
         */
        Core::hresult XCastImplementation::Register(Exchange::IXCast::INotification *notification)
        {
            ASSERT(nullptr != notification);

            _adminLock.Lock();
            LOGINFO("Register notification %p", notification);

            // Make sure we can't register the same notification callback multiple times
            if (std::find(_xcastNotification.begin(), _xcastNotification.end(), notification) == _xcastNotification.end())
            {
                _xcastNotification.push_back(notification);
                notification->AddRef();
            }
            else
            {
                LOGERR("same notification is registered already");
            }
            _adminLock.Unlock();
            return Core::ERROR_NONE;
        }

        /**
         * Unregister a notification callback
         */
        Core::hresult XCastImplementation::Unregister(Exchange::IXCast::INotification *notification)
        {
            Core::hresult status = Core::ERROR_GENERAL;

            ASSERT(nullptr != notification);

            _adminLock.Lock();
            // we just unregister one notification once
            auto itr = std::find(_xcastNotification.begin(), _xcastNotification.end(), notification);
            if (itr != _xcastNotification.end())
            {
                _xcastNotification.erase(itr);
                status = Core::ERROR_NONE;
            }
            else
            {
                LOGERR("notification not found");
            }
            _adminLock.Unlock();
            if (Core::ERROR_NONE == status)
            {
                notification->Release();
                LOGINFO("Unregister notification");
            }
            return status;
        }

        uint32_t XCastImplementation::Initialize(bool networkStandbyMode)
        {
            LOGINFO("Entering..!!!");
            if(nullptr == m_xcast_manager)
            {
                m_networkStandbyMode = networkStandbyMode;
                m_xcast_manager  = XCastManager::getInstance();
                if(nullptr != m_xcast_manager)
                {
                    m_xcast_manager->setService(this);
                    startTimer(LOCATE_CAST_FIRST_TIMEOUT_IN_MILLIS);
                }
                else {
                    LOGERR("Failed to get XCastManager instance");
                }
            }
            LOGINFO("Exiting ..!!!");
            return Core::ERROR_NONE;
        }

        void XCastImplementation::Deinitialize(void)
        {
            LOGINFO("Entering..!!!");

            // Must run before taking m_TimerMutexSync: an in-flight power handler may be waiting on it.
            stopPowerEventProcessing();
            stopPowerDelayMonitor(0, true);

            lock_guard<mutex> timerLck(m_TimerMutexSync);

            if (_service != nullptr)
            {
                _service->Unregister(&_pluginStateNotification);
                lock_guard<mutex> lck(_pluginStateCallbackLock);
            }
            unregisterNetworkEventHandlers();
            {
                lock_guard<mutex> lck(_networkManagerCallbackLock);
            }
            unregisterAppManagerEventHandlers();
            {
                lock_guard<mutex> lck(_appManagerCallbackLock);
            }
            unregisterSystemEventHandlers();
            {
                lock_guard<mutex> lck(_systemServicesCallbackLock);
            }
            unregisterPowerEventHandlers();

            if(nullptr != m_xcast_manager)
            {
                m_xcast_manager->setService(nullptr);
                stopTimer();
                m_xcast_manager->shutdown();
                m_xcast_manager = nullptr;
            }
            _castSuspended = false;
            if (_networkManagerPlugin) {
                _networkManagerPlugin->Release();
                _networkManagerPlugin = nullptr;
            }
            if (_appManagerPlugin)
            {
                _appManagerPlugin->Release();
                _appManagerPlugin = nullptr;
            }
            if (_systemServicesPlugin)
            {
                _systemServicesPlugin->Release();
                _systemServicesPlugin = nullptr;
            }
            {
                lock_guard<mutex> lck(_powerManagerLock);
                if (_powerManagerPlugin) {
                    _powerManagerPlugin.Reset();
                }
            }
            // Reset static variables to default values for test isolation
            #ifdef XCAST_ENABLED_BY_DEFAULT
            m_xcastEnable = true;
            #else
            m_xcastEnable = false;
            #endif
            #ifdef XCAST_ENABLED_BY_DEFAULT_IN_STANDBY
            m_standbyBehavior = true;
            #else
            m_standbyBehavior = false;
            #endif
            LOGINFO("Exiting ...");
        }

        void XCastImplementation::onActiveInterfaceChange(const string prevActiveInterface, const string currentActiveinterface)
        {
            lock_guard<mutex> lck(_networkManagerCallbackLock);
            LOGINFO("Interface changed, old interface[%s], new interface[%s]", prevActiveInterface.c_str(), currentActiveinterface.c_str());
            updateNWConnectivityStatus(currentActiveinterface.c_str(), true);
        }

        void XCastImplementation::onIPAddressChange(const string interface, const string ipversion, const string ipaddress, const Exchange::INetworkManager::IPStatus status)
        {
            lock_guard<mutex> lck(_networkManagerCallbackLock);
            if (("IPv4" == ipversion) && (Exchange::INetworkManager::IP_ACQUIRED == status))
            {
                bool isAcquired = false;
                if (!ipaddress.empty())
                {
                    isAcquired = true;
                }
                updateNWConnectivityStatus(interface.c_str(), isAcquired, ipaddress.c_str());
            }
        }

        void XCastImplementation::InitializeSystemServices(PluginHost::IShell* service)
        {
            if (nullptr == _systemServicesPlugin)
            {
                _systemServicesPlugin =
                    service->QueryInterfaceByCallsign<WPEFramework::Exchange::ISystemServices>(XCAST_SYSTEM_CALLSIGN);
                if (_systemServicesPlugin != nullptr)
                {
                    registerSystemEventHandlers();
                }
                else
                {
                    LOGERR("Failed to get SystemServices instance");
                }
            }
        }

        int XCastImplementation::updateSystemFriendlyName()
        {
            bool success;
            string friendlyName;

            if (nullptr == _systemServicesPlugin)
            {
                LOGERR("SystemServices plugin is not initialized");
                return Core::ERROR_GENERAL;
            }

            auto ret = _systemServicesPlugin->GetFriendlyName(friendlyName, success);

            if (Core::ERROR_NONE == ret)
            {
                if (success)
                {
                    setFriendlyName(friendlyName);
                }
                else
                {
                    ret = Core::ERROR_GENERAL;
                    LOGERR("getSystemFriendlyName call failed");
                }
            }
            else
            {
                LOGERR("getSystemFriendlyName call failed E[%u]", ret);
            }

            return ret;
        }

        void XCastImplementation::onFriendlyNameUpdateHandler(const string& friendlyName)
        {
            lock_guard<mutex> lck(_systemServicesCallbackLock);
            LOGINFO("[Friendly Name Event] Msg[%s]", friendlyName.c_str());

            if (!friendlyName.empty())
            {
                setFriendlyName(friendlyName);
                LOGINFO("friendlyName[%s]", friendlyName.c_str());
                JsonObject params;
                params["friendlyName"] = friendlyName.c_str();
                dispatchEvent(PROCESS_FRIENDLY_NAME, "", params);
            }
        }

        void XCastImplementation::threadSystemFriendlyNameChangeEvent(void)
        {
            bool enabledStatus = false;
            if (m_xcastEnable && ( (m_standbyBehavior == true) || ((m_standbyBehavior == false)&&(m_powerState == WPEFramework::Exchange::IPowerManager::POWER_STATE_ON))))
            {
                enabledStatus = true;
            }
            const string currentFriendlyName = getFriendlyName();
            LOGINFO("Updating FriendlyName from Timer [%s] status[%x]", currentFriendlyName.c_str(), enabledStatus);
            enableCastService(currentFriendlyName, enabledStatus);
        }

        uint32_t XCastImplementation::Configure(PluginHost::IShell* service)
        {
            uint32_t result = Core::ERROR_NONE;
            if (( nullptr == _service ) && (service))
            {
                LOGINFO("Call initialise()");
                _service = service;
                _service->AddRef();
                {
                    lock_guard<mutex> lck(_powerEventQueueLock);
                    _powerEventsAccepted = true;
                }
                InitializePowerManager(service);
                Initialize(m_networkStandbyMode);
                InitializeSystemServices(service);
                InitializeAppManager(service);
                if (Core::ERROR_NONE == updateSystemFriendlyName())
                {
                    LOGINFO("updateSystemFriendlyName successfully [%s]", getFriendlyName().c_str());
                }
                _service->Register(&_pluginStateNotification);
            }
            else if ((_service) && ( nullptr == service ))
            {
                LOGINFO("Call deinitialise()");
                Deinitialize();
                PluginHost::IShell* releasedService = _service;
                _service = nullptr;
                releasedService->Release();
            }
            else
            {
                LOGERR("Invalid call");
                result = Core::ERROR_GENERAL;
            }
            return result;
        }

        void XCastImplementation::InitializePowerManager(PluginHost::IShell* service)
        {
            LOGINFO("Entering ...");
            _powerManagerPlugin = PowerManagerInterfaceBuilder(_T(XCAST_POWER_MANAGER_CALLSIGN))
                .withIShell(service)
                .withRetryIntervalMS(XCAST_POWER_RETRY_INTERVAL_MS)
                .withRetryCount(XCAST_POWER_RETRY_COUNT)
                .createInterface();

            if (_powerManagerPlugin) {
                LOGINFO("PowerManagerInterfaceBuilder created successfully");
                checkPowerAndNetworkStandbyStates();
                registerPowerEventHandlers();
            }
            else {
                LOGERR("Failed to get PowerManager instance");
            }
            LOGINFO("Exiting ...");
        }

        void XCastImplementation::InitializeNetworkManager(PluginHost::IShell* service)
        {
            if (nullptr == _networkManagerPlugin)
            {
                _networkManagerPlugin =
                    service->QueryInterfaceByCallsign<WPEFramework::Exchange::INetworkManager>(XCAST_NETWORK_MANAGER_CALLSIGN);
                if (_networkManagerPlugin != nullptr)
                {
                    registerNetworkEventHandlers();
                }
                else
                {
                    LOGERR("Failed to get NetworkManager instance");
                }
            }
        }

        void XCastImplementation::registerPowerEventHandlers()
        {
            if (!_registeredPowerEventHandlers && _powerManagerPlugin) {
                {
                    lock_guard<mutex> lck(_powerEventQueueLock);
                    _powerEventsAccepted = true;
                }
                const Core::hresult networkStandbyStatus = _powerManagerPlugin->Register(
                    _pwrMgrNotification.baseInterface<Exchange::IPowerManager::INetworkStandbyModeChangedNotification>());
                const Core::hresult preChangeStatus = _powerManagerPlugin->Register(
                    _pwrMgrNotification.baseInterface<Exchange::IPowerManager::IModePreChangeNotification>());

                if ((Core::ERROR_NONE == networkStandbyStatus) && (Core::ERROR_NONE == preChangeStatus)) {
                    LOGINFO("PowerManager event notifications registered");
                    _registeredPowerEventHandlers = true;

                    uint32_t clientId = 0;
                    const Core::hresult addStatus = _powerManagerPlugin->AddPowerModePreChangeClient(POWER_PRECHANGE_CLIENT_NAME, clientId);
                    if (Core::ERROR_NONE == addStatus) {
                        lock_guard<mutex> lck(_powerManagerLock);
                        _preChangeClientId = clientId;
                        _preChangeClientAdded = true;
                        LOGINFO("Added as PowerModePreChange client, clientId[%u]", clientId);
                    }
                    else {
                        LOGERR("AddPowerModePreChangeClient failed [%x]", addStatus);
                    }
                }
                else {
                    LOGERR("Failed to register PowerManager event notifications: network standby[%x], power mode pre-change[%x]",
                        networkStandbyStatus, preChangeStatus);
                    if (Core::ERROR_NONE == networkStandbyStatus) {
                        const Core::hresult status = _powerManagerPlugin->Unregister(
                            _pwrMgrNotification.baseInterface<Exchange::IPowerManager::INetworkStandbyModeChangedNotification>());
                        if (Core::ERROR_NONE != status)
                        {
                            LOGERR("Failed to roll back INetworkStandbyModeChangedNotification: %x", status);
                        }
                    }
                    if (Core::ERROR_NONE == preChangeStatus) {
                        const Core::hresult status = _powerManagerPlugin->Unregister(
                            _pwrMgrNotification.baseInterface<Exchange::IPowerManager::IModePreChangeNotification>());
                        if (Core::ERROR_NONE != status)
                        {
                            LOGERR("Failed to roll back IModePreChangeNotification: %x", status);
                        }
                    }
                }
            }
        }

        void XCastImplementation::unregisterPowerEventHandlers()
        {
            if (_registeredPowerEventHandlers && _powerManagerPlugin) {
                // PowerManager requires the pre-change client to be removed before unregistering the notification.
                {
                    lock_guard<mutex> lck(_powerManagerLock);
                    if (_preChangeClientAdded) {
                        const Core::hresult status =
                            _powerManagerPlugin->RemovePowerModePreChangeClient(_preChangeClientId);
                        if (Core::ERROR_NONE == status)
                        {
                            _preChangeClientAdded = false;
                            LOGINFO("PowerModePreChange client removed");
                        }
                        else
                        {
                            LOGERR("Failed to remove PowerModePreChange client: %x", status);
                        }
                    }
                }
                // Unregister outside _powerManagerLock: it waits for an in-flight callback that may need the lock.
                Core::hresult status = _powerManagerPlugin->Unregister(
                    _pwrMgrNotification.baseInterface<Exchange::IPowerManager::IModePreChangeNotification>());
                if (Core::ERROR_NONE != status)
                {
                    LOGERR("Failed to unregister IModePreChangeNotification: %x", status);
                }
                status = _powerManagerPlugin->Unregister(
                    _pwrMgrNotification.baseInterface<Exchange::IPowerManager::INetworkStandbyModeChangedNotification>());
                if (Core::ERROR_NONE != status)
                {
                    LOGERR("Failed to unregister INetworkStandbyModeChangedNotification: %x", status);
                }
                _registeredPowerEventHandlers = false;
            }
        }

        void XCastImplementation::registerNetworkEventHandlers()
        {
            if (_networkManagerPlugin)
            {
                Core::hresult retStatus = _networkManagerPlugin->Register(&_networkManagerNotification);
                if (Core::ERROR_NONE == retStatus)
                {
                    LOGINFO("INetworkManager::Register event registered");
                }
                else
                {
                    LOGERR("Failed to register INetworkManager::Register event,Error[%x]",retStatus);
                }
            }
        }

        void XCastImplementation::unregisterNetworkEventHandlers()
        {
            if ( _networkManagerPlugin )
            {
                // Unregister should be called unconditionally. If not registered, it should be no-op
                const Core::hresult status = _networkManagerPlugin->Unregister(&_networkManagerNotification);
                if (Core::ERROR_NONE != status)
                {
                    LOGERR("Failed to unregister INetworkManager notifications: %x", status);
                }
            }
        }

        void XCastImplementation::registerSystemEventHandlers()
        {
            if (_systemServicesPlugin)
            {
                Core::hresult retStatus = _systemServicesPlugin->Register(&_systemServicesNotification);
                if (Core::ERROR_NONE == retStatus)
                {
                    LOGINFO("ISystemServices::Register event registered");
                }
                else
                {
                    LOGERR("Failed to register ISystemServices::Register event,Error[%x]",retStatus);
                }
            }
        }

        void XCastImplementation::unregisterSystemEventHandlers()
        {
            if (_systemServicesPlugin)
            {
                // Unregister should be called unconditionally. If not registered, it should be no-op
                const Core::hresult status = _systemServicesPlugin->Unregister(&_systemServicesNotification);
                if (Core::ERROR_NONE != status)
                {
                    LOGERR("Failed to unregister ISystemServices notifications: %x", status);
                }
            }
        }

        void XCastImplementation::InitializeAppManager(PluginHost::IShell* service)
        {
            if (nullptr == _appManagerPlugin)
            {
                _appManagerPlugin =
                    service->QueryInterfaceByCallsign<WPEFramework::Exchange::IAppManager>(XCAST_APP_MANAGER_CALLSIGN);
                if (_appManagerPlugin != nullptr)
                {
                    registerAppManagerEventHandlers();
                }
                else
                {
                    LOGERR("Failed to get AppManager instance");
                }
            }
        }

        void XCastImplementation::onPluginActivated(const string& callsign, PluginHost::IShell* plugin)
        {
            if (plugin == nullptr)
            {
                return;
            }

            lock_guard<mutex> lck(_pluginStateCallbackLock);
            if ((callsign == XCAST_SYSTEM_CALLSIGN) && (_systemServicesPlugin == nullptr))
            {
                InitializeSystemServices(_service);
            }
            else if ((callsign == XCAST_NETWORK_MANAGER_CALLSIGN) && (_networkManagerPlugin == nullptr))
            {
                InitializeNetworkManager(_service);
            }
            else if ((callsign == XCAST_APP_MANAGER_CALLSIGN) && (_appManagerPlugin == nullptr))
            {
                InitializeAppManager(_service);
            }
        }

        void XCastImplementation::onPluginDeactivated(const string& callsign, PluginHost::IShell*)
        {
            lock_guard<mutex> lck(_pluginStateCallbackLock);
            if (callsign == XCAST_SYSTEM_CALLSIGN)
            {
                lock_guard<mutex> callbackLck(_systemServicesCallbackLock);
                if (_systemServicesPlugin != nullptr)
                {
                    _systemServicesPlugin->Release();
                    _systemServicesPlugin = nullptr;
                }
            }
            else if (callsign == XCAST_NETWORK_MANAGER_CALLSIGN)
            {
                lock_guard<mutex> callbackLck(_networkManagerCallbackLock);
                if (_networkManagerPlugin != nullptr)
                {
                    _networkManagerPlugin->Release();
                    _networkManagerPlugin = nullptr;
                }
            }
            else if (callsign == XCAST_APP_MANAGER_CALLSIGN)
            {
                lock_guard<mutex> callbackLck(_appManagerCallbackLock);
                if (_appManagerPlugin != nullptr)
                {
                    _appManagerPlugin->Release();
                    _appManagerPlugin = nullptr;
                }
            }
        }

        void XCastImplementation::registerAppManagerEventHandlers()
        {
            if (_appManagerPlugin)
            {
                Core::hresult retStatus = _appManagerPlugin->Register(&_appManagerNotification);
                if (Core::ERROR_NONE == retStatus)
                {
                    LOGINFO("IAppManager::Register event registered");
                }
                else
                {
                    LOGERR("Failed to register IAppManager::Register event, Error[%x]", retStatus);
                }
            }
        }

        void XCastImplementation::unregisterAppManagerEventHandlers()
        {
            if (_appManagerPlugin)
            {
                const Core::hresult status = _appManagerPlugin->Unregister(&_appManagerNotification);
                if (Core::ERROR_NONE != status)
                {
                    LOGERR("Failed to unregister IAppManager notifications: %x", status);
                }
            }
        }

        void XCastImplementation::onAppLifecycleStateChanged(const string& appId, const string& appInstanceId,
            const Exchange::IAppManager::AppLifecycleState newState,
            const Exchange::IAppManager::AppLifecycleState oldState,
            const Exchange::IAppManager::AppErrorReason errorReason)
        {
            LOGINFO("onAppLifecycleStateChanged appId[%s] instanceId[%s] state[%d -> %d] errorReason[%d]",
                appId.c_str(), appInstanceId.c_str(),
                static_cast<int>(oldState), static_cast<int>(newState),
                static_cast<int>(errorReason));

            // Blocks Deinitialize's unregister/teardown until this in-flight callback completes.
            lock_guard<mutex> lck(_appManagerCallbackLock);

            if (nullptr == m_xcast_manager)
            {
                return;
            }

            // Only forward state changes for apps registered via RegisterApplications
            bool appFound = false;
            string appName;
            {
                lock_guard<mutex> lck(m_appConfigMutex);
                for (const DynamicAppConfig* pConfig : m_appConfigCache)
                {
                    if ((0 == strcmp(pConfig->appId, appId.c_str())) ||
                        ((pConfig->appId[0] == '\0') && (0 == strcmp(pConfig->appName, appId.c_str()))))
                    {
                        appFound = true;
                        appName = pConfig->appName;
                        break;
                    }
                }
            }

            if (!appFound)
            {
                LOGINFO("App[%s] not in registered app cache, skipping state update", appId.c_str());
                return;
            }

            string appstate;
            switch (newState)
            {
                case Exchange::IAppManager::APP_STATE_LOADING:
                case Exchange::IAppManager::APP_STATE_INITIALIZING:
                case Exchange::IAppManager::APP_STATE_RUNNING:
                case Exchange::IAppManager::APP_STATE_ACTIVE:
                    appstate = "running";
                    break;
                case Exchange::IAppManager::APP_STATE_SUSPENDED:
                case Exchange::IAppManager::APP_STATE_PAUSED:
                case Exchange::IAppManager::APP_STATE_HIBERNATED:
                    appstate = "suspended";
                    break;
                case Exchange::IAppManager::APP_STATE_UNLOADED:
                case Exchange::IAppManager::APP_STATE_TERMINATING:
                    appstate = "stopped";
                    break;
                default:
                    LOGWARN("Unhandled AppLifecycleState[%d] for app[%s], skipping",
                        static_cast<int>(newState), appId.c_str());
                    return;
            }

            string errorStr = (errorReason == Exchange::IAppManager::APP_ERROR_NONE) ? "none" : "internal";

            LOGINFO("applicationStateChanged app[%s] appId[%s] instanceId[%s] state[%s] error[%s]",
                appName.c_str(), appId.c_str(), appInstanceId.c_str(), appstate.c_str(), errorStr.c_str());
            m_xcast_manager->applicationStateChanged(appName, appstate, appInstanceId, errorStr);
        }

        void XCastImplementation::notifyAppActions(const string& appId, const string& appContentData)
        {
            LOGWARN("AppActions notifyAppActions appId: %s", appId.c_str());
            Exchange::IAppActions* appActionsPlugin =
                (_service != nullptr) ?
                _service->QueryInterfaceByCallsign<Exchange::IAppActions>(XCAST_APP_ACTIONS_CALLSIGN) : nullptr;
            if (appActionsPlugin)
            {
                string actionIntent;
                JsonObject actionRequest;
                JsonObject actionRequestData;
                JsonObject action;
                JsonObject data;
                data["appContentData"] = appContentData;
                action["action"] = "launch";
                action["data"] = data;
                actionRequestData["appId"] = appId;
                actionRequestData["intent"] = action;
                actionRequest["actionType"] = "org.rdk.app.launch";
                actionRequest["actionData"] = actionRequestData;
                actionRequest.ToString(actionIntent);

                const Core::hresult result = appActionsPlugin->ActionStart("DIAL", actionIntent, appId);
                if (Core::ERROR_NONE != result)
                {
                    LOGERR("AppActions::ActionStart failed for app[%s] intent[%s], Error[%x]",
                        appId.c_str(), actionIntent.c_str(), result);
                }
                appActionsPlugin->Release();
            }
            else
            {
                LOGWARN("AppActions plugin not available, skipping ActionStart for app[%s]", appId.c_str());
            }
        }

        void XCastImplementation::checkPowerAndNetworkStandbyStates()
        {
            Core::hresult retStatus = Core::ERROR_GENERAL;
            PowerState pwrStateCur = WPEFramework::Exchange::IPowerManager::POWER_STATE_UNKNOWN;
            PowerState pwrStatePrev = WPEFramework::Exchange::IPowerManager::POWER_STATE_UNKNOWN;
            bool nwStandby = false;

            if (_powerManagerPlugin) {
                retStatus = _powerManagerPlugin->GetPowerState(pwrStateCur, pwrStatePrev);
                if (Core::ERROR_NONE == retStatus)
                {
                    m_powerState = pwrStateCur;
                    LOGINFO("m_powerState:%d", pwrStateCur);
                }

                retStatus = _powerManagerPlugin->GetNetworkStandbyMode(nwStandby);
                if (Core::ERROR_NONE == retStatus)
                {
                    m_networkStandbyMode = nwStandby;
                    LOGINFO("m_networkStandbyMode:%u ",nwStandby);
                }
            }
        }

        bool XCastImplementation::enqueuePowerEvent(const PowerEvent& event)
        {
            bool submitJob = false;
            {
                lock_guard<mutex> lck(_powerEventQueueLock);
                if (!_powerEventsAccepted)
                {
                    LOGWARN("Power event type[%d] dropped, power event processing stopped", event.type);
                    return false;
                }
                _powerEventQueue.push_back(event);
                if (!_powerEventJobQueued)
                {
                    _powerEventJobQueued = true;
                    submitJob = true;
                }
            }
            if (submitJob)
            {
                Core::IWorkerPool::Instance().Submit(Job::Create(this, PROCESS_POWER_EVENTS, "", JsonObject()));
            }
            return true;
        }

        void XCastImplementation::processPowerEvents()
        {
            while (true)
            {
                lock_guard<mutex> handlerLck(_powerEventHandlerLock);
                PowerEvent event;
                {
                    lock_guard<mutex> lck(_powerEventQueueLock);
                    if (_powerEventQueue.empty())
                    {
                        _powerEventJobQueued = false;
                        return;
                    }
                    event = _powerEventQueue.front();
                    _powerEventQueue.pop_front();
                }

                switch (event.type)
                {
                    case PowerEvent::PRE_CHANGE:
                        handlePowerModePreChange(event);
                        break;
                    case PowerEvent::NETWORK_STANDBY_CHANGED:
                        LOGINFO("networkStandbyMode:%u ", event.networkStandbyMode);
                        m_networkStandbyMode = event.networkStandbyMode;
                        SetNetworkStandbyMode(event.networkStandbyMode);
                        break;
                }
            }
        }

        void XCastImplementation::handlePowerModePreChange(const PowerEvent& event)
        {
            LOGINFO("[%d] -- > [%d] transactionId[%d] m_standbyBehavior:%d", event.currentState, event.newState,
                    event.transactionId, m_standbyBehavior.load());
            if ((WPEFramework::Exchange::IPowerManager::POWER_STATE_STANDBY_DEEP_SLEEP == event.newState) ||
                (WPEFramework::Exchange::IPowerManager::POWER_STATE_OFF == event.newState))
            {
                LOGINFO("Stopping cast service ahead of deep sleep / off");
                _castSuspended = true;
                stopTimer();
                lock_guard<mutex> timerLck(m_TimerMutexSync);
                if (nullptr != m_xcast_manager)
                {
                    m_xcast_manager->deinitialize();
                }
            }
            else if (_castSuspended.exchange(false))
            {
                // Timer retries until the network is back, so no fixed post-resume delay is needed.
                LOGINFO("Restarting cast service after deep sleep");
                startTimer(LOCATE_CAST_FIRST_TIMEOUT_IN_MILLIS);
            }

            if (m_standbyBehavior == false)
            {
                bool enabledStatus = false;
                LOGINFO("m_xcastEnable:[%u] , newState:[%d] ", m_xcastEnable.load(), event.newState);
                if (m_xcastEnable && (WPEFramework::Exchange::IPowerManager::POWER_STATE_ON == event.newState))
                {
                    enabledStatus = true;
                }
                enableCastService(getFriendlyName(), enabledStatus);
            }

            stopPowerDelayMonitor(event.transactionId);
            lock_guard<mutex> lck(_powerManagerLock);
            if (_preChangeClientAdded && _powerManagerPlugin)
            {
                const Core::hresult status = _powerManagerPlugin->PowerModePreChangeComplete(_preChangeClientId, event.transactionId);
                if (Core::ERROR_NONE != status)
                {
                    LOGERR("PowerModePreChangeComplete failed transactionId[%d] [%x]", event.transactionId, status);
                }
                else
                {
                    LOGINFO("PowerModePreChangeComplete sent transactionId[%d]", event.transactionId);
                }
            }
        }

        void XCastImplementation::onPowerModePreChange(const PowerState currentState, const PowerState newState, const int transactionId)
        {
            m_powerState = newState;
            const bool onDeepsleep = ((WPEFramework::Exchange::IPowerManager::POWER_STATE_STANDBY_DEEP_SLEEP == newState) ||
                                     (WPEFramework::Exchange::IPowerManager::POWER_STATE_OFF == newState));
            if (onDeepsleep)
            {
                // Reserve time before queueing teardown; the monitor only extends it if teardown overruns.
                requestPowerModeChangeDelay(transactionId, DEEP_SLEEP_TEARDOWN_BUDGET_SEC);
                startPowerDelayMonitor(transactionId);
            }

            PowerEvent event;
            event.type = PowerEvent::PRE_CHANGE;
            event.currentState = currentState;
            event.newState = newState;
            event.transactionId = transactionId;
            if (!enqueuePowerEvent(event) && onDeepsleep)
            {
                stopPowerDelayMonitor(transactionId);
            }
        }

        void XCastImplementation::requestPowerModeChangeDelay(int transactionId, int delaySec)
        {
            lock_guard<mutex> lck(_powerManagerLock);
            if (_powerManagerPlugin && _preChangeClientAdded)
            {
                const Core::hresult status = _powerManagerPlugin->DelayPowerModeChangeBy(_preChangeClientId, transactionId, delaySec);
                if (Core::ERROR_NONE != status)
                {
                    LOGERR("DelayPowerModeChangeBy failed transactionId[%d] [%x]", transactionId, status);
                }
                else
                {
                    LOGINFO("DelayPowerModeChangeBy [%d]s requested transactionId[%d]", delaySec, transactionId);
                }
            }
        }

        void XCastImplementation::startPowerDelayMonitor(int transactionId)
        {
            lock_guard<mutex> ctrl(_delayMonitorCtrlLock);
            if (_delayMonitorThread.joinable())
            {
                {
                    lock_guard<mutex> lk(_delayMonitorLock);
                    _delayMonitorDone = true;
                }
                _delayMonitorCv.notify_all();
                _delayMonitorThread.join();
            }
            {
                lock_guard<mutex> lk(_delayMonitorLock);
                _delayMonitorDone = false;
            }
            _delayMonitorTransactionId = transactionId;
            _delayMonitorThread = std::thread(&XCastImplementation::powerDelayMonitor, this, transactionId);
        }

        void XCastImplementation::stopPowerDelayMonitor(int transactionId, bool force)
        {
            lock_guard<mutex> ctrl(_delayMonitorCtrlLock);
            if (!_delayMonitorThread.joinable() || (!force && (transactionId != _delayMonitorTransactionId)))
            {
                return;
            }
            {
                lock_guard<mutex> lk(_delayMonitorLock);
                _delayMonitorDone = true;
            }
            _delayMonitorCv.notify_all();
            _delayMonitorThread.join();
        }

        void XCastImplementation::powerDelayMonitor(int transactionId)
        {
            const auto start = std::chrono::steady_clock::now();
            int reservedSec = DEEP_SLEEP_TEARDOWN_BUDGET_SEC;
            unique_lock<mutex> lk(_delayMonitorLock);
            // Wake only just before the current reservation expires, so a fast teardown never requests an extension.
            while (!_delayMonitorCv.wait_until(lk, start + std::chrono::seconds(reservedSec - DEEP_SLEEP_DELAY_RENEW_MARGIN_SEC), [this] { return _delayMonitorDone; }))
            {
                if (reservedSec >= DEEP_SLEEP_MAX_DELAY_SEC)
                {
                    LOGERR("Teardown exceeded [%d]s, no further delay requested transactionId[%d]", DEEP_SLEEP_MAX_DELAY_SEC, transactionId);
                    break;
                }
                const int extensionSec = std::min(DEEP_SLEEP_DELAY_EXTENSION_SEC, DEEP_SLEEP_MAX_DELAY_SEC - reservedSec);
                LOGWARN("Teardown still in progress after [%d]s, extending by [%d]s transactionId[%d]",
                        reservedSec - DEEP_SLEEP_DELAY_RENEW_MARGIN_SEC, extensionSec, transactionId);
                lk.unlock();
                // The delay is measured from now, so include the margin still left on the current reservation.
                requestPowerModeChangeDelay(transactionId, DEEP_SLEEP_DELAY_RENEW_MARGIN_SEC + extensionSec);
                lk.lock();
                reservedSec += extensionSec;
            }
        }

        void XCastImplementation::stopPowerEventProcessing()
        {
            {
                lock_guard<mutex> lck(_powerEventQueueLock);
                _powerEventsAccepted = false;
                _powerEventQueue.clear();
                _powerEventJobQueued = false;
            }
            // Wait for any in-flight power event handler to finish.
            lock_guard<mutex> handlerLck(_powerEventHandlerLock);
        }

        void XCastImplementation::onXcastApplicationLaunchRequestWithParam (string appName, string strPayLoad, string strQuery, string strAddDataUrl)
        {
            LOGINFO("[EVENT] appName[%s], strPayLoad[%s], strQuery[%s], strAddDataUrl[%s]",
                    appName.c_str(),strPayLoad.c_str(),strQuery.c_str(),strAddDataUrl.c_str());
            notifyAppActions(appName, strPayLoad);
            JsonObject params;
            params["appName"]  = appName.c_str();
            params["strPayLoad"]  = strPayLoad.c_str();
            params["strQuery"]  = strQuery.c_str();
            params["strAddDataUrl"]  = strAddDataUrl.c_str();
            dispatchEvent(LAUNCH_REQUEST_WITH_PARAMS, "", params);
        }

        void XCastImplementation::onXcastApplicationLaunchRequest(string appName, string parameter)
        {
            LOGINFO("[EVENT] appName[%s], parameter[%s]",appName.c_str(),parameter.c_str());
            notifyAppActions(appName, parameter);
            JsonObject params;
            params["appName"]  = appName.c_str();
            params["parameter"]  = parameter.c_str();
            dispatchEvent(LAUNCH_REQUEST, "", params);
        }

        void XCastImplementation::onXcastApplicationStopRequest(string appName, string appId)
        {
            LOGINFO("[EVENT] appName[%s], appId[%s]",appName.c_str(),appId.c_str());
            Exchange::IAppManager* appManagerPlugin = nullptr;
            {
                lock_guard<mutex> lck(_appManagerCallbackLock);
                if (_appManagerPlugin != nullptr)
                {
                    appManagerPlugin = _appManagerPlugin;
                    appManagerPlugin->AddRef();
                }
            }
            if (appManagerPlugin != nullptr)
            {
                const Core::hresult result = appManagerPlugin->KillApp(appId);
                if (Core::ERROR_NONE != result)
                {
                    LOGERR("IAppManager::KillApp failed for app[%s], Error[%x]", appId.c_str(), result);
                }
                appManagerPlugin->Release();
            }
            else
            {
                LOGWARN("AppManager plugin not available, skipping KillApp for app[%s]", appId.c_str());
            }
            JsonObject params;
            params["appName"]  = appName.c_str();
            params["appId"]  = appId.c_str();
            dispatchEvent(STOP_REQUEST, "", params);
        }

        void XCastImplementation::onXcastApplicationHideRequest(string appName, string appId)
        {
            LOGINFO("[EVENT] appName[%s], appId[%s]",appName.c_str(),appId.c_str());
            Exchange::IAppManager* appManagerPlugin = nullptr;
            {
                lock_guard<mutex> lck(_appManagerCallbackLock);
                if (_appManagerPlugin != nullptr)
                {
                    appManagerPlugin = _appManagerPlugin;
                    appManagerPlugin->AddRef();
                }
            }
            if (appManagerPlugin != nullptr)
            {
                const Core::hresult result = appManagerPlugin->CloseApp(appId);
                if (Core::ERROR_NONE != result)
                {
                    LOGERR("IAppManager::CloseApp failed for app[%s], Error[%x]", appId.c_str(), result);
                }
                appManagerPlugin->Release();
            }
            else
            {
                LOGWARN("AppManager plugin not available, skipping CloseApp for app[%s]", appId.c_str());
            }
            JsonObject params;
            params["appName"]  = appName.c_str();
            params["appId"]  = appId.c_str();
            dispatchEvent(HIDE_REQUEST, "", params);
        }

        void XCastImplementation::onXcastApplicationResumeRequest(string appName, string appId)
        {
            LOGINFO("[EVENT] appName[%s], appId[%s]",appName.c_str(),appId.c_str());
            notifyAppActions(appName, "");
            JsonObject params;
            params["appName"]  = appName.c_str();
            params["appId"]  = appId.c_str();
            dispatchEvent(RESUME_REQUEST, "", params);
        }

        void XCastImplementation::onXcastApplicationStateRequest(string appName, string appId)
        {
            LOGINFO("[EVENT] appName[%s], appId[%s]",appName.c_str(),appId.c_str());
            JsonObject params;
            params["appName"]  = appName.c_str();
            params["appId"]  = appId.c_str();
            dispatchEvent(STATE_REQUEST, "", params);
        }

        void XCastImplementation::onXcastUpdatePowerStateRequest(string powerState)
        {
            LOGINFO("[EVENT] powerState[%s]",powerState.c_str());
            JsonObject params;
            params["powerstate"]  = powerState.c_str();
            setPowerState(powerState);
        }

        bool XCastImplementation::connectToGDialService(void)
        {
            LOGINFO("Entering ...");
            std::string interface,ipaddress;
            bool status = false;

            if (_service == nullptr) {
                LOGERR("Service is not initialized");
                return false;
            }

            getDefaultNameAndIPAddress(interface,ipaddress);
            if (!interface.empty())
            {
                status = m_xcast_manager->initialize(_service, interface, m_networkStandbyMode);
                if( true == status)
                {
                    setActiveInterface(getInterfaceNameToType(interface));
                }
            }
            LOGINFO("GDialService[%u]IF[%s]IP[%s]",status,interface.c_str(),ipaddress.c_str());
            LOGINFO("Exiting ...");
            return status;
        }

        string XCastImplementation::getInterfaceNameToType(const string & interface)
        {
            if(interface == "wlan0")
                return string("WIFI");
            else if(interface == "eth0")
                return string("ETHERNET");
            return string("");
        }

        bool XCastImplementation::getDefaultNameAndIPAddress(std::string& interface, std::string& ipaddress)
        {
            LOGINFO("Entering ...");
            bool returnValue = false;

            InitializeNetworkManager(_service);

            Exchange::INetworkManager* networkManagerPlugin = nullptr;
            {
                lock_guard<mutex> lck(_networkManagerCallbackLock);
                if (_networkManagerPlugin != nullptr)
                {
                    networkManagerPlugin = _networkManagerPlugin;
                    networkManagerPlugin->AddRef();
                }
            }
            if (nullptr == networkManagerPlugin)
            {
                LOGINFO("WARN::Unable to get Network plugin handle not yet");
                return false;
            }

            uint32_t rc = Core::ERROR_GENERAL;
            Exchange::INetworkManager::InterfaceType interfaceType = Exchange::INetworkManager::INTERFACE_TYPE_UNKNOWN;
            rc = networkManagerPlugin->GetPrimaryInterface(interface, interfaceType);

            if (Core::ERROR_NONE != rc)
            {
                LOGERR("Failed to get Primary Interface from NM: %u",rc);
            }
            else
            {
                Exchange::INetworkManager::IPAddress address{};

                LOGINFO("Primary Interface is [%s]",interface.c_str());
                rc = networkManagerPlugin->GetIPSettings(interface, "IPv4", address);

                if (Core::ERROR_NONE != rc)
                {
                    LOGERR("Failed to get IP Settings from NM: %u",rc);
                }
                else
                {
                    if (!address.ipaddress.empty())
                    {
                        ipaddress = address.ipaddress;
                        if ("IPv4" == address.ipversion)
                        {
                            if( 32 < address.prefix || 0 == address.prefix )
                            {
                                LOGERR("Invalid prefix %d", address.prefix);
                            }
                            else
                            {
                                returnValue = true;
                                LOGINFO("IPv4[%s] Prefix[%d] DHCP[%s]GW[%s]PriDNS[%s]SecDNS[%s]",
                                        address.ipaddress.c_str(),
                                        address.prefix,
                                        address.dhcpserver.c_str(),
                                        address.gateway.c_str(),
                                        address.primarydns.c_str(),
                                        address.secondarydns.c_str());
                            }
                        }
                        else
                        {
                            LOGWARN("Non IPv4 Address returned");
                        }
                    }
                }
            }
            networkManagerPlugin->Release();
            LOGINFO("Exiting ...");
            return returnValue;
        }

        void XCastImplementation::updateNWConnectivityStatus(std::string nwInterface, bool nwConnected, std::string ipaddress)
        {
            std::string mappedInterface = getInterfaceNameToType(nwInterface);
            const std::string activeInterface = getActiveInterface();
            bool status = false;

            LOGINFO("Interface[%s]Mapped[%s] Connected[%u] IP[%s]",nwInterface.c_str(),mappedInterface.c_str(),nwConnected,ipaddress.c_str());
            if(nwConnected)
            {
                if(mappedInterface.compare("ETHERNET")==0){
                    LOGINFO("Connectivity type Ethernet");
                    status = true;
                }
                else if(mappedInterface.compare("WIFI")==0){
                    LOGINFO("Connectivity type WIFI");
                    status = true;
                }
                else{
                    LOGERR("Connectivity type Unknown");
                }
            }
            else
            {
                LOGERR("Connectivity type Unknown");
            }
            if (!m_locateCastTimer.isActive())
            {
                if (status)
                {
                    if ((0 != mappedInterface.compare(activeInterface)) ||
                        ((0 == mappedInterface.compare(activeInterface)) && !ipaddress.empty()))
                    {
                        if (m_xcast_manager)
                        {
                            LOGINFO("Stopping GDialService");
                            m_xcast_manager->deinitialize();
                        }
                        LOGINFO("Timer started to monitor active interface");
                        startTimer(LOCATE_CAST_FIRST_TIMEOUT_IN_MILLIS);
                    }
                }
            }
        }

        void XCastImplementation::onLocateCastTimer()
        {
            LOGINFO("Timer Entrying ...");
            {
                lock_guard<mutex> lck(m_TimerMutexSync);
                if (_castSuspended)
                {
                    LOGINFO("Cast service suspended for deep sleep, not connecting");
                    stopTimer();
                    return;
                }
                if( false == connectToGDialService())
                {
                    LOGINFO("Retry after 10 sec...");
                    m_locateCastTimer.setInterval(LOCATE_CAST_SECOND_TIMEOUT_IN_MILLIS);
                    LOGINFO("Timer Exiting ...");
                    return ;
                }
                stopTimer();
            }

            if (nullptr != m_xcast_manager)
            {
                LOGINFO("isDynamicRegistrationsRequired[%u]", m_isDynamicRegistrationsRequired.load());
                if (m_isDynamicRegistrationsRequired)
                {
                    std::vector<DynamicAppConfig*> appConfigList;
                    lock_guard<mutex> lck(m_appConfigMutex);
                    appConfigList = m_appConfigCache;
                    dumpDynamicAppCacheList(string("CachedAppsFromTimer"), appConfigList);
                    LOGINFO("> calling registerApplications");
                    m_xcast_manager->registerApplications (appConfigList);
                }
                string cachedFriendlyName;
                bool cachedEnableState = false;
                getCastServiceCache(cachedFriendlyName, cachedEnableState);
                m_xcast_manager->enableCastService(cachedFriendlyName, cachedEnableState);
            }
            LOGINFO("Timer still active ? %d ",m_locateCastTimer.isActive());
            LOGINFO("Timer Exiting ...");
        }

        uint32_t XCastImplementation::enableCastService(string friendlyname,bool enableService)
        {
            LOGINFO("friendlyname[%s] status[%d]", friendlyname.c_str(), enableService);
            if (nullptr != m_xcast_manager)
            {
                m_xcast_manager->enableCastService(friendlyname,enableService);
            }
            setCastServiceCache(friendlyname, enableService);
            return Core::ERROR_NONE;
        }

        void XCastImplementation::startTimer(int interval)
        {
            LOGINFO("Entering ...");
            stopTimer();
            m_locateCastTimer.start(interval);
            LOGINFO("Exiting ...");
        }

        void XCastImplementation::stopTimer()
        {
            LOGINFO("Entering ...");
            if (m_locateCastTimer.isActive())
            {
                m_locateCastTimer.stop();
            }
            LOGINFO("Exiting ...");
        }

        bool XCastImplementation::isTimerActive()
        {
            return (m_locateCastTimer.isActive());
        }

        void XCastImplementation::dispatchEvent(Event event, string callsign, const JsonObject &params)
        {
            Core::IWorkerPool::Instance().Submit(Job::Create(this, event, std::move(callsign), params));
        }

        void XCastImplementation::Dispatch(Event event, string callsign, const JsonObject params)
        {
            if (PROCESS_POWER_EVENTS == event)
            {
                processPowerEvents();
                return;
            }
            if (PROCESS_FRIENDLY_NAME == event)
            {
                lock_guard<mutex> handlerLck(_powerEventHandlerLock);
                bool accepted = false;
                {
                    lock_guard<mutex> lck(_powerEventQueueLock);
                    accepted = _powerEventsAccepted;
                }
                if (accepted)
                {
                    threadSystemFriendlyNameChangeEvent();
                }
                return;
            }

            std::vector<Exchange::IXCast::INotification*> notifications;
            _adminLock.Lock();
            for (Exchange::IXCast::INotification* notification : _xcastNotification)
            {
                notification->AddRef();
                notifications.push_back(notification);
            }
            _adminLock.Unlock();

            LOGINFO("Event[%d] callsign[%s]", event, callsign.c_str());
            for (Exchange::IXCast::INotification* notification : notifications)
            {
                switch(event)
                {
                    case LAUNCH_REQUEST_WITH_PARAMS:
                    {
                        string appName = params["appName"].String();
                        string strPayLoad = params["strPayLoad"].String();
                        string strQuery = params["strQuery"].String();
                        string strAddDataUrl = params["strAddDataUrl"].String();
                        notification->OnApplicationLaunchRequestWithParam(appName,strPayLoad,strQuery,strAddDataUrl);
                    }
                    break;
                    case LAUNCH_REQUEST:
                    {
                        string appName = params["appName"].String();
                        string parameter = params["parameter"].String();
                        notification->OnApplicationLaunchRequest(appName,parameter);
                    }
                    break;
                    case STOP_REQUEST:
                    {
                        string appName = params["appName"].String();
                        string appId = params["appId"].String();
                        notification->OnApplicationStopRequest(appName,appId);
                    }
                    break;
                    case HIDE_REQUEST:
                    {
                        string appName = params["appName"].String();
                        string appId = params["appId"].String();
                        notification->OnApplicationHideRequest(appName,appId);
                    }
                    break;
                    case STATE_REQUEST:
                    {
                        string appName = params["appName"].String();
                        string appId = params["appId"].String();
                        notification->OnApplicationStateRequest(appName,appId);
                    }
                    break;
                    case RESUME_REQUEST:
                    {
                        string appName = params["appName"].String();
                        string appId = params["appId"].String();
                        notification->OnApplicationResumeRequest(appName,appId);
                    }
                    break;
                    default: break;
                }
                notification->Release();
            }
        }

        void XCastImplementation::dumpDynamicAppCacheList(string strListName, std::vector<DynamicAppConfig*>& appConfigList)
        {
            LOGINFO ("=================Current Apps[%s] size[%d] ===========================", strListName.c_str(), (int)appConfigList.size());
            for (DynamicAppConfig* pDynamicAppConfig : appConfigList)
            {
                LOGINFO ("Apps: appName:%s, appId:%s, prefixes:%s, cors:%s, allowStop:%d, query:%s, payload:%s",
                            pDynamicAppConfig->appName,
                            pDynamicAppConfig->appId,
                            pDynamicAppConfig->prefixes,
                            pDynamicAppConfig->cors,
                            pDynamicAppConfig->allowStop,
                            pDynamicAppConfig->query,
                            pDynamicAppConfig->payload);
            }
            LOGINFO ("=================================================================");
        }

        Core::hresult XCastImplementation::SetApplicationState(const string& applicationName, const Exchange::IXCast::State& state, const string& applicationId, const Exchange::IXCast::ErrorCode& error,Exchange::IXCast::XCastSuccess &success)
        {
            LOGINFO("App[%s] AppId[%s] State[%d] Error[%d]", applicationName.c_str(), applicationId.c_str() , state , error);
            success.success = false;
            uint32_t status = Core::ERROR_GENERAL;
            if(!applicationName.empty() && (nullptr != m_xcast_manager))
            {
                string appstate = "";
                if (state == Exchange::IXCast::State::RUNNING)
                {
                    appstate = "running";
                }
                else if (state == Exchange::IXCast::State::STOPPED)
                {
                    appstate = "stopped";
                }
                else if(state == Exchange::IXCast::State::HIDDEN)
                {
                    appstate = "suspended";
                }

                string errorStr = "";
                if (error == Exchange::IXCast::ErrorCode::NONE)
                {
                    errorStr = "none";
                }
                else if (error == Exchange::IXCast::ErrorCode::FORBIDDEN)
                {
                    errorStr = "forbidden";
                }
                else if (error == Exchange::IXCast::ErrorCode::UNAVAILABLE)
                {
                    errorStr = "unavailable";
                }
                else if (error == Exchange::IXCast::ErrorCode::INVALID)
                {
                    errorStr = "invalid";
                }
                else if (error == Exchange::IXCast::ErrorCode::INTERNAL)
                {
                    errorStr = "internal";
                }
                else
                {
                    LOGERR("Invalid Error Code [%u]",error);
                    return Core::ERROR_GENERAL;
                }

                m_xcast_manager->applicationStateChanged(applicationName.c_str(), appstate.c_str(), applicationId.c_str(), errorStr.c_str());
                success.success = true;
                status = Core::ERROR_NONE;
            }
            else
            {
                LOGERR("m_xcast_manager is NULL");
            }
            return status;
        }

        Core::hresult XCastImplementation::GetProtocolVersion(string &protocolVersion , bool &success)
        {
            success = false;
            if (nullptr != m_xcast_manager)
            {
                LOGINFO("m_xcast_manager is not null");
                protocolVersion = m_xcast_manager->getProtocolVersion();
                success = true;
            }
            return Core::ERROR_NONE;
        }

        Core::hresult XCastImplementation::GetAdditionalDataURL(const string& applicationName, string& additionalDataURL, bool& success)
        {
            additionalDataURL.clear();
            success = false;
            if (nullptr == m_xcast_manager)
            {
                LOGERR("m_xcast_manager is NULL");
            }
            else
            {
                success = m_xcast_manager->getAdditionalDataUrl(applicationName, additionalDataURL);
                if (!success)
                {
                    LOGERR("Additional data URL unavailable for unregistered app[%s]", applicationName.c_str());
                }
            }
            return Core::ERROR_NONE;
        }

        Core::hresult XCastImplementation::SetNetworkStandbyMode(bool networkStandbyMode)
        {
            LOGINFO("networkStandbyMode [%d]", networkStandbyMode);
            if (nullptr != m_xcast_manager)
            {
                m_xcast_manager->setNetworkStandbyMode(networkStandbyMode);
                m_networkStandbyMode = networkStandbyMode;
            }
            return Core::ERROR_NONE;
        }

        Core::hresult XCastImplementation::SetManufacturerName(const string &manufacturername, Exchange::IXCast::XCastSuccess &success)
        {
            uint32_t status = Core::ERROR_GENERAL;
            LOGINFO("ManufacturerName [%s]", manufacturername.c_str());
            success.success = false;
            if (nullptr != m_xcast_manager)
            {
                m_xcast_manager->setManufacturerName(manufacturername);
                success.success = true;
                status = Core::ERROR_NONE;
            }
            return status;
        }

        Core::hresult XCastImplementation::GetManufacturerName(string &manufacturername , bool &success)
        {
            if (nullptr != m_xcast_manager)
            {
                manufacturername = m_xcast_manager->getManufacturerName();
                LOGINFO("Manufacturer[%s]", manufacturername.c_str());
                success = true;
            }
            else
            {
                LOGERR("m_xcast_manager is NULL");
                success = false;
                return Core::ERROR_GENERAL;
            }
            return Core::ERROR_NONE;
        }

        Core::hresult XCastImplementation::SetModelName(const string &modelname, Exchange::IXCast::XCastSuccess &success)
        {
            uint32_t status = Core::ERROR_GENERAL;
            success.success = false;
            LOGINFO("ModelName [%s]", modelname.c_str());
            if (nullptr != m_xcast_manager)
            {
                m_xcast_manager->setModelName(modelname);
                success.success = true;
                status = Core::ERROR_NONE;
            }
            return status;
        }

        Core::hresult XCastImplementation::GetModelName(string &modelname , bool &success)
        {
            if (nullptr != m_xcast_manager)
            {
                modelname = m_xcast_manager->getModelName();
                LOGINFO("Model[%s]", modelname.c_str());
            }
            else
            {
                LOGERR("m_xcast_manager is NULL");
                return Core::ERROR_GENERAL;
            }
            success = true;
            return Core::ERROR_NONE;
        }

        Core::hresult XCastImplementation::SetEnabled(const bool& enabled, Exchange::IXCast::XCastSuccess &success)
        {
            LOGINFO("setEnabled [%d]",enabled);
            bool isEnabled = false;
            bool currentNetworkStandbyMode = m_networkStandbyMode;

            m_xcastEnable= enabled;
            success.success = false;
            if ((!_registeredPowerEventHandlers) && (enabled))
            {
                // Fallback for when the early registration in InitializePowerManager() did not run
                // (e.g. _powerManagerPlugin was not yet available); registerPowerEventHandlers() is a
                // no-op if already registered, so this preserves lazy registration without duplicating it.
                checkPowerAndNetworkStandbyStates();
                registerPowerEventHandlers();
            }

            if (m_xcastEnable && ( (m_standbyBehavior == true) || ((m_standbyBehavior == false)&&(m_powerState == WPEFramework::Exchange::IPowerManager::POWER_STATE_ON))))
            {
                isEnabled = true;
            }
            LOGINFO("m_xcastEnable[%d], isEnabled[%d]" , m_xcastEnable.load(), isEnabled);
            enableCastService(getFriendlyName(),isEnabled);
            if (currentNetworkStandbyMode != m_networkStandbyMode) {
                SetNetworkStandbyMode(m_networkStandbyMode);
            }
            success.success = true;
            return Core::ERROR_NONE;
        }

        Core::hresult XCastImplementation::GetEnabled(bool &enabled , bool &success )
        {
            LOGINFO("m_xcastEnable [%d]", m_xcastEnable.load());
            enabled = m_xcastEnable.load();
            success = true;
            return Core::ERROR_NONE;
        }

        Core::hresult XCastImplementation::SetStandbyBehavior(const Exchange::IXCast::StandbyBehavior &standbybehavior, Exchange::IXCast::XCastSuccess &success)
        {
            LOGINFO("standbybehavior [%d]", standbybehavior);
            success.success = false;
            bool enabled = false;
            if (standbybehavior == Exchange::IXCast::StandbyBehavior::ACTIVE)
            {
                enabled = true;
            }
            else if (standbybehavior == Exchange::IXCast::StandbyBehavior::INACTIVE)
            {
                enabled = false;
            }
            else
            {
                LOGERR("Invalid standby behavior [%d]", standbybehavior);
                return Core::ERROR_GENERAL;
            }
            m_standbyBehavior = enabled;
            success.success = true;
            LOGINFO("m_standbyBehavior[%d]", m_standbyBehavior.load());
            return Core::ERROR_NONE;
        }

        Core::hresult XCastImplementation::GetStandbyBehavior(Exchange::IXCast::StandbyBehavior &standbybehavior, bool &success)
        {
            LOGINFO("m_standbyBehavior[%d]", m_standbyBehavior.load());
            if(m_standbyBehavior.load())
                standbybehavior = Exchange::IXCast::StandbyBehavior::ACTIVE;
            else
                standbybehavior = Exchange::IXCast::StandbyBehavior::INACTIVE;
            success = true;
            return Core::ERROR_NONE;
        }

        Core::hresult XCastImplementation::SetFriendlyName(const string& friendlyname, Exchange::IXCast::XCastSuccess &success)
        {
            LOGINFO("friendlyname[%s]", friendlyname.c_str());
            uint32_t result = Core::ERROR_GENERAL;

            success.success = false;
            bool enabledStatus = false;
            if (!friendlyname.empty())
            {
                setFriendlyName(friendlyname);
                if (m_xcastEnable && ( (m_standbyBehavior == true) || ((m_standbyBehavior == false)&&(m_powerState == WPEFramework::Exchange::IPowerManager::POWER_STATE_ON))))
                {
                    enabledStatus = true;
                }
                enableCastService(friendlyname, enabledStatus);
                success.success = true;
                result = Core::ERROR_NONE;
            }
            return result;
        }

        Core::hresult XCastImplementation::GetFriendlyName(string &friendlyname , bool &success )
        {
            friendlyname = getFriendlyName();
            LOGINFO("m_friendlyName[%s]", friendlyname.c_str());
            success = true;
            return Core::ERROR_NONE;
        }

        bool XCastImplementation::deleteFromDynamicAppCache(vector<string>& appsToDelete)
        {
            LOGINFO("Entering ...");
            bool ret = true;
            {lock_guard<mutex> lck(m_appConfigMutex);
                /*Check if existing cache need to be updated*/
                std::vector<int> entriesTodelete;
                for (string appNameToDelete : appsToDelete) {
                    bool found = false;
                    int index = 0;
                    for (DynamicAppConfig* pDynamicAppConfigOld : m_appConfigCache) {
                        if (0 == strcmp(pDynamicAppConfigOld->appName, appNameToDelete.c_str())){
                            entriesTodelete.push_back(index);
                            found = true;
                            break;
                        }
                        index ++;
                    }
                    if (!found) {
                        LOGINFO("[%s] not existing in the dynamic cache", appNameToDelete.c_str());
                    }
                }
                std::sort(entriesTodelete.begin(), entriesTodelete.end(), std::greater<int>());
                for (int indexToDelete : entriesTodelete) {
                    LOGINFO("Going to delete the entry: [%d] from m_appConfigCache  size: [%d]", indexToDelete, (int)m_appConfigCache.size());
                    //Delete the old unwanted item here.
                    DynamicAppConfig* pDynamicAppConfigOld = m_appConfigCache[indexToDelete];
                    m_appConfigCache.erase (m_appConfigCache.begin()+indexToDelete);
                    free (pDynamicAppConfigOld);
                    pDynamicAppConfigOld = nullptr;
                }
                entriesTodelete.clear();
            }
            LOGINFO("Exiting ...");
            //Even if requested app names not there return true.
            return ret;
        }

        void XCastImplementation::updateDynamicAppCache(Exchange::IXCast::IApplicationInfoIterator* const appInfoList)
        {
            std::vector <DynamicAppConfig*> appConfigList;
            if (appInfoList != nullptr)
            {
                LOGINFO("Applications:");
                Exchange::IXCast::ApplicationInfo appInfo;
                while (appInfoList->Next(appInfo))
                {
                    LOGINFO("Application: [%s]", appInfo.appName.c_str());
                    DynamicAppConfig* pDynamicAppConfig = (DynamicAppConfig*) malloc (sizeof(DynamicAppConfig));
                    if(pDynamicAppConfig)
                    {
                        memset ((void*)pDynamicAppConfig, '\0', sizeof(DynamicAppConfig));

                        memset (pDynamicAppConfig->appName, '\0', sizeof(pDynamicAppConfig->appName));
                        strncpy (pDynamicAppConfig->appName, appInfo.appName.c_str(), sizeof(pDynamicAppConfig->appName) - 1);
                        pDynamicAppConfig->appName[sizeof(pDynamicAppConfig->appName) - 1] = '\0';

                        memset (pDynamicAppConfig->appId, '\0', sizeof(pDynamicAppConfig->appId));
                        strncpy (pDynamicAppConfig->appId, appInfo.appId.c_str(), sizeof(pDynamicAppConfig->appId) - 1);
                        pDynamicAppConfig->appId[sizeof(pDynamicAppConfig->appId) - 1] = '\0';

                        memset (pDynamicAppConfig->prefixes, '\0', sizeof(pDynamicAppConfig->prefixes));
                        strncpy (pDynamicAppConfig->prefixes, appInfo.prefixes.c_str(), sizeof(pDynamicAppConfig->prefixes) - 1);
                        pDynamicAppConfig->prefixes[sizeof(pDynamicAppConfig->prefixes) - 1] = '\0';

                        memset (pDynamicAppConfig->cors, '\0', sizeof(pDynamicAppConfig->cors));
                        strncpy (pDynamicAppConfig->cors, appInfo.cors.c_str(), sizeof(pDynamicAppConfig->cors) - 1);
                        pDynamicAppConfig->cors[sizeof(pDynamicAppConfig->cors) - 1] = '\0';

                        memset (pDynamicAppConfig->query, '\0', sizeof(pDynamicAppConfig->query));
                        strncpy (pDynamicAppConfig->query, appInfo.query.c_str(), sizeof(pDynamicAppConfig->query) - 1);
                        pDynamicAppConfig->query[sizeof(pDynamicAppConfig->query) - 1] = '\0';

                        memset (pDynamicAppConfig->payload, '\0', sizeof(pDynamicAppConfig->payload));
                        strncpy (pDynamicAppConfig->payload, appInfo.payload.c_str(), sizeof(pDynamicAppConfig->payload) - 1);
                        pDynamicAppConfig->payload[sizeof(pDynamicAppConfig->payload) - 1] = '\0';

                        pDynamicAppConfig->allowStop = appInfo.allowStop ? true : false;

                        LOGINFO("appName[%s], appId[%s], prefixes[%s], cors[%s], allowStop[%d], query[%s], payload[%s]",
                                pDynamicAppConfig->appName,
                            pDynamicAppConfig->appId,
                                pDynamicAppConfig->prefixes,
                                pDynamicAppConfig->cors,
                                pDynamicAppConfig->allowStop,
                                pDynamicAppConfig->query,
                                pDynamicAppConfig->payload);
                        appConfigList.push_back (pDynamicAppConfig);
                    }
                    else
                    {
                        LOGERR("Memory allocation failed for DynamicAppConfig");
                        return;
                    }
                }
            }

            dumpDynamicAppCacheList(string("appConfigList"), appConfigList);
            vector<string> appsToDelete;
            for (DynamicAppConfig* pDynamicAppConfig : appConfigList) {
                    appsToDelete.push_back(string(pDynamicAppConfig->appName));
            }
            deleteFromDynamicAppCache (appsToDelete);

            LOGINFO("appConfigList count[%d]", (int)appConfigList.size());
            //Update the new entries here.
            {
                lock_guard<mutex> lck(m_appConfigMutex);
                for (DynamicAppConfig* pDynamicAppConfig : appConfigList) {
                    m_appConfigCache.push_back(pDynamicAppConfig);
                }
                LOGINFO("m_appConfigCache count[%d]", (int)m_appConfigCache.size());
            }
            //Clear the tempopary list here
            appsToDelete.clear();
            appConfigList.clear();
            lock_guard<mutex> lck(m_appConfigMutex);
            dumpDynamicAppCacheList(string("m_appConfigCache"), m_appConfigCache);
            return;
        }

        Core::hresult XCastImplementation::RegisterApplications(Exchange::IXCast::IApplicationInfoIterator* const appInfoList, Exchange::IXCast::XCastSuccess &success)
        {
            LOGINFO("Entering ...");
            const string currentFriendlyName = getFriendlyName();
            enableCastService(currentFriendlyName,false);
            m_isDynamicRegistrationsRequired = true;
            updateDynamicAppCache(appInfoList);
            std::vector<DynamicAppConfig*> appConfigList;
            {
                lock_guard<mutex> lck(m_appConfigMutex);
                appConfigList = m_appConfigCache;
            }
            dumpDynamicAppCacheList(string("m_appConfigCache"), appConfigList);
            lock_guard<mutex> lck(m_appConfigMutex);
            //Pass the dynamic cache to xdial process
            if (nullptr != m_xcast_manager) {
                m_xcast_manager->registerApplications(m_appConfigCache);
            }

            LOGINFO("m_xcastEnable[%d] m_standbyBehavior[%d] m_powerState[%d]",
                    m_xcastEnable.load(), m_standbyBehavior.load(), m_powerState.load());
            /*Reenabling cast service after registering Applications*/
            if (m_xcastEnable && ( (m_standbyBehavior == true) || ((m_standbyBehavior == false)&&(m_powerState == WPEFramework::Exchange::IPowerManager::POWER_STATE_ON))))
            {
                enableCastService(currentFriendlyName,true);
            }
            else {
                LOGINFO("CastService not enabled");
            }
            success.success = true;
            LOGINFO("Exiting ...");
            return Core::ERROR_NONE;
        }

        Core::hresult XCastImplementation::UnregisterApplications(Exchange::IXCast::IStringIterator* const apps, Exchange::IXCast::XCastSuccess &success)
        {
            LOGINFO("Entering ...");
            auto returnStatus = false;
            /*Disable cast service before registering Applications*/
            const string currentFriendlyName = getFriendlyName();
            enableCastService(currentFriendlyName,false);
            m_isDynamicRegistrationsRequired = true;

            std::vector<string> appsToDelete;
            string appName;
            while (apps->Next(appName))
            {
                LOGINFO("Going to delete the app [%s] from dynamic cache", appName.c_str());
                appsToDelete.push_back(appName);
            }

            returnStatus = deleteFromDynamicAppCache(appsToDelete);

            std::vector<DynamicAppConfig*> appConfigList;
            {
                lock_guard<mutex> lck(m_appConfigMutex);
                appConfigList = m_appConfigCache;
            }
            dumpDynamicAppCacheList(string("m_appConfigCache"), appConfigList);
            if (nullptr != m_xcast_manager) {
                m_xcast_manager->registerApplications(appConfigList);
            }

            LOGINFO("m_xcastEnable[%d] m_standbyBehavior[%d] m_powerState[%d]",
                    m_xcastEnable.load(), m_standbyBehavior.load(), m_powerState.load());
            /*Reenabling cast service after registering Applications*/
            if (m_xcastEnable && ( (m_standbyBehavior == true) || ((m_standbyBehavior == false)&&(m_powerState == WPEFramework::Exchange::IPowerManager::POWER_STATE_ON))))
            {
                enableCastService(currentFriendlyName,true);
            }
            else {
                LOGINFO("CastService not enabled");
            }
            success.success = (returnStatus)? true : false;
            LOGINFO("Exiting ...");
            return (returnStatus)? Core::ERROR_NONE : Core::ERROR_GENERAL;
        }

        bool XCastImplementation::setPowerState(const string &powerState)
        {
            PowerState cur_powerState = m_powerState,
            new_powerState = WPEFramework::Exchange::IPowerManager::POWER_STATE_OFF;
            Core::hresult status = Core::ERROR_GENERAL;
            bool ret = true;
            LOGINFO("PowerState[%s]",powerState.c_str());
            if ("ON" == powerState )
            {
                new_powerState = WPEFramework::Exchange::IPowerManager::POWER_STATE_ON;
            }
            else if ("STANDBY" == powerState)
            {
                new_powerState = WPEFramework::Exchange::IPowerManager::POWER_STATE_STANDBY;
            }
            else if ("TOGGLE" == powerState)
            {
                new_powerState = ( WPEFramework::Exchange::IPowerManager::POWER_STATE_ON == cur_powerState ) ? WPEFramework::Exchange::IPowerManager::POWER_STATE_STANDBY : WPEFramework::Exchange::IPowerManager::POWER_STATE_ON;
            }

            if ((WPEFramework::Exchange::IPowerManager::POWER_STATE_OFF != new_powerState) && (cur_powerState != new_powerState))
            {
                if (_powerManagerPlugin)
                {
                    status = _powerManagerPlugin->SetPowerState(0, new_powerState, "random");
                }

                if (status == Core::ERROR_GENERAL)
                {
                    ret = false;
                    LOGINFO("Failed to change power state [%d] -> [%d] ret[%x]",cur_powerState,new_powerState,ret);
                }
                else
                {
                    LOGINFO("changing power state [%d] -> [%d] success",cur_powerState,new_powerState);
                }
            }
            return ret;
        }
    } // namespace Plugin
} // namespace WPEFramework
