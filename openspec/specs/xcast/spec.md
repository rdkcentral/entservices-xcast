# XCast Plugin Specification

## Purpose

Defines the observable behavior of the XCast Thunder plugin (`org.rdk.Xcast`), which makes the device a DIAL/cast receiver: it registers castable applications, relays cast launch/stop/hide/resume/state requests to the platform, and reports application state back to casting clients.

## Overview
XCast is a Thunder plugin that turns the device into a DIAL/cast receiver. This specification describes the plugin as implemented in `XCast/`. It covers the plugin lifecycle, the `Exchange::IXCast` JSON-RPC surface, application registration, cast request routing, power/standby and network behavior, and device identity. Where the code and the generated `XCast.md` disagree, this spec follows the code.

## Description
The plugin shell (`XCast`) runs inside Thunder and loads an implementation (`XCastImplementation`) in the process selected by the `PLUGIN_XCAST_MODE` build option (default `Local`). The implementation drives a gdial-server DIAL/SSDP service through `XCastManager`. It depends on the PowerManager, NetworkManager, System, AppManager, AppActions and DeviceInfo plugins, on RFC parameters, and on device files (`/etc/device.properties`, gpid and device-id files).

Casting clients discover the device through the DIAL service. Launch, stop, hide, resume and state requests from clients are routed to AppManager and AppActions and are also emitted as plugin notifications. Application state flows back to the DIAL service from `setApplicationState` and from AppManager lifecycle events. The cast service is activated or deactivated according to the enabled flag, standby behavior and power state, and is torn down and restarted around deep sleep and network changes.

The JSON-RPC surface is defined by `Exchange::IXCast` (`entservices-apis/apis/XCast/IXCast.h`) and documented in the generated `XCast.md`. Rationale and scope decisions are in the originating change `document-xcast-spec` (proposal and design).

### Architecture

```
 Client --JSON-RPC--> XCast (plugin shell, in Thunder)
                         | COM-RPC
                         v
                   XCastImplementation (process per root.mode)
                     |        |         |          |          |
                     v        v         v          v          v
               PowerMgr  NetworkMgr   System    AppManager  AppActions
                     ^
                     |
               XCastManager --> gdial-server (DIAL/SSDP)
                     ^
                     +-- RFC, /etc/device.properties, gpid/device-id files, DeviceInfo
```

| Library | Class | Role |
| --- | --- | --- |
| libWPEFrameworkXCast.so | XCast (IPlugin, JSONRPC) | In-process shell. Registers the JSON-RPC methods and events (generated JXCast), owns the connection to the implementation, and forwards notifications as JSON-RPC events. |
| libWPEFrameworkXCastImplementation.so | XCastImplementation (Exchange::IXCast, Exchange::IConfiguration, XCastNotifier) | Business logic. Holds enabled, standby, friendly-name and application-cache state. Handles power, network, System and AppManager events. |
| (same as implementation) | XCastManager (GDialNotifier) | Owns the gdial service instance, builds its startup arguments, and relays DIAL callbacks to the implementation. |

### Event flow

Cast requests from a casting client:

```
 gdial callback (launch / stop / hide / resume / state)
   -> XCastManager::onApplication*
   -> XCastImplementation::onXcastApplication*
        launch, resume -> AppActions.ActionStart("DIAL", intent, appId)
        stop           -> AppManager.KillApp(appId)
        hide           -> AppManager.CloseApp(appId)
        state          -> (no platform call)
   -> dispatchEvent -> worker pool -> every registered IXCast::INotification
   -> XCast::Notification -> JXCast::Event::* -> JSON-RPC subscribers
```

Power transitions:

```
 PowerManager OnPowerModePreChange(newState, transactionId)
   -> [DEEP_SLEEP / OFF] DelayPowerModeChangeBy(5 s) + start delay monitor
   -> enqueue -> worker pool -> handlePowerModePreChange
        DEEP_SLEEP / OFF : stop timer, destroy DIAL service
        other state      : restart DIAL timer if previously suspended
        standby inactive : activate only if enabled and newState == ON
   -> PowerModePreChangeComplete(transactionId)
```

Network changes:

```
 NetworkManager onActiveInterfaceChange / onIPAddressChange (IPv4 acquired)
   -> updateNWConnectivityStatus
        WIFI or ETHERNET -> destroy DIAL service, start 5 s timer
   -> onLocateCastTimer -> connectToGDialService (retry every 10 s)
        success -> replay cached registrations, apply activation rule
```

## Requirements

### Requirement: Plugin identity and activation
The plugin SHALL load under callsign `org.rdk.Xcast`, require the `Platform` precondition, and run its implementation in the process mode set by the `PLUGIN_XCAST_MODE` build option (default `Local`). Autostart and startup order SHALL come from `PLUGIN_XCAST_AUTOSTART` and `PLUGIN_XCAST_STARTUPORDER`.

#### Scenario: Default build configuration
- **WHEN** the plugin is built without overriding XCast options
- **THEN** its mode is `Local`, and autostart is `false`

#### Scenario: Plugin information
- **WHEN** a client queries the plugin information
- **THEN** the plugin returns the text "This XCast Plugin facilitates to persist event data for monitoring applications"

### Requirement: Initialization failure reporting
The plugin SHALL fail activation with a non-empty message when the implementation cannot be created, does not expose a configuration interface, or fails to configure. It SHALL NOT register JSON-RPC methods or notifications in those cases.

#### Scenario: Implementation unavailable
- **WHEN** the implementation is not created within 5000 ms
- **THEN** activation returns "XCast plugin could not be initialised"

#### Scenario: No configuration interface
- **WHEN** the implementation lacks the configuration interface
- **THEN** activation returns "XCast implementation did not provide a configuration interface"

#### Scenario: Configuration fails
- **WHEN** the implementation's configure step returns an error
- **THEN** activation returns "XCast could not be configured"

### Requirement: Deactivation on implementation failure
When the out-of-process implementation connection is lost, the plugin SHALL schedule its own deactivation with a failure reason.

#### Scenario: Implementation process dies
- **WHEN** the connection to the implementation process is deactivated
- **THEN** the plugin is moved to the deactivated state with reason FAILURE

### Requirement: Orderly shutdown
On deactivation the plugin SHALL unregister its JSON-RPC methods and notifications, tear down the implementation and release its remote connection, terminating the implementation process.

#### Scenario: Normal deactivation
- **WHEN** the plugin is deactivated
- **THEN** JSON-RPC methods are unregistered, the cast service is shut down, and the implementation connection is terminated

