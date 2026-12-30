# OpenSpec Coverage Report: XCast

Date: 2026-12-23
Scope: `XCast/` plugin, spec `openspec/specs/xcast/spec.md`

## Total Score: 83.0 / 100 (previous run: 21.2)

| Category | Weight | Previous | Score |
| --- | --- | --- | --- |
| Code to Spec Coverage | 40 | 1.7 | 40.0 |
| Architecture HLA Specification | 10 | 4.0 | 9.5 |
| External Interface Specification | 10 | 5.5 | 8.5 |
| Security Specification | 10 | 0.5 | 7.0 |
| Versioning & Compatibility Specification | 10 | 0.5 | 6.0 |
| Conformance Testing Automation and Validation | 10 | 6.5 | 6.5 |
| Performance Specification | 10 | 2.5 | 5.5 |
| **Total** | **100** | **21.2** | **83.0** |

## Method and Assumptions

- Specs found: 1 (`openspec/specs/xcast/spec.md`), with Purpose, Overview, Description, Requirements (37 requirement blocks), Architecture / Design, External Interfaces, Performance, Security, Versioning & Compatibility, Conformance Testing & Validation, Covered Code, Open Queries, References and Change History.
- A "method" is a function or method definition in the `.cpp` files under `XCast/`: 109 in total. Inline methods in headers (about 32) and test code are excluded. The Covered Code section was cross-checked against the `.cpp` definitions by script: all 109 names are present.
- `// Spec:` comments: none found in `XCast/`. Coverage comes only from the `## Covered Code` section.
- Evidence outside the spec (`ARCHITECTURE.md`, `Tests/`) earns partial credit only where noted. `XCast.md` is outside the repository and is not scored.
- Scores for the non-coverage categories are judgments against the sub-criteria, not measured values.

## Code to Spec Coverage (40%): 40.0 / 40

| Sub-criterion | Weight | Score | Evidence |
| --- | --- | --- | --- |
| Reference Coverage | 20 | 20.0 | 109 of 109 methods listed in `## Covered Code` (100%); no `// Spec:` comments |
| Spec Existence | 10 | 10.0 | The one referenced spec exists in `openspec/specs/xcast/` |
| Spec Completeness | 5 | 5.0 | Overview, Description and Requirements all present |
| No Orphaned Code | 5 | 5.0 | 0 of 109 methods are orphaned |

### Methods per file

| File | Methods | Covered | Orphaned |
| --- | --- | --- | --- |
| XCast/XCast.cpp | 6 | 6 | 0 |
| XCast/XCastImplementation.cpp | 75 | 75 | 0 |
| XCast/XCastManager.cpp | 28 | 28 | 0 |
| XCast/Module.cpp | 0 | 0 | 0 |
| **Total** | **109** | **109** | **0** |

Three methods are mapped but have no caller in `XCast/`: `XCastImplementation::isTimerActive`, `XCastManager::getWiFiInterface` and `XCastManager::getGDialInterfaceName`. They are marked in Covered Code and raised in Open Queries.

## Architecture HLA Specification (10%): 9.5 / 10

| Sub-criterion | Weight | Score | Evidence |
| --- | --- | --- | --- |
| Presence of HLA spec | 3 | 3.0 | `Description > Architecture`, `Event flow` and `Architecture / Design` sections in the spec |
| Clarity of diagrams | 3 | 3.0 | Component diagram plus three flow diagrams (cast requests, power transitions, network changes) |
| Component/module mapping | 2 | 2.0 | Component table maps each component to files, responsibility and requirements |
| Traceability to code | 2 | 1.5 | Components map to files and requirements, and every method is in Covered Code, but methods are not grouped per component |

## External Interface Specification (10%): 8.5 / 10

| Sub-criterion | Weight | Score | Evidence |
| --- | --- | --- | --- |
| Presence of interface spec | 3 | 3.0 | `External Interfaces` section with JSON-RPC, COM-RPC, configuration and external inputs |
| Defined inputs/outputs | 3 | 2.5 | Parameter and result table for all 15 methods, state and error values, notification content. Notification parameter names and the hidden-state string remain unresolved (Open Queries). |
| Documentation completeness | 2 | 1.5 | Deviations from `XCast.md` are recorded, but several remain open questions |
| Validation/examples | 2 | 1.5 | Three request examples in the spec and L1 tests for most methods; response shapes for setters are unconfirmed |

## Security Specification (10%): 7.0 / 10

