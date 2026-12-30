# Spec Delta

## Purpose

Defines the observable behavior of the XCast Thunder plugin (`org.rdk.Xcast`), which makes the device a DIAL/cast receiver: it registers castable applications, relays cast launch/stop/hide/resume/state requests to the platform, and reports application state back to casting clients.

## ADDED Requirements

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