#### Scenario: State reset on shutdown
- **WHEN** the implementation is deinitialized
- **THEN** enabled and standby-behavior flags return to their build-time defaults

### Requirement: Build-time defaults
The initial enabled state SHALL be enabled only when `XCAST_ENABLED_BY_DEFAULT` is defined, otherwise disabled. The initial standby behavior SHALL be `active` only when `XCAST_ENABLED_BY_DEFAULT_IN_STANDBY` is defined, otherwise `inactive`.

#### Scenario: Neither define set
- **WHEN** the plugin starts in a build with neither define
- **THEN** `getEnabled` returns false and `getStandbyBehavior` returns `inactive`

### Requirement: Effective activation rule
The cast service SHALL be active to clients only when the service is enabled AND either standby behavior is `active` or the device power state is ON. Every operation that changes enablement, standby behavior, friendly name, application registration, or power state SHALL re-evaluate this rule.

#### Scenario: Enabled, standby inactive, device in standby
- **WHEN** the service is enabled, standby behavior is `inactive`, and power state is STANDBY
- **THEN** the cast service is deactivated

#### Scenario: Enabled, standby active, device in standby
- **WHEN** the service is enabled, standby behavior is `active`, and power state is STANDBY
- **THEN** the cast service is activated

### Requirement: Enable and disable the service
`setEnabled` SHALL store the flag and apply the effective activation rule, returning `success` true. `getEnabled` SHALL return the stored flag with `success` true.

#### Scenario: Enable while device is on
- **WHEN** `setEnabled(true)` is called and the device power state is ON
- **THEN** the cast service is activated and `getEnabled` returns true

#### Scenario: Enable for the first time without power registrations
- **WHEN** `setEnabled(true)` is called and power-manager notifications are not registered
- **THEN** the current power and network standby states are read and notifications are registered

### Requirement: Standby behavior
`setStandbyBehavior` SHALL accept `active` and `inactive`, store the value, and return `success` true. Any other value SHALL return `ERROR_GENERAL` with `success` false and leave the stored value unchanged. `getStandbyBehavior` SHALL return the stored value.

#### Scenario: Set active
- **WHEN** `setStandbyBehavior(active)` is called
- **THEN** `getStandbyBehavior` returns `active`

#### Scenario: Invalid value
- **WHEN** `setStandbyBehavior` is called with a value that is neither `active` nor `inactive`
- **THEN** the call returns `ERROR_GENERAL` and `success` false

### Requirement: Friendly name
`setFriendlyName` SHALL reject an empty name with `ERROR_GENERAL` and `success` false. Otherwise it SHALL store the name, re-apply the activation rule with the new name, and return `success` true. `getFriendlyName` SHALL return the stored name.

#### Scenario: Set a name
- **WHEN** `setFriendlyName("Living Room TV")` is called
- **THEN** `getFriendlyName` returns "Living Room TV"

#### Scenario: Empty name
- **WHEN** `setFriendlyName("")` is called
- **THEN** the call returns `ERROR_GENERAL`, `success` false, and the stored name is unchanged

### Requirement: Friendly name follows the System plugin
At startup the stored friendly name SHALL be read from the `org.rdk.System` plugin when available. After startup, a friendly-name-changed event from that plugin SHALL replace the stored name and re-apply the activation rule, ignoring empty names.

#### Scenario: System plugin renames the device
- **WHEN** `org.rdk.System` reports a new non-empty friendly name
- **THEN** `getFriendlyName` returns the new name and the cast service uses it

#### Scenario: Empty name from System plugin
- **WHEN** `org.rdk.System` reports an empty friendly name
- **THEN** the stored name is unchanged

### Requirement: Manufacturer and model names
`setManufacturerName` and `setModelName` SHALL store the value and return `success` true once the plugin is configured, applying it to the running DIAL service when there is one. When not configured they SHALL return `ERROR_GENERAL` with `success` false. The getters SHALL return the stored value, or `ERROR_GENERAL` with `success` false when not configured.

#### Scenario: Set model
- **WHEN** `setModelName("MyModel")` is called on a configured plugin
- **THEN** `getModelName` returns "MyModel"

#### Scenario: Defaults from device properties
- **WHEN** no model or manufacturer was set before the DIAL service starts
- **THEN** the values of `MODEL_NUM` and `MFG_NAME` in `/etc/device.properties` are used, when present

### Requirement: Protocol version query
`getProtocolVersion` SHALL return the DIAL protocol version reported by the running DIAL service, or `2.1` when the service is not running. When the plugin is not configured it SHALL return `ERROR_NONE` with `success` false.

#### Scenario: DIAL service not running
- **WHEN** `getProtocolVersion` is called while the DIAL service is stopped
- **THEN** the version "2.1" is returned with `success` true

### Requirement: Additional data URL query
`getAdditionalDataUrl` SHALL return the DIAL server's additional data URL for a registered application with `success` true. For an unregistered application, an unavailable DIAL service, or an unconfigured plugin it SHALL return `ERROR_NONE`, an empty URL, and `success` false.

#### Scenario: Registered application
- **WHEN** `getAdditionalDataUrl("YouTube")` is called for a registered application
- **THEN** the URL is returned and `success` is true

#### Scenario: Unregistered application
- **WHEN** `getAdditionalDataUrl` is called for an application that is not registered
- **THEN** the call returns `ERROR_NONE` with an empty URL and `success` false

### Requirement: Application registration
`registerApplications` SHALL add or replace, by application name, each supplied application (name, appId, prefixes, CORS origin, query, payload, allowStop) in a persistent in-memory cache and push the full cache to the DIAL service. It SHALL deactivate the cast service during the update and re-apply the activation rule afterwards, returning `success` true.

#### Scenario: Register new applications
- **WHEN** `registerApplications` is called with YouTube and Netflix entries
- **THEN** both entries are in the cache and the DIAL service receives the full list

#### Scenario: Re-register an existing name
- **WHEN** an application with an already-cached name is registered again
- **THEN** the cached entry is replaced rather than duplicated

#### Scenario: Registration while device is in standby with standby inactive
- **WHEN** `registerApplications` completes and the effective activation rule is false
- **THEN** the cast service stays deactivated

### Requirement: Application field limits
Registered field values SHALL be truncated to fixed capacities: name 64, appId 64, prefixes 128, CORS 128, query 2048, and payload 12288 characters. `allowStop` SHALL be treated as a boolean.

#### Scenario: Oversized name
- **WHEN** an application name longer than 63 characters is registered
- **THEN** it is truncated to 63 characters