| Sub-criterion | Weight | Score | Evidence |
| --- | --- | --- | --- |
| Presence of security spec | 3 | 3.0 | `Security` section |
| Threat model/analysis | 3 | 2.5 | Code-derived threat table (surface, mitigation, gap) for 8 threats. It is not a formal threat model. |
| Security requirements | 2 | 1.5 | Security-relevant requirements are identified, but no requirement is framed as a security requirement and several gaps are only noted |
| Validation/testing | 2 | 0.0 | No security tests exist or were identified |

## Versioning & Compatibility Specification (10%): 6.0 / 10

| Sub-criterion | Weight | Score | Evidence |
| --- | --- | --- | --- |
| Presence of versioning spec | 3 | 3.0 | `Versioning & Compatibility` section with a version table |
| Versioning scheme defined | 3 | 2.0 | Three-part major.minor.patch plugin version is stated, but four version values disagree and the policy is only referenced to `XCast/CHANGELOG.md` |
| Backward/forward compatibility | 2 | 1.0 | Compatibility surface is listed; no guarantee is documented |
| Migration/upgrade path | 2 | 0.0 | None documented |

## Conformance Testing Automation and Validation (10%): 6.5 / 10

| Sub-criterion | Weight | Score | Evidence |
| --- | --- | --- | --- |
| Presence of conformance tests | 3 | 3.0 | `Tests/L1Tests/tests/test_XCast.cpp` has 31 test cases (19 `XCastTest`, 12 `XCastManagerTest`). No L2 tests. |
| Test coverage | 3 | 2.0 | The spec now has a requirement-to-test traceability table. 23 of 37 requirements map to tests, 12 have no dedicated test, and 2 are records of documentation deviations. Based on test names only. |
| Test documentation | 2 | 1.5 | `Tests/README.md` explains running L1/L2 tests, but generically and not for XCast |
| Validation results | 2 | 0.0 | No tracked results in the repo; tests were not run for this report |

## Performance Specification (10%): 5.5 / 10

| Sub-criterion | Weight | Score | Evidence |
| --- | --- | --- | --- |
| Presence of performance spec | 3 | 3.0 | `Performance` section with a timing table |
| Defined performance metrics | 3 | 2.0 | Timeouts, retry intervals and the delay cap are stated. No latency, throughput, memory or CPU targets. |
| Test coverage for performance | 2 | 0.5 | `onPowerModePreChangeDeepSleep` touches the delay path, but no test validates performance targets |
| Results & validation | 2 | 0.0 | None recorded |

## Orphaned Code (0 methods)

None. All 109 `.cpp` methods are listed in the `## Covered Code` section of `openspec/specs/xcast/spec.md`.

## Missing or Mismatched Specs

- No referenced spec is missing: the only referenced spec, `openspec/specs/xcast/spec.md`, exists and has all required sections.
- Open Queries in the spec record unresolved mismatches with `XCast.md` (callsign, `getAdditionalDataUrl` error code, `unregisterApplications` matching, setter result shape, hidden-state string, notification parameter names, versions).
- `XCastImplementation::isTimerActive`, `XCastManager::getWiFiInterface` and `XCastManager::getGDialInterfaceName` are mapped but have no caller in `XCast/`.

## Remaining Gaps (points still missing)

| Category | Missing | Gap |
| --- | --- | --- |
| Architecture HLA | 0.5 | Group the Covered Code methods under each component |
| External Interface | 1.5 | Confirm notification parameter names, the hidden-state string and setter result shape against `IXCast.h`; add response examples |
| Security | 3.0 | Add security-specific tests; turn the identified gaps into security requirements; decide on plugin-level access control |
| Versioning & Compatibility | 4.0 | Reconcile the 3.0.0 / 2.0.9 / 1.0 / 1.0.0 versions; state a compatibility guarantee and upgrade path |
| Conformance Testing | 3.5 | Add tests for the 12 requirements with no dedicated test; add L2 tests; track test results |
| Performance | 4.5 | Define latency or resource targets, add tests that check them, record results |

## Suggestions for Improvement

1. Resolve the Open Queries that affect the interface (notification parameter names, hidden-state string, setter result shape) by checking `IXCast.h`, then update External Interfaces.
2. Decide and document the compatibility policy for `org.rdk.Xcast` and align the four version values.
3. Add L1 tests for the untested requirements (build-time defaults, activation rule, `setEnabled`, System rename, field limits, registration replay, AppManager state sync, RFC gating, init/shutdown paths) and re-run the coverage check.
4. Add security-focused tests (oversized registration fields, malformed gpid file) and decide on authorization for DIAL-originated power requests.
5. Remove or document the three methods with no caller.
6. Correct `ARCHITECTURE.md`'s description of `XCastManager` and add the plugin/implementation/gdial split.
