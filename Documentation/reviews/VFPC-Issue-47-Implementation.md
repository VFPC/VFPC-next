# vFPC — Issue #47: Unknown engine type handling

**Document status:** Implementation record — agreed functional testing complete; clean committed build verified; ready for colleague review\
**Date:** 19 December 2026  
**Repository:** VFPC/VFPC-next  
**Issue:** [#47 — Investigate unknown engine types returned by EuroScope and their impact on flight plan validation](https://github.com/VFPC/VFPC-next/issues/47)  
**Branch:** `47-investigate-unknown-engine-types-returned-by-euroscope-and-their-impact-on-flight-plan-validation`  
**Starting commit:** `acdafdc3`  
**Companion document:** [Issue #47 test record](testing/VFPC-Issue-47-Test-Record.md)

This document describes the implementation through Step 6 (advisory grouping). It records the rationale, design, code changes, controller-facing behaviour and limitations. The test record remains the source of detailed acceptance evidence; this document is not a declaration that issue #47 is closed.

## 1. Background and objectives

A user reported incorrect validation results. Examination of the supplied vFPC log showed that every recorded flight plan had an engine type of `?`. Engine-dependent route and SID restrictions could consequently be evaluated using incomplete aircraft information.

EuroScope supplies engine type through `CFlightPlanData::GetEngineType()`. The SDK header declares these return values:

| Value | Meaning |
|---|---|
| `P` | Piston |
| `T` | Turboprop or turboshaft |
| `J` | Jet |
| `E` | Electric |
| `?` | Unknown |

The aircraft designator and engine type are separate data items. Knowing the filed designator does not guarantee that EuroScope can supply its engine classification.

The original log suggests a possible EuroScope aircraft-data configuration issue, such as a problem with the configured `ICAO_Aircraft.txt` file. The user subsequently experienced configuration difficulties while updating the plugin, and the original environment could not be reproduced. No other reports of the same problem were known during investigation. **The root cause therefore remains unconfirmed.** The SDK documents the return values, not every internal reason for an unsuccessful lookup.

The implementation has two independent objectives:

1. **Validation correctness:** Continue evaluating a flight plan when its engine type is unknown, without reporting a failure or a successful validation that depends on an unverified engine assumption.
2. **Configuration diagnostics:** Notify the controller when the observed pattern suggests a wider aircraft-data issue, rather than an isolated unknown aircraft.

Neither change requires modifying EuroScope, its aircraft data files or the server's route-constraint data.

## 2. Design decisions

| Approach | Decision and rationale |
|---|---|
| Treat `?` as a wildcard | Rejected. Applying or bypassing every engine-specific restriction indiscriminately can create false failures or false passes. |
| Assume the aircraft is a jet or infer engine type from its designator | Rejected. This introduces assumptions or a second aircraft-classification data source that could be incomplete or stale. |
| Return WRN for every unknown engine type without checking the plan | Rejected. This would hide genuine, engine-independent validation errors and generate unnecessary warnings for otherwise valid plans. |
| Evaluate all four documented possibilities and consolidate | Selected. Reuses the existing validator, preserves genuine errors and exposes uncertainty only when it affects the result. |
| Warn for every unknown aircraft at session level | Rejected. Individual unknown designators are not sufficient evidence of a general configuration issue. |
| Sample distinct designators and warn once per connected session | Selected. Multiple unknown aircraft types and no known type provide a stronger indication of a possible systemic problem. |

The four evaluations are hypothetical. They do not classify the actual aircraft or change its filed aircraft designator.

## 3. Flight-plan validation architecture

### 3.1 Entry point and evaluation

`BuildFlightPlanRow_()` obtains the filed aircraft designator using `GetAircraftFPType()` and the engine type using `GetEngineType()`. The returned engine type is retained in the tracked flight-plan row and its fingerprint.

The original validator was split into an orchestration function and a single-engine validation function:

- `ValidateFlightPlan_()` retains the existing scope, IFR, airport-data and runway-availability checks. It obtains the immutable airport snapshot once.
- `ValidateFlightPlanForEngineType_()` runs the existing detailed validation pipeline using the supplied flight-plan row and the same snapshot.
- `EvaluateUnknownEngineTypes_()` copies the original row and evaluates it sequentially as P, T, J and E. Each pass starts with an independent copy of the initial result.
- `ConsolidateEngineTypeEvaluations_()` produces one final `ValidationResult` for the original flight plan.

Known engine types continue to use the original single-pass validation behaviour. Only the documented unknown value `?` invokes the four-pass path.

### 3.2 Validation flow

```mermaid
flowchart TD
    A["Original EuroScope flight plan row"] --> B["ValidateFlightPlan_"]
    B --> C{"In validation scope and IFR?"}
    C -->|No| D["Existing OFF or VFR result"]
    C -->|Yes| F{"Airport snapshot and runway available?"}
    F -->|No| G["Existing PDG result"]
    F -->|Yes| H{"Engine type is unknown?"}
    H -->|No| I["Validate once with actual engine type"]
    H -->|Yes| J["Copy row and reuse immutable airport snapshot"]
    J --> K["Evaluate P, T, J, E sequentially"]
    K --> L["Consolidate four independent results"]
    D --> M["One final validation result"]
    G --> M
    I --> M
    L --> M
    M --> N["Existing cache, tag and console output"]
```

The normal restriction matcher, `RestrictionTypeSelectorMatches_()`, is unchanged. It continues to match either the filed aircraft designator or the relevant engine selector. Aircraft-designator-specific restrictions therefore apply even when engine type is unavailable.

Only hypothetical row copies are changed. The actual tracked row, flight-plan fingerprint, aircraft type and EuroScope flight plan retain their original values. No additional airport data retrieval or separate aircraft database is required.

## 4. Consolidating the four results

The final result is based on whether validation succeeds or fails across the four possible engine types, not simply on the most permissive or most restrictive mnemonic.

| Hypothetical outcomes | Final tag | Internal status | Interpretation |
|---|---|---|---|
| All pass without warnings | OK! | Passed | Valid regardless of engine type. |
| All pass, but an engine-dependent advisory applies | WRN | Passed | Valid under the evaluated assumptions; controller should consider the conditional advice. |
| Some pass and some fail | WRN | Inconclusive | Actual engine type must be established to determine validity. |
| All fail with a confirmed common failure | Existing applicable failure mnemonic, e.g. RTE or OER | Failed | The common error is independent of engine type. |
| All fail, but no common specific failure code can be established | INV | Failed | No evaluated engine type succeeds; a specific failure cannot safely be asserted. |
| Any evaluation is pending | PDG | Pending | No conclusive verdict is published. |

If all complete results are identical, the implementation returns the existing result without adding a special unknown-engine warning. This includes identical existing advisory behaviour. The table describes the principal controller-facing outcomes rather than overriding that existing behaviour.

### 4.1 Consolidation flow

```mermaid
flowchart TD
    A["Four hypothetical results"] --> B{"All complete results identical?"}
    B -->|Yes| C["Return common result unchanged"]
    B -->|No| D{"Any evaluation pending?"}
    D -->|Yes| E["PDG — Pending"]
    D -->|No| F{"All evaluations passed?"}
    F -->|Yes| G{"Any conditional advisory?"}
    G -->|No| H["OK! — Passed"]
    G -->|Yes| I["WRN — Passed; label conditional advice"]
    F -->|No| J{"All evaluations failed?"}
    J -->|No| K["WRN — Inconclusive"]
    J -->|Yes| L{"Common failing check confirmed?"}
    L -->|No| N["INV — Failed"]
    L -->|Yes| M{"Specific failure tag supported?"}
    M -->|Yes| O["Retain common specific failure"]
    M -->|No| N
```

### 4.2 Full and summary messages

The consolidation also evaluates individual validation fields rather than merely choosing a final tag.

- Identical, non-problematic field details are retained.
- Checks confirmed as passing across all engine types can be reported as passed.
- A common failure is preserved when all evaluations fail and that check is confirmed to fail in every evaluation. If details differ, a generic common-failure explanation is used.
- Where the results differ or a common outcome cannot be established, the full output explains that no common result has been confirmed. A check not reached due to an earlier failure is not treated as passed or as a demonstrated independent failure.
- Advisories from successful evaluations identify the engine assumptions under which they apply. Identical displayed details are grouped as described below.
- Route alternatives from a single hypothetical result are not presented as unconditional instructions. Identical, confirmed failure details can still be retained.

`ValidationStatus::Inconclusive` distinguishes uncertainty from a successful or failed validation. `TagMnemonicFromResult_()` maps this status to the existing warning-colour WRN tag; `OutputValidationResultToConsole_()` reports the warning and its full status.

### 4.2.1 Shared advisory grouping (Step 6)

The identical-complete-result shortcut already returns the common advisory once when all validation fields match. It remains unchanged. However, where complete results differ, the earlier text assembly repeated an identical advisory separately under every applicable engine type.

In `ConsolidateEngineTypeEvaluations_()`, the Step 6 change collects exact non-empty `SummaryDetail_` strings from the warning and restriction fields of successful, warning-bearing evaluations. Each local `AdvisoryGroup` stores the detail and a string of distinct applicable engine-type codes in evaluation order. A vector preserves first occurrence order; an exact detail comparison finds an existing group rather than appending a duplicate. The final formatting pass emits each distinct detail once.

| Applicable types | Example label |
|---|---|
| J | If engine type is J: … |
| P and T | If engine type is P or T: … |
| P, T and E | If engine type is P, T or E: … |
| All four | Applies to all engine types: … |

Different details are preserved rather than merged; repeated details within a single engine are deduplicated. Only successful evaluations contribute to this advice, as before. This is exact displayed-detail grouping, not semantic text matching or separation of multiple advisories within a combined detail field. The generic all-pass warning preamble remains unchanged. This change affects presentation only; no validation decision, field-consolidation rule, failure priority, known-engine path, configuration or server data schema changes. It adds no validation passes or network requests.

### INV — Invalid Flight Plan

The original Step 3 generic failure used ERR. Review identified ambiguity with the existing plugin-error tag. Step 5 introduces a new three-character result, INV, for a *confirmed invalid* flight plan when all hypothetical engine types fail but no common specific failure code can be established. It uses the configured failure colour (red) and the existing `ValidationStatus::Failed`, not a new status.

- `ConsolidateEngineTypeEvaluations_()` preserves a common specific check failure when one is confirmed; otherwise it assigns INV in the all-failed generic path. It records the four outcomes in the explanatory message.
- `TagMnemonicFromResult_()` preserves explicit INV for failed results, including when the mnemonic is recalculated before caching/logging. `ApplyTagDisplayFromResult_()` uses the existing red tag colour.
- `SummaryHeadingFromMnemonic_()` maps INV to “INV - Invalid Flight Plan”; `OutputValidationResultToConsole_()` displays the consolidated failure explanation in SUMMARY, and FULL retains the field results, explanation and Failed status.
- The default ERR argument of `SetFailed_()` is removed, requiring callers to explicitly provide a mnemonic (or an empty string for recalculation). Current calls supply the argument.
- Existing invalid-version and exception handling in `OnGetTagItem()`, empty-result ERR fallback and internal field-level error indicators are not globally replaced. ERR remains distinct from successful completion of validation with an invalid flight plan. No additional validation pass, new cache format or network retrieval is introduced.

**Important:** WRN does not necessarily mean that validation passed. The full result distinguishes a passed flight plan with advice from an inconclusive flight plan.

### 4.3 Worked example — EGPH TLA/N864

A flight plan using TLA6C and the initial route `TLA N864 DCS AKOMU VAMEB NUGRA` was evaluated with an unknown engine type at FL310 and FL320. The test data contains an engine-dependent restriction affecting jets, with an allowed time window reported as 23:01–05:59 local.

| Filed EOBT | RFL | P | T | J | E | Consolidated tag | Status |
|---|---|---|---|---|---|---|---|
| 0100 | FL310 | OK! | OK! | WRN | OK! | WRN | Passed |
| 1200 | FL310 | OK! | OK! | RST | OK! | WRN | Inconclusive |
| 1200 | FL320 | OER | OER | RST | OER | INV | Failed |
| 0100 | FL320 | OER | OER | OER | OER | OER | Failed |

At 0100, validation succeeds regardless of engine type, but the jet assumption carries time-related advice. The controller receives that advice conditionally.

At 1200, the jet assumption fails while the other assumptions pass. Returning RST unconditionally would assert an engine-dependent failure without knowing the actual engine type. Returning OK! would be equally unjustified.

The warning produced in the second case is:

> Engine type unknown. Cannot confirm flight plan validity (P=OK!, T=OK!, J=RST, E=OK!). Confirm the actual engine type.

At FL320 and 1200, the other three assumptions fail the odd/even rule, while the jet assumption fails the restriction check. The now-confirmed invalid result is:

> Engine type unknown. Flight plan invalid for all possible engine types; no common specific failure code could be established (P=OER, T=OER, J=RST, E=OER).

Amending the EOBT to 0100 at FL320 establishes a common OER failure. Correcting the RFL to FL310 restores a confirmed pass with the jet advisory. When EuroScope returns actual J at 1200 and FL320, the normal single-pass validator reports RST, not INV.

A separate GOSAM scenario confirmed that an engine-independent route or odd/even-level error still produces the appropriate failure tag, rather than being hidden by the unknown engine type. A valid GOSAM FL240 flight with unknown type returns an unconditional OK!.

## 5. Session-wide aircraft-data diagnostic

### 5.1 Scope and trigger

The configuration warning is deliberately separate from flight-plan validation.

The detector samples original flight-plan rows entering `ProcessTrackedFlightPlan_()` during a connected EuroScope session. It counts distinct, usable aircraft designators for which the actual engine type is `?`.

The default sample threshold is five. Repeated callbacks and multiple callsigns sharing the same designator count only once. Designators are trimmed and converted to uppercase; blank values, ZZZZ and values outside the accepted two-to-four-character alphanumeric format are excluded. This is a format filter, not a verification against the ICAO catalogue.

If a known engine type (P, T, J or E) is seen before the notification is emitted, the detector clears its unknown sample and suppresses the configuration warning for the rest of that session.

### 5.2 Diagnostic flow

```mermaid
flowchart TD
    A["Connected session: original flight-plan observation"] --> B{"Enabled, nonblank callsign and not already suppressed or warned?"}
    B -->|No| Z["No diagnostic action"]
    B -->|Yes| C{"Actual engine type known?"}
    C -->|Yes| D["Record known type; clear sample; suppress session warning"]
    C -->|No| E{"Type is unknown and aircraft designator usable?"}
    E -->|No| Z
    E -->|Yes| F["Normalise designator and insert in distinct sample"]
    G["Connected OnTimer coordinator"] --> H{"Enabled, no known type, not warned and threshold reached?"}
    H -->|No| Z
    H -->|Yes| I["Capture sample count; mark warned; clear sample"]
    I --> J["Release mutex"]
    J --> K["WARN log and urgent EuroScope console message"]
    L["Disconnect: ResetTrackedFlightPlans_"] --> M["Clear diagnostic state for next session"]
```

### 5.3 State and synchronisation

`EngineTypeDiagnosticState` maintains three pieces of session state:

| Member | Responsibility |
|---|---|
| `known_type_seen` | Records evidence that EuroScope has returned a known type. |
| `warning_emitted` | Prevents duplicate warnings during the session. |
| `unknown_aircraft_types` | Set of distinct eligible aircraft designators observed with unknown engine type. |

`Observe()` updates the state under the existing tracked-flight-plan mutex. Hypothetical engine evaluations never enter the detector.

`MaybeWarnUnknownEngineTypes_()`, invoked by the existing connected `OnTimer()` coordinator, obtains the sample count using `TakeWarningCount()` while holding the mutex. The warning is marked as emitted before the lock is released. Logging and controller notification take place after the lock is released, rather than inside a tag callback.

`ResetTrackedFlightPlans_()` resets the diagnostic on disconnect. Airport-scope changes, validation failures, revalidation and flight-plan cache pruning do not reset it. Observations are shared across airports rather than maintained independently for each origin.

### 5.4 Controller notification

The detector logs at WARN level and sends an urgent EuroScope console message. With the default threshold and exactly five eligible designators observed, the message is:

> EuroScope has returned an unknown engine type for all 5 distinct aircraft designators sampled. This may indicate an aircraft data configuration issue. Please check that ICAO_Aircraft.txt is correctly configured.

The actual distinct count at notification time is reported; it can exceed the configured threshold if additional observations arrive before the timer runs. The warning is indicative, not proof of a misconfigured file. It does not change any individual flight-plan result.

## 6. Configuration

The threshold is configurable in `vfpc_config.json`:

```json
{
  "diagnostics": {
    "unknown_engine_type_warning_threshold": 5
  }
}
```

This is a configuration fragment to merge into the existing root object, not a replacement for the other settings.

| Setting | Behaviour |
|---|---|
| 5 | Default; warn after at least five eligible distinct unknown designators. |
| Positive integer | Use the specified distinct-designator threshold. |
| 0 | Disable the session-wide warning only; unknown-engine validation remains active. |
| Section or key absent | Use the default of five without a new parameter warning. |
| Invalid explicit setting | Use the default of five and issue a non-fatal configuration warning. |

Negative values, incorrect JSON types and integers outside the supported range are invalid. An explicitly malformed diagnostics section is also handled using defaults and a configuration warning.

New default configuration files contain this option. A valid existing configuration lacking the new setting continues to work; defaults are applied in memory without rewriting that file. The existing treatment of otherwise malformed configurations is unchanged.

The effective threshold is included in the startup configuration log. Restart EuroScope after changing the parameter.

### 6.1 Compatibility with existing installations (review confirmation)

Issue #49 concerns the wider upgrade/versioning strategy for existing configuration files. The issue #47 diagnostic setting does not require that migration to be implemented first. The loader recognises the diagnostics section and the threshold member in their respective key lists; absence of either is treated as optional, not as an invalid explicit setting. The default is supplied by the getter without persisting a new member to an existing valid file.

On 19 December a valid installed configuration with the diagnostics section removed was accepted with effective threshold 5 and `.vfpc config` reporting no warnings. Its SHA-256 hash was identical before startup and after shutdown, and parsing afterwards confirmed that the section was still absent. The original configuration was restored and its hash verified. This confirms backward compatibility without rewriting the user's valid file; the wider on-disk configuration migration remains a separate concern. No additional code change was necessary.

## 7. Changes by implementation step

| Step | Purpose |
|---|---|
| 1 | Extract single-engine validation while preserving existing gates and results. |
| 2 | Introduce four hypothetical evaluations and diagnostic logging to verify their behaviour. |
| 3 | Publish one consolidated result; introduce inconclusive status and conditional advice. Remove the temporary additional unknown-type diagnostic pass. |
| 4a | Add the configurable session-warning threshold, defaults and configuration validation. |
| 4b | Introduce session sampling, deduplication, suppression, notification and session reset. |
| 5 | Replace the generic all-engine-types-failed ERR outcome with INV, retaining common specific failures and existing plugin-error semantics. |
| 6 | Group identical advisory detail text by applicable engine type in the non-identical-result consolidation path. |

### Source responsibilities

| Source file | Changes |
|---|---|
| `src/analyzeFP.cpp` | Validation orchestration, hypothetical evaluation, consolidation, tag/console handling (including INV colour, mnemonic and explanation), exact-text advisory grouping, session observation and notification. |
| `src/analyzeFP.hpp` | Validation helper declarations, `EngineTypeEvaluation`, inconclusive status, diagnostic state and associated members; remove the default ERR argument of `SetFailed_()`. |
| `src/PluginConfig.h` | Runtime threshold with default value 5. |
| `src/PluginConfig.cpp` | Load the effective threshold and include it in startup configuration logging. |
| `src/JsonConfigLoader.h` | Configuration getter, validation, default handling and generation of new default files. The loader is header-only. |

The EuroScope SDK header, aircraft classification data and server constraint schema do not require changes.

## 8. Logging, caching and performance

- Existing first-seen and changed-flight-plan logs retain the actual engine type, including `type='?'`.
- Each hypothetical result is recorded at DEBUG level with callsign, assumed engine type, result mnemonic and status. Only the consolidated result is published through the normal result path; the four assumptions are not four separate completed flight-plan validations.
- Known engine types still require one detailed validation pass. An eligible unknown type requires four sequential detailed passes against one shared immutable snapshot.
- The engine type is included in the existing fingerprint. A change from unknown to known can therefore trigger a fresh, normal single-engine validation; a change to route, EOBT or other relevant fields continues to trigger revalidation as before.
- Existing fingerprint-based caching and snapshot-triggered revalidation remain in use. The change does not introduce additional network calls.
- The session detector uses a distinct-designator set, cleared when a known type is observed, when the warning is consumed or when the session resets.

The four-pass approach increases validation work for unknown engine types. No benchmark of the final production build is recorded here; performance in a session with many unknown aircraft remains an item for final review.

## 9. Limitations and operational interpretation

1. The validator cannot identify the actual engine type when EuroScope returns unknown. A successful consolidated result means the flight plan passes under each documented possibility, not that the aircraft classification was recovered.
2. The existing validator may terminate an evaluation at an earlier error. Consolidation does not infer a downstream failure from a check that was not reached.
3. The diagnostic observes only flight plans presented to the plugin; it is not an exhaustive scan of the EuroScope aircraft database or every network flight plan.
4. A known type returned earlier in a session prevents a later systemic warning in that session. This is an intentional conservative trade-off, not continuous monitoring for degradation.
5. The session warning is emitted at most once. A later known-type observation does not withdraw a previously issued warning or generate a recovery notification.
6. An isolated unknown or a collection of duplicate aircraft designators may not trigger the systemic warning. Individual flight-plan validation still accounts for unknown engine type.
7. The original reported configuration fault remains a hypothesis. The warning should guide investigation, not assign blame to EuroScope or the user.

## 10. Verification and release readiness

Testing is maintained separately in the [Issue #47 test record](testing/VFPC-Issue-47-Test-Record.md).

As of 19 December 2026:

- Known-engine regression tests and the main unknown-engine validation scenarios have passed in Sweatbox, including the TLA/N864 examples, confirmed GOSAM failures and recovery following flight-plan corrections.
- Isolated consolidation tests and the configuration parameter tests have passed.
- The isolated session-detector test groups have passed. Controlled EGPH Sweatbox sessions on 19 December verified no warning for five aircraft with four distinct designators; one warning for five distinct types; one fresh warning after disconnect/reconnect with six distinct types (no repeated warning, console and WARN log confirmed); a threshold of three producing the actual sampled count of four; a disabled threshold producing no warning while retaining four-pass validation; and no warning with one known J observed first plus five distinct unknown designators. Code review and host tests support the all-unknown diagnostic design without further production changes. Multi-airport host coverage remains outstanding; a sixth type arriving after the warning was covered in the isolated detector test, while continued host polling was verified.
- The existing-file compatibility review passed: the optional diagnostics section was absent, effective threshold was five, configuration warnings were none, and SHA-256 confirmed the file was unchanged. Issue #49's wider migration is independent.
- Step 5 targeted INV tests passed in Sweatbox on 19 December: INV with OER/OER/RST/OER, common OER precedence, confirmed advisory pass, inconclusive result, unconditional OK!, and the known-J OK!/LVL/RST/WRN regression. INV colour, SUMMARY, FULL and final INFO log status were verified. The test build was Release v4.1.2 on local baseline `94a026ab` with uncommitted changes; J-only log evidence confirms the normal path after removing the test override. The reviewed INV change and removal of the temporary override were committed locally as `eefdf02a`. The later diagnostic host tests used this commit on a temporary test branch with simulated engine types; the developer confirmed the override was removed, the development branch restored and normal DLL rebuilt. Final committed review build identification is recorded below.
- The original issue #47 report was replayed at EGCC on 19 December using the 13 original flight plans (eight distinct aircraft designators). The clean Release build at `eefdf02a` returned J for all 13; the separate forced-unknown test build at the same baseline matched all logged flight-plan inputs except engine type. Exactly 48 hypothetical evaluations were performed for the 12 eligible plans, with every hypothetical J result and status matching the clean reference. Consolidation returned six OK!, one WRN/Passed, four WRN/Inconclusive, one INV/Failed and one PDG/Pending (no assigned runway). Both tests used current server data; the historical constraint/sector data and unlogged fields are not guaranteed identical.
- A real example of INV from the report is VIR94JW (A333, EGCC–LEAL, SANBA1R, FL410): P/T/E fail RST and the true-jet reference fails LVL. The consolidated result is INV/Failed with the four outcomes, displayed in red. BAW7892 and SHT3R are true-jet RST failures but become WRN/Inconclusive when their unknown-engine alternatives pass; BAW6AW (J advisory pass) and EZY567 (J unconditional pass) are also inconclusive because P/T/E fail. DLH121 retains the existing WRN/Passed with all four passing with advisories; both console views confirmed the original identical-complete-result shortcut, and Step 6 separately tested grouped advice when complete results differ.
- The replay confirmed the detector independently of scope activation: a single WARN log entry and console warning reported eight distinct designators with threshold five before EGCC was selected; the normal J run produced no such warning. The EGCC snapshot subsequently triggered 13 revalidations with zero errors. The replay verifies the implemented handling rather than identifying the original EuroScope fault.
- Step 6 grouping passed ten isolated C++20 assertions. Both controller-facing console views were verified separately with targeted simulator-only inputs: BAW7892 retained WRN/Inconclusive while one explicitly labelled test advisory was shared by P/T/E successful assumptions (J remained RST); DLH121 retained WRN/Passed and displayed the same real airway advisory once as applying to all four engine types when one hypothetical route detail was intentionally changed. The test build at `eefdf02a` with `dirty=true` reproduced all 13 earlier consolidated tags/statuses, including VIR94JW INV, while emitting one eight-designator diagnostic. All 48 hypothetical evaluations were logged; BAW7892's three intentionally injected advice passes were the only changed hypothetical mnemonics.
- Both temporary test modifications were removed and the production diff reviewed (only `src/analyzeFP.cpp` grouping change, no whitespace errors, no temporary marker). The final normal Release DLL at 18:38:14 UTC (`eefdf02a`, `dirty=true` because Step 6 was uncommitted) reproduced all 13 actual-J input records and every final logged validation field of Test A. Zero hypothetical evaluations, systemic warnings or error/critical messages were recorded. All five colleague review observations have been addressed and tested.
- The production grouping change was committed as `ed7e2f27`, and the implementation/test record checkpoint as `754eafb4`. After an initial startup reported stale build identification, a full Release | Win32 rebuild and redeployment produced the clean startup log `vfpc-20261219185515.log` at 18:55:15 UTC: version 4.1.2, DLL 4.1.2.0, Git `754eafb4f3dec220ec7e3725bc24e95ea730ee1c`, `dirty=false`. Version checking succeeded and shutdown was orderly. This is startup verification of the committed build; the 13-flight functional regression was completed earlier with the identical reviewed code before the grouping change was committed.

### 10.1 Handover and follow-up disposition

The developer agreed to conclude functional testing after the five review observations and final normal-engine regression passed. Additional coverage is documented in the test record (Section 11.3) as non-blocking for colleague review: multi-airport/en-route detector host coverage, same-session unknown-to-known transition, targeted hypothetical route-alternative checks, remaining INV edge cases and deliberately injected internal errors, Log Analyser compatibility and performance. The outstanding coverage is not claimed to have been tested. User-facing validation and troubleshooting documentation, changelog and release notes should be reviewed before public release. The original cause of EuroScope returning unknown is still unconfirmed.

**Review readiness:** all five observations addressed; targeted functional tests complete, both temporary test modifications removed, final known-engine regression passed and clean committed build verified. This is ready for colleague review following final documentation commit and branch push, not approval for public release.

Before merging or releasing, review the documented follow-up coverage and update user-facing validation-result and troubleshooting guidance and the changelog as appropriate.

The implementation record and the test record should accompany the pull request for issue #47. This document explains *how and why* the code works; the test record establishes *what has been verified*.

## 11. References

- EuroScope SDK: `src/EuroScopePlugIn.h` and `lib/EuroScopePlugIn.h`, `GetEngineType()`, lines 856–868 at the investigated baseline.
- Issue #47 implementation patches: Steps 1, 2, 3, 4a, 4b, 5 (INV) and 6 (advisory grouping).
- [GitHub issue #47](https://github.com/VFPC/VFPC-next/issues/47).
- [VFPC-Issue-47-Test-Record.md](testing/VFPC-Issue-47-Test-Record.md).