### Requirement: Application unregistration
`unregisterApplications` SHALL remove cached applications whose name equals a supplied name, ignore unknown names, push the remaining cache to the DIAL service, re-apply the activation rule, and return `success` true. Matching by prefix is not performed.

#### Scenario: Remove a registered app
- **WHEN** `unregisterApplications(["YouTube"])` is called and YouTube is cached
- **THEN** YouTube is removed and the DIAL service receives the remaining list

#### Scenario: Unknown name
- **WHEN** `unregisterApplications` is called with a name that is not cached
- **THEN** the call returns `ERROR_NONE` with `success` true and the cache is unchanged

### Requirement: Registrations replayed after DIAL restart
Once any register or unregister call has occurred, the cached application list SHALL be pushed to the DIAL service each time it starts, and activation SHALL then use the last stored friendly name and enabled state.

#### Scenario: DIAL service restarts after a network change
- **WHEN** applications were registered and the DIAL service is restarted
- **THEN** the cached list is re-registered after the restart

### Requirement: Application state reporting from clients
`setApplicationState` SHALL map `running` to running, `stopped` to stopped, and `hidden` to suspended, map errors `none`, `forbidden`, `unavailable`, `invalid`, `internal` to their string forms, and report the state with the application ID to the DIAL service. An empty application name, an unconfigured plugin, or an unknown error code SHALL return `ERROR_GENERAL` with `success` false.

#### Scenario: Report running
- **WHEN** `setApplicationState("YouTube", running, "abcd1234", none)` is called
- **THEN** state `running` with error `none` is reported and `success` is true

#### Scenario: Empty name
- **WHEN** `setApplicationState` is called with an empty application name
- **THEN** the call returns `ERROR_GENERAL` with `success` false

### Requirement: Known deviation, unmapped application state
A state value outside the three mapped states SHALL currently be forwarded with an empty state string and still report `success` true. A future change MAY reject such values.

#### Scenario: Unmapped state value
- **WHEN** `setApplicationState` is called with a state that has no mapping
- **THEN** an empty state string is reported and `success` is true

### Requirement: Application state synchronization from AppManager
When AppManager reports a lifecycle change for an application in the registration cache, the plugin SHALL report the mapped state to the DIAL service using the instance ID. Matching SHALL be by appId, or by application name when the cached appId is empty. Changes for unregistered applications SHALL be ignored.

#### Scenario: State mapping
- **WHEN** a registered application moves to LOADING, INITIALIZING, RUNNING or ACTIVE
- **THEN** `running` is reported
- **AND** SUSPENDED, PAUSED or HIBERNATED report `suspended`
- **AND** UNLOADED or TERMINATING report `stopped`

#### Scenario: Error reason mapping
- **WHEN** the lifecycle change carries no error
- **THEN** error `none` is reported; any other reason reports `internal`

#### Scenario: Unregistered application
- **WHEN** AppManager reports a change for an application not in the cache
- **THEN** nothing is reported to the DIAL service

### Requirement: Launch request handling
For a launch request from a casting client, the plugin SHALL start the application through AppActions (action type `org.rdk.app.launch`, requester `DIAL`, application name as appId, payload or launch parameter as content) and SHALL emit `onApplicationLaunchRequestWithParam` (payload, query, additional data URL) or `onApplicationLaunchRequest` (parameter). If AppActions is unavailable or fails, the notification SHALL still be emitted.

#### Scenario: Launch with parameters
- **WHEN** a client launches an application with payload, query and additional data URL
- **THEN** AppActions starts it with the payload as content and `onApplicationLaunchRequestWithParam` is emitted

#### Scenario: AppActions missing
- **WHEN** a launch request arrives and AppActions is not available
- **THEN** the start step is skipped and the notification is still emitted

### Requirement: Resume request handling
For a resume request the plugin SHALL start the application through AppActions with empty content and SHALL emit `onApplicationResumeRequest` with the application name and ID.

#### Scenario: Resume
- **WHEN** a client requests resume
- **THEN** AppActions starts the application with empty content and `onApplicationResumeRequest` is emitted

### Requirement: Stop request handling
For a stop request the plugin SHALL call `KillApp` on AppManager with the application ID and SHALL emit `onApplicationStopRequest` regardless of the AppManager outcome.

#### Scenario: Stop
- **WHEN** a client requests stop
- **THEN** AppManager is asked to kill the application and `onApplicationStopRequest` is emitted

#### Scenario: AppManager failure
- **WHEN** `KillApp` fails or AppManager is unavailable
- **THEN** `onApplicationStopRequest` is still emitted

### Requirement: Hide request handling
For a hide request the plugin SHALL call `CloseApp` on AppManager with the application ID and SHALL emit `onApplicationHideRequest` regardless of the AppManager outcome.

#### Scenario: Hide
- **WHEN** a client requests hide
- **THEN** AppManager is asked to close the application and `onApplicationHideRequest` is emitted

### Requirement: State request handling
For a state request the plugin SHALL emit `onApplicationStateRequest` with the application name and ID and SHALL NOT call AppManager or AppActions.

#### Scenario: State query
- **WHEN** a client requests the state of an application
- **THEN** only `onApplicationStateRequest` is emitted

### Requirement: Notification delivery
Cast request notifications SHALL be delivered asynchronously to every registered observer. Registering the same observer twice SHALL be ignored, and unregistering an unknown observer SHALL return `ERROR_GENERAL`.

#### Scenario: Duplicate registration
- **WHEN** the same observer registers twice
- **THEN** it receives each notification once

### Requirement: Remote power state change
When the DIAL service requests a power state change, the plugin SHALL ask PowerManager to move to ON for `ON`, STANDBY for `STANDBY`, and the opposite of the current state for `TOGGLE`. Other values and no-op transitions SHALL NOT change power state.

#### Scenario: Toggle from standby
- **WHEN** the DIAL service requests `TOGGLE` while the device is in STANDBY
- **THEN** PowerManager is asked to set ON

### Requirement: Power pre-change client
When activated with PowerManager available, the plugin SHALL register as the power pre-change client "XCast" and as a network standby mode observer, and SHALL acknowledge every pre-change transaction after its handling completes. Power events SHALL be handled one at a time in arrival order.

#### Scenario: Acknowledge transition
- **WHEN** PowerManager announces a power mode pre-change
- **THEN** the plugin completes handling and then acknowledges that transaction

### Requirement: Cast service stopped for deep sleep or off
On a pre-change to DEEP_SLEEP or OFF the plugin SHALL stop connecting to the DIAL service, shut it down, and keep it down until a later pre-change to another state, then restart it after 5 seconds.

