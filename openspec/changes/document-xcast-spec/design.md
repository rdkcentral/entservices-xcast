# Design

## Context

This change adds documentation only (see proposal.md). The spec is reverse-engineered from `XCast/` and the L1 tests, so the main decisions concern how to describe existing behavior.

```
Client --JSON-RPC--> XCast (plugin shell, in Thunder)
                        | COM-RPC
                        v
                  XCastImplementation (out of process)
                    |        |         |          |          |
                    v        v         v          v          v
              PowerMgr  NetworkMgr   System    AppManager  AppActions
                    ^
                    |
              XCastManager --> gdial-server (DIAL/SSDP)
                    ^
                    +-- RFC, /etc/device.properties, gpid/device-id files, DeviceInfo
```

## Goals / Non-Goals

**Goals:**
- One `xcast` capability that a reviewer can test scenario by scenario.
- Record code/doc deviations explicitly.

**Non-Goals:**
- Changing code, `XCast.md`, or the README.
- Specifying the gdial-server library, the Thunder interface definitions, or the L1 test layout.

## Decisions

- **Single capability `xcast`.** The user asked for one plugin spec, and all behavior shares state (enablement, standby, power, cache). Alternative: split into api, power, network. Rejected for now, because the activation rule couples them.
- **Code is the source of truth.** Chosen with the user. Where `XCast.md` differs, the spec follows the code and a closing requirement lists the deviations. Alternative: follow the doc and mark gaps; rejected because it would assert behavior the plugin does not have.
- **Behavior, not class names.** Requirements name Thunder plugins, RFC keys, files, and constants that are externally observable (callsign, `/tmp/gpid.txt`, 5 s / 10 s timers, 30 s cap) but not internal classes or locks.
- **Quirks kept as requirements.** Unmapped application state returning success is captured as a "known deviation" so that fixing it later is a MODIFIED delta, not silent drift.
- **Sync, not archive.** The change is synced to `openspec/specs/xcast/spec.md` so the baseline exists; archiving is left to the user.

## Risks / Trade-offs

- [Spec locks in bugs] -> Quirks are labelled "known deviation" and use MAY for the future fix.
- [Spec drifts from code] -> Future behavior changes should be written as deltas against `xcast`.
- [Timing values are build constants] -> They are stated as current values; changing them requires a MODIFIED delta.
- [Pre-change power handling is intricate] -> Only observable guarantees are specified (shutdown before acknowledge, 5 s reservation, 2 s extensions, 30 s cap).

## Open Questions

- Should the Thunder metadata version (3.0.0), the implementation's version macros (2.0.9), and the `XCast.md` version (1.0.0) be reconciled? Not needed for the spec.
