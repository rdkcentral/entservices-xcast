# Proposal

## Why

The XCast plugin has no OpenSpec capability. Its behavior lives only in code, an out-of-date README, and a generated API doc that disagrees with the code in places. A single baseline spec lets future changes be expressed as deltas against what the plugin does today.

## What Changes

- Add a baseline spec that describes XCast as implemented, not as documented. Where the code and `XCast.md` disagree, the spec follows the code and records the deviation.
- No code, API, or configuration changes.

## Capabilities

### New Capabilities
- `xcast`: Thunder plugin `org.rdk.Xcast` exposing `Exchange::IXCast`. It covers plugin lifecycle and configuration, the JSON-RPC methods and notifications, application registration and caching, cast request routing to AppManager and AppActions, power and standby behavior including the deep-sleep delay protocol, network-driven DIAL (gdial) service connectivity, and device identity.

### Modified Capabilities

## Impact

- Affected code: none; the spec describes `XCast/` (XCast.cpp, XCastImplementation.cpp, XCastManager.cpp, XCast.conf.in).
- Dependencies described, not changed: PowerManager, NetworkManager, System, AppManager, AppActions, DeviceInfo plugins, the gdial-server library, RFC parameters, `/etc/device.properties`.
- Known code/doc deviations are captured so later changes can resolve them deliberately.