#### Scenario: Entering deep sleep
- **WHEN** PowerManager announces a transition to DEEP_SLEEP
- **THEN** the DIAL service is shut down before the transition is acknowledged

#### Scenario: Leaving deep sleep
- **WHEN** a later pre-change moves to a state other than DEEP_SLEEP or OFF
- **THEN** connection attempts resume within 5 seconds

### Requirement: Deep sleep delay reservation
On a pre-change to DEEP_SLEEP or OFF the plugin SHALL request a 5 second delay, and if teardown is still running shortly before it expires SHALL extend it in 2 second steps up to a total of 30 seconds. It SHALL stop extending once the transition is acknowledged.

#### Scenario: Fast teardown
- **WHEN** teardown completes within the first 5 seconds
- **THEN** no extension is requested

#### Scenario: Hung teardown
- **WHEN** teardown is still running after 30 seconds of reservation
- **THEN** no further delay is requested

### Requirement: Standby inactive follows power state
When standby behavior is `inactive`, each pre-change SHALL activate the cast service only if the service is enabled and the new state is ON, and deactivate it otherwise.

#### Scenario: Device goes to standby
- **WHEN** a pre-change to STANDBY occurs with standby `inactive` and the service enabled
- **THEN** the cast service is deactivated

### Requirement: Network standby mode
The plugin SHALL pass the PowerManager network standby mode to the DIAL service whenever it changes, and the DIAL service SHALL be started with wake-on-LAN enabled only when that mode is on and the WolWake RFC feature allows it.

#### Scenario: Network standby enabled
- **WHEN** PowerManager reports network standby mode on
- **THEN** the DIAL service is informed

### Requirement: Network-driven DIAL service connection
The plugin SHALL start the DIAL service on the primary interface reported by NetworkManager once it has a valid IPv4 address, first attempting 5 seconds after startup and retrying every 10 seconds until it succeeds. Interfaces `wlan0` and `eth0` SHALL be recognised as WIFI and ETHERNET.

#### Scenario: Network not ready
- **WHEN** NetworkManager has no primary interface with a valid IPv4 address
- **THEN** the plugin retries every 10 seconds

### Requirement: Reconnect on network changes
When the active interface changes, or the same interface acquires a new IPv4 address, the plugin SHALL shut down the DIAL service and restart connection attempts after 5 seconds. Non-WIFI, non-ETHERNET interfaces and non-IPv4 changes SHALL be ignored.

#### Scenario: Switch from WIFI to ETHERNET
- **WHEN** NetworkManager reports a new active interface `eth0`
- **THEN** the DIAL service is shut down and restarted on `eth0`

### Requirement: RFC feature gating
The DIAL service SHALL NOT be started with active casting when the `XDial.Enable` RFC parameter is not true. `XDial.FriendlyNameEnable` SHALL control friendly-name support (default on), `XDial.WolWakeEnable` SHALL control wake-on-LAN support (default on), and `XDial.AppList` SHALL supply a default application list.

#### Scenario: XDial disabled by RFC
- **WHEN** the `XDial.Enable` RFC parameter is not true at startup
- **THEN** the DIAL service is not started

### Requirement: Device identity for DIAL
The DIAL receiver UUID SHALL be taken from `deviceId` in `/tmp/gpid.txt`, else `/opt/www/authService/deviceid.dat`, else `/opt/www/whitebox/wbdevice.dat`, else a UUID v5 derived from the DeviceInfo plugin serial number. The default friendly name SHALL be `<model>_<manufacturer>`.

#### Scenario: gpid available
- **WHEN** `/tmp/gpid.txt` contains a `deviceId`
- **THEN** it is used as the lowercase UUID with whitespace, braces, commas, slashes and quotes removed

#### Scenario: No identity files
- **WHEN** none of the device ID files exist
- **THEN** a UUID v5 is generated from the DeviceInfo serial number and reused for later starts

### Requirement: Known deviations from the generated API documentation
This spec SHALL govern where it differs from `XCast.md`. Known differences are: the callsign is `org.rdk.Xcast` (not `org.rdk.XCast`), `getAdditionalDataUrl` failures return `ERROR_NONE` with `success` false, `unregisterApplications` matches names only, and the plugin version reported by Thunder metadata is 3.0.0.

#### Scenario: Documentation conflict
- **WHEN** `XCast.md` and this spec disagree
- **THEN** this spec describes the current behavior and the difference is tracked for a future change

## Architecture / Design

Component to code mapping:

| Component | Files | Responsibility | Requirements |
| --- | --- | --- | --- |
| Plugin shell | XCast/XCast.h, XCast/XCast.cpp | Lifecycle, JSON-RPC registration, notification forwarding, failure deactivation | Plugin identity and activation; Initialization failure reporting; Deactivation on implementation failure; Orderly shutdown; Notification delivery |
| Implementation: state and API | XCast/XCastImplementation.h, XCast/XCastImplementation.cpp | IXCast methods, enable/standby/friendly-name state, application cache | Build-time defaults; Effective activation rule; Enable and disable the service; Standby behavior; Friendly name; Manufacturer and model names; Protocol version query; Additional data URL query; Application registration; Application field limits; Application unregistration; Registrations replayed after DIAL restart; Application state reporting from clients |
| Implementation: cast requests | XCast/XCastImplementation.cpp | Launch/stop/hide/resume/state routing to AppManager and AppActions, AppManager state sync | Launch request handling; Resume request handling; Stop request handling; Hide request handling; State request handling; Application state synchronization from AppManager |
| Implementation: power | XCast/XCastImplementation.h, XCast/XCastImplementation.cpp | Pre-change client, serialized power event queue, deep-sleep teardown, delay monitor, remote power change | Remote power state change; Power pre-change client; Cast service stopped for deep sleep or off; Deep sleep delay reservation; Standby inactive follows power state; Network standby mode |
| Implementation: network and System | XCast/XCastImplementation.cpp | Interface/IP monitoring, locate-cast timer, System friendly-name follow | Network-driven DIAL service connection; Reconnect on network changes; Friendly name follows the System plugin |
| DIAL manager | XCast/XCastManager.h, XCast/XCastManager.cpp | gdial startup arguments, RFC gating, device identity, DIAL callbacks | RFC feature gating; Device identity for DIAL; Protocol version query; Additional data URL query |
| Shared types | XCast/XCastCommon.h, XCast/XCastNotifier.h | DynamicAppConfig record, observer interface | Application field limits |
| Module and config | XCast/Module.h, XCast/Module.cpp, XCast/XCast.conf.in, XCast/XCast.config, XCast/CMakeLists.txt | Module name, callsign, autostart, startup order, process mode | Plugin identity and activation |

Design notes:

- `XCast` aggregates `IXCast` and uses an inner `Notification` sink that implements both `RPC::IRemoteConnection::INotification` and `IXCast::INotification`.
- Initialize sequence: `AddRef` shell, register notification sink, `Root<IXCast>` (5000 ms, `XCastImplementation`), `QueryInterface<IConfiguration>` and `Configure`, `Register(notification)`, `JXCast::Register`.
- `XCastImplementation` keeps process-wide state (enabled flag, standby behavior, application cache, cached friendly name) in static variables, and a singleton instance pointer.
- Configure acquires PowerManager, creates the DIAL manager and first connect timer, then acquires System, AppManager and AppActions, and reads the friendly name. Configure with a null shell tears these down.
- Power events are queued and drained in order by one worker-pool job. A separate delay-monitor thread renews the deep-sleep delay reservation.
- `XCastManager` is a singleton and guards the gdial instance with a recursive mutex.

## External Interfaces

### JSON-RPC (callsign `org.rdk.Xcast`)

| Method | Parameters | Result |
| --- | --- | --- |
| getAdditionalDataUrl | applicationName (string) | additionalDataUrl (string), success (bool) |
| getEnabled | none | enabled (bool), success (bool) |
| getFriendlyName | none | friendlyname (string), success (bool) |
| getManufacturerName | none | manufacturer (string), success (bool) |
| getModelName | none | model (string), success (bool) |
| getProtocolVersion | none | version (string), success (bool) |
| getStandbyBehavior | none | standbybehavior (`active` or `inactive`), success (bool) |
| registerApplications | applications[]: name, appid, prefix, cors, query, payload (strings), allowStop (int) | success (bool) |
| unregisterApplications | applications[] (string names) | success (bool) |
| setApplicationState | applicationName, state, applicationId, error (strings; see state and error values) | success (bool) |
| setEnabled | enabled (bool) | success (bool) |
| setFriendlyName | friendlyname (string) | success (bool) |
| setManufacturerName | manufacturer (string) | success (bool) |
| setModelName | model (string) | success (bool) |
| setStandbyBehavior | standbybehavior (`active` or `inactive`) | success (bool) |

State values and their DIAL mapping: `running` is `running`, `stopped` is `stopped`, hidden or suspended is `suspended`. Error values: `none`, `forbidden`, `unavailable`, `invalid`, `internal`.

Notifications (all carry the application name; hide, resume, state and stop also carry the application ID):

| Event | Additional content |
| --- | --- |
| onApplicationLaunchRequest | launch parameter string |
| onApplicationLaunchRequestWithParam | payload, query and additional data URL strings |
| onApplicationStopRequest | application ID |
| onApplicationHideRequest | application ID |
| onApplicationResumeRequest | application ID |
| onApplicationStateRequest | application ID |

Examples:

```
curl -H 'content-type:text/plain;' --data-binary '{"jsonrpc":"2.0","id":1,"method":"org.rdk.Xcast.getEnabled"}' http://127.0.0.1:9998/jsonrpc
=> {"jsonrpc":"2.0","id":1,"result":{"enabled":true,"success":true}}

curl -H 'content-type:text/plain;' --data-binary '{"jsonrpc":"2.0","id":2,"method":"org.rdk.Xcast.setFriendlyName","params":{"friendlyname":"Living Room TV"}}' http://127.0.0.1:9998/jsonrpc

curl -H 'content-type:text/plain;' --data-binary '{"jsonrpc":"2.0","id":3,"method":"org.rdk.Xcast.getAdditionalDataUrl","params":{"applicationName":"YouTube"}}' http://127.0.0.1:9998/jsonrpc
```

The `getEnabled` response above follows `XCast.md`. For `getAdditionalDataUrl` on an unregistered application the call succeeds with an empty URL and `success` false (see the Additional data URL query requirement). `XCast.md` shows setter results as `true`; see Open Queries.

### COM-RPC
- Provided: `Exchange::IXCast` and its `INotification`, and `Exchange::IConfiguration`.
- Consumed: `Exchange::IPowerManager` (with `INetworkStandbyModeChangedNotification` and `IModePreChangeNotification`), `Exchange::INetworkManager`, `Exchange::ISystemServices`, `Exchange::IAppManager`, `Exchange::IAppActions`, `Exchange::IDeviceInfo`.

### Configuration

| Item | Source | Value |
| --- | --- | --- |
| callsign | XCast.conf.in, XCast.config | `org.rdk.Xcast` |
| precondition | same | `Platform` |
| autostart | `PLUGIN_XCAST_AUTOSTART` | default `false` |
| startuporder | `PLUGIN_XCAST_STARTUPORDER` | optional, default empty |
| root.mode | `PLUGIN_XCAST_MODE` | default `Local` |
| root.locator | `lib${PLUGIN_IMPLEMENTATION}.so` | `libWPEFrameworkXCastImplementation.so` |
| enabled by default | `XCAST_ENABLED_BY_DEFAULT` | off unless defined |
| active in standby by default | `XCAST_ENABLED_BY_DEFAULT_IN_STANDBY` | off unless defined |

### External inputs
- RFC: `Device.DeviceInfo.X_RDKCENTRAL-COM_RFC.Feature.XDial.Enable`, `.FriendlyNameEnable`, `.WolWakeEnable`, `.AppList`.
- Files: `/etc/device.properties` (`MODEL_NUM`, `MFG_NAME`), `/tmp/gpid.txt`, `/opt/www/authService/deviceid.dat`, `/opt/www/whitebox/wbdevice.dat`.

## Performance

| Item | Value | Where |
| --- | --- | --- |
| Wait for implementation process | 5000 ms | Initialize |
| First DIAL connect attempt | 5 s after startup, after a network change, or after leaving deep sleep | Locate-cast timer |
| DIAL connect retry | every 10 s until success | Locate-cast timer |
| PowerManager acquisition | up to 25 retries at 200 ms | Configure |
| Deep-sleep delay reservation | 5 s initial, renewed 1 s before expiry, +2 s per extension, 30 s total cap | Delay monitor |
| Event delivery | asynchronous on the Thunder worker pool | Notification delivery |
| Power events | handled one at a time in arrival order | Power event queue |

No latency, throughput, memory or CPU targets are defined, and no performance measurements are recorded in this repository.

## Security

Code-derived analysis. No dedicated security design document exists in the repository.

| Threat | Surface | Current mitigation | Gap |
| --- | --- | --- | --- |
| Unauthorized JSON-RPC calls to setters (enable, standby, names, registration) | Thunder JSON-RPC endpoint | Delegated to Thunder; the plugin adds no checks. The build defines `SECURITY_TOKEN_ENABLED=0` when the security utility library is not found. | No plugin-level authorization |
| Oversized or malformed application registration fields | `registerApplications` | Fields are copied into fixed buffers and truncated (see Application field limits) | Truncation is silent |
| Spoofed receiver UUID | `/tmp/gpid.txt` and device-id files | Value is sanitized (whitespace, braces, commas, slashes, quotes removed) and lower-cased | Files are read without ownership or permission checks |
| Tampered model or manufacturer defaults | `/etc/device.properties` | Read-only parse of two keys | No integrity check |
| Network-originated launch, stop, hide and power requests | gdial-server callbacks | Per-application CORS origin and `allowStop` flag are passed to gdial-server; remote wake can be turned off with the `WolWakeEnable` RFC | Enforcement lives in gdial-server, outside this repository |
| Remote power change | DIAL power request handled by `setPowerState` | Only `ON`, `STANDBY` and `TOGGLE` are acted on; others are ignored | No caller authentication in the plugin |
| Hung teardown delaying deep sleep | Power pre-change | Delay reservation is capped at 30 s | None |
| Use-after-free during shutdown | AppManager and power callbacks | Callbacks are unregistered and serialized with teardown by locks | None identified |

Security-relevant requirements already in this spec: Application field limits, Device identity for DIAL, RFC feature gating, Deep sleep delay reservation, Remote power state change.

The plugin stores no credentials. No security-specific tests were identified.

## Versioning & Compatibility

| Item | Value | Source |
| --- | --- | --- |
| Plugin version | 3.0.0 (`API_VERSION_NUMBER_MAJOR/MINOR/PATCH`, registered through Thunder `Metadata`) | XCast/XCast.cpp |
| Implementation service registration | 1.0 | XCast/XCastImplementation.cpp |
| Implementation version macros | 2.0.9 (defined in the implementation source) | XCast/XCastImplementation.cpp |
| Interface version documented | 1.0.0 (`IXCast`) | XCast.md |

- Scheme: three-part major.minor.patch for the plugin version; the changelog policy is in `XCast/CHANGELOG.md`.
- Compatibility surface: callsign `org.rdk.Xcast`, the `IXCast` method and notification set, and the state and error string values.
- Thunder R4 builds are supported through `USE_THUNDER_R4` (COM library instead of Protocols).
- Known deviations between the code and `XCast.md` are listed in the requirement "Known deviations from the generated API documentation".
- No backward-compatibility guarantee, deprecation policy or migration path is documented; see Open Queries.

## Conformance Testing & Validation

| Level | File | Test cases |
| --- | --- | --- |
| L1 | Tests/L1Tests/tests/test_XCast.cpp | GetInformation, RegisteredMethods, getsetFriendlyName, getsetStandbyBehavoir, getsetManufacturerName, getsetModelName, setApplicationState, getProtocolVersion, getAdditionalDataUrl, unRegisterAllApplications, onApplicationLaunchRequest, onApplicationStopRequest, onApplicationHideRequest, onApplicationResumeRequest, onApplicationStateRequest, updatePowerState, onPowerManagerEvents, onPowerModePreChangeDeepSleep, onNetworkManagerEvents |
| L1 (manager) | Tests/L1Tests/tests/test_XCast.cpp | getSerialNumberFromDeviceInfo_* (NullPluginService, DeviceInfoPluginNotAvailable, SerialNumberRetrievalFailed, EmptySerialNumber, Success), generateUUIDv5FromSerialNumber_* (EmptySerialNumber, ValidSerialNumber, Consistency, DifferentInputs, SpecialCharacters, LongSerialNumber), Integration_GetSerialAndGenerateUUID |

No L2 tests exist in this repository. How to run L1 and L2 tests is described in `Tests/README.md`. Each scenario in this spec is intended to be testable, and `openspec validate --specs --strict` checks the spec format.

Requirement to test traceability (indicative, based on test names; test bodies were not reviewed):

| Requirement | Tests |
| --- | --- |
| Plugin identity and activation | GetInformation, RegisteredMethods |
| Standby behavior | getsetStandbyBehavoir |
| Friendly name | getsetFriendlyName |
| Manufacturer and model names | getsetManufacturerName, getsetModelName |
| Protocol version query | getProtocolVersion |
| Additional data URL query | getAdditionalDataUrl |
| Application registration, Application unregistration | unRegisterAllApplications |
| Application state reporting from clients | setApplicationState |
| Launch, Resume, Stop, Hide, State request handling | onApplicationLaunchRequest, onApplicationResumeRequest, onApplicationStopRequest, onApplicationHideRequest, onApplicationStateRequest |
| Remote power state change | updatePowerState |
| Power pre-change client, Standby inactive follows power state, Network standby mode | onPowerManagerEvents |
| Cast service stopped for deep sleep or off, Deep sleep delay reservation | onPowerModePreChangeDeepSleep |
| Network-driven DIAL service connection, Reconnect on network changes | onNetworkManagerEvents |
| Device identity for DIAL | getSerialNumberFromDeviceInfo_*, generateUUIDv5FromSerialNumber_*, Integration_GetSerialAndGenerateUUID |
| Build-time defaults, Effective activation rule, Enable and disable the service, Friendly name follows the System plugin, Application field limits, Registrations replayed after DIAL restart, Application state synchronization from AppManager, RFC feature gating, Initialization failure reporting, Deactivation on implementation failure, Orderly shutdown, Notification delivery | No dedicated test identified (see Open Queries) |

No test run results are tracked in the repository, and none were produced for this spec.

## Covered Code
- XCast/XCast.h:
    - XCast::Notification::Notification
    - XCast::Notification::OnApplicationLaunchRequestWithParam
    - XCast::Notification::OnApplicationLaunchRequest
    - XCast::Notification::OnApplicationStopRequest
    - XCast::Notification::OnApplicationHideRequest
    - XCast::Notification::OnApplicationStateRequest
    - XCast::Notification::OnApplicationResumeRequest
    - XCast::Notification::Activated
    - XCast::Notification::Deactivated
- XCast/XCast.cpp:
    - XCast::XCast
    - XCast::~XCast
    - XCast::Initialize
    - XCast::Deinitialize
    - XCast::Information
    - XCast::Deactivated
- XCast/XCastImplementation.h:
    - XCastImplementation (IXCast and IConfiguration implementation)
    - XCastImplementation::Job::Job
    - XCastImplementation::Job::~Job
    - XCastImplementation::Job::Create
    - XCastImplementation::Job::Dispatch
    - XCastImplementation::PowerManagerNotification::OnPowerModePreChange
    - XCastImplementation::PowerManagerNotification::OnNetworkStandbyModeChanged
    - XCastImplementation::PowerManagerNotification::baseInterface
    - XCastImplementation::NetworkManagerNotification::onActiveInterfaceChange
    - XCastImplementation::NetworkManagerNotification::onIPAddressChange
    - XCastImplementation::SystemServicesNotification::OnFriendlyNameChanged
    - XCastImplementation::AppManagerNotification::OnAppLifecycleStateChanged
- XCast/XCastImplementation.cpp:
    - XCastImplementation::XCastImplementation
    - XCastImplementation::~XCastImplementation
    - XCastImplementation::Register
    - XCastImplementation::Unregister
    - XCastImplementation::Initialize
    - XCastImplementation::Deinitialize
    - XCastImplementation::Configure
    - XCastImplementation::onActiveInterfaceChange
    - XCastImplementation::onIPAddressChange
    - XCastImplementation::InitializeSystemServices
    - XCastImplementation::updateSystemFriendlyName
    - XCastImplementation::onFriendlyNameUpdateHandler
    - XCastImplementation::threadSystemFriendlyNameChangeEvent
    - XCastImplementation::InitializePowerManager
    - XCastImplementation::InitializeNetworkManager
    - XCastImplementation::registerPowerEventHandlers
    - XCastImplementation::unregisterPowerEventHandlers
    - XCastImplementation::registerNetworkEventHandlers
    - XCastImplementation::unregisterNetworkEventHandlers
    - XCastImplementation::registerSystemEventHandlers
    - XCastImplementation::unregisterSystemEventHandlers
    - XCastImplementation::InitializeAppManager
    - XCastImplementation::registerAppManagerEventHandlers
    - XCastImplementation::unregisterAppManagerEventHandlers
    - XCastImplementation::onAppLifecycleStateChanged
    - XCastImplementation::InitializeAppActions
    - XCastImplementation::notifyAppActions
    - XCastImplementation::checkPowerAndNetworkStandbyStates
    - XCastImplementation::enqueuePowerEvent
    - XCastImplementation::processPowerEvents
    - XCastImplementation::handlePowerModePreChange
    - XCastImplementation::onPowerModePreChange
    - XCastImplementation::requestPowerModeChangeDelay
    - XCastImplementation::startPowerDelayMonitor
    - XCastImplementation::stopPowerDelayMonitor
    - XCastImplementation::powerDelayMonitor
    - XCastImplementation::stopPowerEventProcessing
    - XCastImplementation::onXcastApplicationLaunchRequestWithParam
    - XCastImplementation::onXcastApplicationLaunchRequest
    - XCastImplementation::onXcastApplicationStopRequest
    - XCastImplementation::onXcastApplicationHideRequest
    - XCastImplementation::onXcastApplicationResumeRequest
    - XCastImplementation::onXcastApplicationStateRequest
    - XCastImplementation::onXcastUpdatePowerStateRequest
    - XCastImplementation::connectToGDialService
    - XCastImplementation::getInterfaceNameToType
    - XCastImplementation::getDefaultNameAndIPAddress
    - XCastImplementation::updateNWConnectivityStatus
    - XCastImplementation::onLocateCastTimer
    - XCastImplementation::enableCastService
    - XCastImplementation::startTimer
    - XCastImplementation::stopTimer
    - XCastImplementation::isTimerActive (no caller found; see Open Queries)
    - XCastImplementation::dispatchEvent
    - XCastImplementation::Dispatch
    - XCastImplementation::dumpDynamicAppCacheList
    - XCastImplementation::SetApplicationState
    - XCastImplementation::GetProtocolVersion
    - XCastImplementation::GetAdditionalDataURL
    - XCastImplementation::SetNetworkStandbyMode
    - XCastImplementation::SetManufacturerName
    - XCastImplementation::GetManufacturerName
    - XCastImplementation::SetModelName
    - XCastImplementation::GetModelName
    - XCastImplementation::SetEnabled
    - XCastImplementation::GetEnabled
    - XCastImplementation::SetStandbyBehavior
    - XCastImplementation::GetStandbyBehavior
    - XCastImplementation::SetFriendlyName
    - XCastImplementation::GetFriendlyName
    - XCastImplementation::deleteFromDynamicAppCache
    - XCastImplementation::updateDynamicAppCache
    - XCastImplementation::RegisterApplications
    - XCastImplementation::UnregisterApplications
    - XCastImplementation::setPowerState
- XCast/XCastManager.h:
    - XCastManager::XCastManager
    - XCastManager::setService
- XCast/XCastManager.cpp:
    - XCastManager::onApplicationLaunchRequestWithLaunchParam
    - XCastManager::onApplicationLaunchRequest
    - XCastManager::onApplicationStopRequest
    - XCastManager::onApplicationHideRequest
    - XCastManager::onApplicationResumeRequest
    - XCastManager::onApplicationStateRequest
    - XCastManager::updatePowerState
    - XCastManager::~XCastManager
    - XCastManager::initialize
    - XCastManager::deinitialize
    - XCastManager::shutdown
    - XCastManager::getReceiverID
    - XCastManager::getWiFiInterface (no caller found; see Open Queries)
    - XCastManager::getGDialInterfaceName (no caller found; see Open Queries)
    - XCastManager::envGetValue
    - XCastManager::applicationStateChanged
    - XCastManager::enableCastService
    - XCastManager::getProtocolVersion
    - XCastManager::setManufacturerName
    - XCastManager::getManufacturerName
    - XCastManager::setModelName
    - XCastManager::getModelName
    - XCastManager::registerApplications
    - XCastManager::setNetworkStandbyMode
    - XCastManager::getAdditionalDataUrl
    - XCastManager::getInstance
    - XCastManager::getSerialNumberFromDeviceInfo
    - XCastManager::generateUUIDv5FromSerialNumber
- XCast/XCastCommon.h:
    - DynamicAppConfig::DynamicAppConfig
    - DIAL_MAX_PAYLOAD
- XCast/XCastNotifier.h:
    - XCastNotifier (onXcastApplicationLaunchRequest, onXcastApplicationLaunchRequestWithParam, onXcastApplicationStopRequest, onXcastApplicationHideRequest, onXcastApplicationResumeRequest, onXcastApplicationStateRequest, onXcastUpdatePowerStateRequest)
- XCast/Module.h, XCast/Module.cpp:
    - Module definition (MODULE_NAME)
- XCast/XCast.conf.in:
    - plugin configuration (callsign, precondition, autostart, startup order, root object)
- XCast/XCast.config:
    - plugin configuration (callsign, precondition, autostart, startup order, root object)
- XCast/CMakeLists.txt:
    - PLUGIN_XCAST_AUTOSTART, PLUGIN_XCAST_STARTUPORDER, PLUGIN_XCAST_MODE
    - build targets for the plugin and implementation libraries
- Tests/L1Tests/tests/test_XCast.cpp:
    - XCastTest::GetInformation
    - XCastTest::RegisteredMethods
    - XCastTest::getsetFriendlyName
    - XCastTest::getsetStandbyBehavoir
    - XCastTest::getsetManufacturerName
    - XCastTest::getsetModelName
    - XCastTest::setApplicationState
    - XCastTest::getProtocolVersion
    - XCastTest::getAdditionalDataUrl
    - XCastTest::unRegisterAllApplications
    - XCastTest::onApplicationLaunchRequest
    - XCastTest::onApplicationStopRequest
    - XCastTest::onApplicationHideRequest
    - XCastTest::onApplicationResumeRequest
    - XCastTest::onApplicationStateRequest
    - XCastTest::updatePowerState
    - XCastTest::onPowerManagerEvents
    - XCastTest::onPowerModePreChangeDeepSleep
    - XCastTest::onNetworkManagerEvents
    - XCastManagerTest::getSerialNumberFromDeviceInfo_NullPluginService
    - XCastManagerTest::getSerialNumberFromDeviceInfo_DeviceInfoPluginNotAvailable
    - XCastManagerTest::getSerialNumberFromDeviceInfo_SerialNumberRetrievalFailed
    - XCastManagerTest::getSerialNumberFromDeviceInfo_EmptySerialNumber
    - XCastManagerTest::getSerialNumberFromDeviceInfo_Success
    - XCastManagerTest::generateUUIDv5FromSerialNumber_EmptySerialNumber
    - XCastManagerTest::generateUUIDv5FromSerialNumber_ValidSerialNumber
    - XCastManagerTest::generateUUIDv5FromSerialNumber_Consistency
    - XCastManagerTest::generateUUIDv5FromSerialNumber_DifferentInputs
    - XCastManagerTest::generateUUIDv5FromSerialNumber_SpecialCharacters
    - XCastManagerTest::generateUUIDv5FromSerialNumber_LongSerialNumber
    - XCastManagerTest::Integration_GetSerialAndGenerateUUID
- Tests/L1Tests/CMakeLists.txt:
    - L1 test build for the XCast plugin

---

## Open Queries
- Security: should the spec define access control or security-token requirements for the JSON-RPC methods and for DIAL-originated power requests? No security tests were identified.
- Unmapped application state: should `setApplicationState` reject values with no mapping instead of reporting success with an empty state?
- State string for hidden: `XCast.md` lists the state value `suspended`, while the code maps the interface value `HIDDEN` to the DIAL string `suspended`. Which JSON-RPC string is accepted?
- Notification parameter names: the `XCast.md` tables use `name` while its examples use `applicationName`. Which is generated?
- Callsign: the code uses `org.rdk.Xcast`, while `XCast.md` uses `org.rdk.XCast`. Which is intended?
- `getAdditionalDataUrl`: the code returns `ERROR_NONE` with `success` false for failures, while `XCast.md` shows `ERROR_GENERAL`. Which is intended?
- `unregisterApplications`: `XCast.md` mentions matching names or prefixes, while the code matches names only.
- `registerApplications` and similar methods: `XCast.md` shows `result: true` while the interface returns a `success` object.
- Plugin information text refers to persisting event data for monitoring applications, which does not match the plugin's purpose.
- Versions: the Thunder metadata (3.0.0), the implementation macros (2.0.9), the implementation registration (1.0) and `XCast.md` (1.0.0) disagree.
- Compatibility: no backward-compatibility guarantee, deprecation policy or migration path is documented for the JSON-RPC interface.
- Default friendly name: the implementation starts with an empty stored name but an internal cached default of "Living Room". Which is the observable default?
- When the `XDial.Enable` RFC parameter is not true, the DIAL service start step succeeds without starting the service. Is it intended that connection retries then stop?
- `getProtocolVersion` is shown as a number in `XCast.md` but is a string in the code.
- Unused code: `XCastManager::getGDialInterfaceName`, `XCastManager::getWiFiInterface` and `XCastImplementation::isTimerActive` have no caller in `XCast/`. Should they be removed?
- Consistency: `setEnabled`, `getEnabled`, `getStandbyBehavior` and `getFriendlyName` always report success, even when the plugin is not configured, whereas the manufacturer and model methods report `ERROR_GENERAL`. `setApplicationState` reports success even when the DIAL service is not running. Is this intended?
- Test gaps: no dedicated test was identified for the requirements listed as untested in Conformance Testing & Validation. Test names were the only evidence used.
- No L2 tests exist in this repository.
- Performance: no targets beyond the current timer constants are defined, and none are measured.
- `ARCHITECTURE.md` describes `XCastManager` as media session management, which does not match the gdial wrapper in the code.
- `XCast/README.md` lists methods (`getApiVersionNumber`, `getQuirks`) that the code does not provide.

## References
- Interface definition: https://github.com/rdkcentral/entservices-apis/tree/main/apis/XCast/IXCast.h
- Generated API documentation: `XCast.md` (outside this repository)
- Originating change: `openspec/changes/document-xcast-spec/` (proposal.md, design.md, specs/xcast/spec.md)
- Thunder: https://rdkcentral.github.io/Thunder/
- `XCast/README.md`, `XCast/CHANGELOG.md`, `ARCHITECTURE.md`, `Tests/README.md`

## Change History
- 2026-12-23 - openspec-explore - Initial spec generated from code, tests and API doc (change `document-xcast-spec`).
- 2026-12-23 - openspec-templater - Restructured to match spec template.
- 2026-12-23 - openspec-coverage - Added Covered Code for all `.cpp` methods, and expanded the architecture, interface, performance, security, versioning and conformance sections.
- 2026-12-23 - openspec-templater - Restructured to match spec template. Re-scanned the code: Covered Code now also lists header inline methods and each L1 test case.
