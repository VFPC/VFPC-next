# Issue #47 – Unknown engine types: test record

**Issue:** [#47 – Investigate unknown engine types returned by EuroScope and their impact on flight plan validation](https://github.com/VFPC/VFPC-next/issues/47)  
**Branch:** `47-investigate-unknown-engine-types-returned-by-euroscope-and-their-impact-on-flight-plan-validation`  
**Baseline:** `acdafdc3` – Use installed vFPC version in HTTP User-Agent (#48)  
**Test dates:** 18–19 December 2026 (UTC)\
**Overall status:** In progress; targeted INV acceptance and known-type regression passed; not yet ready for release.\
**INV test baseline:** `94a026ab` – Add unknown engine type session diagnostics and test record (local commit; INV changes tested in the working tree).

## 1. Purpose and scope

EuroScope's `GetEngineType()` returned `?` for every flight plan in one reported log. A EuroScope configuration problem is suspected but has not been established. The objectives are to:

- Prevent false validation errors caused solely by the unknown engine type without suppressing genuine flight plan failures.
- Distinguish a confirmed pass with warnings from an engine-dependent, inconclusive result.
- Retain relevant advisories and avoid publishing unconditional route suggestions derived from hypothetical engine types.
- Detect and report a possible systemic EuroScope configuration issue when all observed engine types are unknown.
- Preserve existing behaviour for known engine types.

The SDK header in both `lib/EuroScopePlugIn.h` and `src/EuroScopePlugIn.h` (lines 856–868) documents `?` (unknown), `P` (piston), `T` (turboprop/turboshaft), `J` (jet) and `E` (electric). The four known values are used for hypothetical evaluations of an unknown engine type.

## 2. Test environment and method

- vFPC C++ plugin, Windows / Visual Studio, EuroScope Sweatbox simulator, EGPH on runway 24.
- Server-sourced EGPH airport validation snapshot; trace logging enabled for diagnostic tests.
- Test flight callsign: RYR86GY.
- Step 1 tested with normal EuroScope engine types.
- Steps 2 and 3 use a temporary, callsign-specific override to simulate `?` in the flight-plan row. This tests the validator, not the cause of EuroScope returning `?`.
- The temporary override must be removed before committing the production changes or releasing the DLL.
- Times below are UTC log timestamps. Expected results relate to the EGPH constraint data loaded in the test session.

## 3. Implementation and testing progress

| Step | Description | Status |
|---|---|---|
| 1 | Behaviour-preserving refactoring of flight plan validation | Complete – build and regression tests passed |
| 2 | Four hypothetical engine-type evaluations | Complete – diagnostic tests passed |
| 3 | Consolidate results, retain advisories and eliminate the fifth pass using `?` | In progress – isolated checks passed; Principal consolidated outcomes, recovery and all six known-type regression scenarios passed; additional diagnostics/transition checks pending |
| 4 | Warn of a potential systemic EuroScope configuration issue | 4a configuration and 4b isolated detector tests passed; mixed-type host result as expected; positive warning reported by developer; supporting evidence and remaining host checks outstanding |
| 5 | Distinguish confirmed generic validation failure (INV) from plugin error (ERR) | Targeted Sweatbox acceptance, presentation and known-type regression passed; remaining edge cases recorded in Section 8 |
| 6 | Complete remaining review observations, final regression and documentation | Pending |

## 4. Step 1 – Known-engine-type regression testing

The refactoring separated the existing entry point, `ValidateFlightPlan_()`, from detailed validation in `ValidateFlightPlanForEngineType_()`. The developer confirmed that the patch was applied, the diff reviewed, the DLL built and all six representative Sweatbox tests passed.

| ID | Test | Expected result | Outcome |
|---|---|---|---|
| R01 | Valid A320 flight plan | OK! | Pass |
| R02 | Invalid route | RTE | Pass |
| R03 | Flight level outside permitted range | LVL | Pass |
| R04 | Incorrect odd/even flight level | OER | Pass |
| R05 | Jet using restricted TLA/N864 departure outside permitted window | RST | Pass |
| R06 | Valid flight plan with an existing advisory | WRN | Pass |

Evidence: developer-reported results on 18 December 2026. Individual Step 1 log excerpts were not supplied with this test record.

## 5. Step 2 – Unknown-engine-type diagnostic testing

At this intermediate stage, the new function evaluates the four documented engine types independently using the same immutable airport snapshot. A fifth validation using the original `?` still determines the displayed result until Step 3. The four hypothetical results are diagnostic only.

### Test flight plans

| Field | Flight plan A | Flight plan B |
|---|---|---|
| Callsign | RYR86GY | RYR86GY |
| Aircraft designator | A320 | A321 |
| Engine type supplied to validator | ? | ? |
| Origin / destination | EGPH / EIDW | EGPH / EGLL |
| Runway | 24 | 24 |
| SID | GOSAM1C | TLA6C |
| Filed route | GOSAM P600 BLACA P620 NIMAT | TLA N864 DCS AKOMU VAMEB NUGRA |
| Baseline RFL | FL240 | FL310 |
| EOBT | 1200 | 0100 / 1200 |

### Observed test results

In the four engine columns, `OK!` and `WRN` were recorded with status `Passed`; `OER`, `RTE` and `RST` were recorded with status `Failed` in these tests.

| ID | Scenario | UTC | P | T | J | E | Published Step 2 result | Test outcome |
|---|---|---|---|---|---|---|---|---|
| U01 | A: valid route, FL240 | 16:38:25 | OK! | OK! | OK! | OK! | OK! / Passed | Pass |
| U02 | A: repeat valid baseline | 16:44:08 | OK! | OK! | OK! | OK! | OK! / Passed | Pass |
| U03 | A: amend RFL to FL250 | 16:44:56 | OER | OER | OER | OER | OER / Failed | Pass |
| U04 | A: restore FL240 | 16:45:10 | OK! | OK! | OK! | OK! | OK! / Passed | Pass |
| U05 | A: insert TRN after P600 | 16:45:23 | RTE | RTE | RTE | RTE | RTE / Failed | Pass |
| U06 | A: restore valid route | 16:45:44 | OK! | OK! | OK! | OK! | OK! / Passed | Pass |
| U07 | B: EOBT 0100, within permitted jet window | 16:48:31 | OK! | OK! | WRN | OK! | RST / Failed* | Pass (diagnostic stage) |
| U08 | B: EOBT 1200, outside permitted jet window | 16:53:27 | OK! | OK! | RST | OK! | RST / Failed* | Pass (diagnostic stage) |

\* The published RST at U07 and U08 is the known limitation of the intermediate implementation. The fifth validation using `?` fails the engine type selector. These observations do **not** constitute successful end-to-end resolution of issue #47; the final tags and statuses must be verified again in Step 3.

### Observations

- The logged engine type remained `?` during all diagnostic tests.
- All four evaluations agreed on the independent direction and route errors.
- Correcting the RFL or route triggered revalidation and recovered the valid result.
- At 0100, all hypothetical types passed and the jet evaluation retained the time advisory.
- At 1200, only the jet evaluation failed. The original `?` result failed the type selector, rather than proving the actual engine type was banned.
- The initial OFF/PDG results while scope was established and airport data loaded were followed by the completed validation when the snapshot was published.

### Log evidence

The following filenames and line ranges identify the original diagnostic logs retained separately from this document.

| Test | Log file | Relevant lines |
|---|---|---|
| U01 | `vfpc-20261218163752.log` | 39, 164–167, 191 |
| U02 | `vfpc-20261218164339.log` | 164–167, 191 |
| U03 | `vfpc-20261218164339.log` | 193, 288–291, 315 |
| U04 | `vfpc-20261218164339.log` | 316, 411–414, 438 |
| U05 | `vfpc-20261218164339.log` | 439, 560–563, 594 |
| U06 | `vfpc-20261218164339.log` | 595, 690–693, 717 |
| U07 | `vfpc-20261218164745.log` | 39, 202–205, 230 |
| U08 | `vfpc-20261218165255.log` | 39, 184–187, 212 |

The initial screenshot for U01 also confirmed the green OK! departure-list tag and the summary console message "All checks passed". Raw logs and screenshots are not required in the repository; attach redacted evidence to the PR if additional detail is needed.

## 6. Step 3 – Consolidation testing

### Initial Step 3 intended result (historical; superseded by INV in Step 5)

| Hypothetical evaluations | Tag | Validation status |
|---|---|---|
| All pass, without warnings | OK! | Passed |
| All pass, with conditional advisories | WRN | Passed |
| Some pass and others fail | WRN | Inconclusive |
| All fail with a common confirmed check failure | Applicable error code | Failed |
| All fail, no common confirmed check failure | ERR (initial design; now INV) | Failed |

An inconclusive result is a completed evaluation (`ready = true`), but not a confirmed pass (`passed = false`). No fifth validation using `?` should be needed.

### Isolated consolidation checks

The proposed Step 3 helper was extracted with its result helpers into a standalone C++20 test harness, using synthetic inputs and a minimal formatting shim. All nine checks passed. This is not a full DLL build or an automated test suite committed to the project.

| ID | Isolated test | Outcome |
|---|---|---|
| C01 | Identical valid results | Pass |
| C02 | Identical odd/even failures, with original detail retained | Pass |
| C03 | Identical route failures | Pass |
| C04 | One conditional jet advisory; all types pass | Pass |
| C05 | Mixed pass and jet restriction failure | Pass |
| C06 | Common route failure with differing details; generic confirmed detail | Pass |
| C07 | All types fail different checks; generic ERR (original Step 3 harness) | Pass at original baseline; updated INV edge case not rerun in that harness |
| C08 | All pass with differing successful route details | Pass |
| C09 | Hypothetical pending result; no premature verdict | Pass |

### DLL / Sweatbox acceptance tests

| ID | Test | Expected tag / status | Actual result |
|---|---|---|---|
| S01 | Build Step 3 DLL in Visual Studio and review diff | Successful build | New DLL running in Sweatbox; diff review not separately confirmed |
| S02 | A: baseline FL240 | OK! / Passed | Pass – 17:06:21 UTC |
| S03 | A: FL250 | OER / Failed | Pass – 17:06:57 UTC |
| S04 | A: invalid route including TRN | RTE / Failed | Pass – 17:07:19 UTC |
| S05 | A: correct RFL and route after errors | OK! / Passed | Pass – FL240 restored 17:25:04 UTC; route restored 17:25:24 UTC |
| S06 | B: EOBT 0100 | WRN / Passed, conditional jet time advisory retained | Pass – 17:09:05 UTC |
| S07 | B: EOBT 1200 | WRN / Inconclusive; identify P/T/E pass and J restriction failure | Pass – 17:10:39 UTC |
| S08 | Verify console FULL and SUMMARY messages; no unconditional hypothetical route alternatives | Correct diagnostics | Partial – FULL and SUMMARY verified for both TLA cases; targeted route-suggestion check outstanding |
| S09 | Verify log shows four hypothetical evaluations and one published result, with no fifth pass | Correct log and cache behaviour | Pass for all observed GOSAM and TLA cases, including recovery and revalidation on amendments |
| S10 | Repeat known engine type regression tests R01–R06 | Unchanged results | Pass – all six scenarios verified; no hypothetical evaluations |
| S11 | Change a simulated unknown type to known type and revalidate | Normal known-type result restored | Partial – normal J path verified after removing override/rebuild; same-session type transition not tested |
| S12 | Review vFPC Log Analyser compatibility with `Inconclusive` and generic failure (now INV) | Correct classification, or follow-up issue | Pending |

### Step 3 observed GOSAM results

All three cases used flight plan A (RYR86GY, A320, EGPH–EIDW, GOSAM1C), with simulated engine type `?`.

| Test | Condition | P | T | J | E | Published result | UTC |
|---|---|---|---|---|---|---|---|
| S02 | Valid route, FL240 | OK! | OK! | OK! | OK! | OK! / Passed | 17:06:21 |
| S03 | Amend RFL to FL250 | OER | OER | OER | OER | OER / Failed | 17:06:57 |
| S04 | Restore FL240 and insert TRN after P600 | RTE | RTE | RTE | RTE | RTE / Failed | 17:07:19 |

The zero-warning confirmed pass and two independent errors were preserved. Each completed validation used four engine assumptions, followed by one consolidated INFO result. The change from OER to RTE demonstrates revalidation on the amended flight plan. The initial GOSAM log ends before a return to the valid route; the subsequent recovery test below completes S05.

**Evidence:** `vfpc-20261218170534.log`:

- S02: line 39 records the unknown engine type and baseline flight plan; lines 164–167 list the four outcomes; line 168 is the final OK! / Passed result.
- S03: line 170 records FL250; lines 265–268 list four OER failures; line 269 is the final OER / Failed result.
- S04: line 270 records restored FL240 and TRN in the route; lines 391–394 list four RTE failures; line 395 is the final RTE / Failed result.
- The log shows no fifth validation using `?` for any of the three completed evaluations.

### Step 3 recovery after validation failure (S05)

A repeat of flight plan A confirmed both recovery paths with engine type still simulated as `?`.

| UTC | Change | P | T | J | E | Consolidated result |
|---|---|---|---|---|---|---|
| 17:24:40 | Valid route, FL240 | OK! | OK! | OK! | OK! | OK! / Passed |
| 17:24:54 | Amend RFL to FL250 | OER | OER | OER | OER | OER / Failed |
| 17:25:04 | Restore FL240 | OK! | OK! | OK! | OK! | OK! / Passed |
| 17:25:16 | Insert TRN after P600 | RTE | RTE | RTE | RTE | RTE / Failed |
| 17:25:24 | Restore valid route | OK! | OK! | OK! | OK! | OK! / Passed |

**Evidence:** `vfpc-20261218172405.log`: lines 164–168 (baseline), 265–269 (OER), 365–369 (level correction), 491–495 (RTE), and 591–595 (route correction). Flight plan changes are recorded at lines 170, 270, 370 and 496.

All five complete evaluations produce four hypothetical outcomes and one consolidated result, with no fifth pass using `?`. Each correction triggers revalidation and restores the confirmed pass without warnings. S05 passes; S09 logging/revalidation checks are also satisfied for the observed scenarios.

### Step 3 observed TLA/N864 results

Both tests used flight plan B (RYR86GY, A321, EGPH–EGLL, TLA6C, FL310), with the simulated unknown engine type retained.

| Test | EOBT | P | T | J | E | Published result | UTC |
|---|---|---|---|---|---|---|---|
| S06 | 0100 | OK! | OK! | WRN | OK! | WRN / Passed | 17:09:05 |
| S07 | 1200 | OK! | OK! | RST | OK! | WRN / Inconclusive | 17:10:39 |

**S06 – within permitted window:** The departure list displayed yellow WRN. The SUMMARY console confirmed that all possible engine types pass, with conditional advice for the jet case: valid per filed EOBT; confirm actual departure time if operating outside 23:01–05:59 local (23:01–05:59Z). The INFO log recorded status Passed, with all validation fields passed and a warning. The previous false RST was eliminated.

**S07 – outside permitted window:** The departure list displayed yellow WRN. The SUMMARY console stated: "Engine type unknown. Cannot confirm flight plan validity (P=OK!, T=OK!, J=RST, E=OK!). Confirm the actual engine type." The INFO log recorded status Inconclusive, not Passed or Failed. Fields without a common confirmed result were marked Not Checked. The EOBT amendment triggered fresh evaluation, even though the displayed mnemonic remained WRN.

**Evidence:** `vfpc-20261218170830.log`:

- S06: line 39 identifies the flight plan and EOBT 0100; lines 105, 134, 176 and 205 identify the four validation executions; lines 206–209 list the four hypothetical outcomes; line 210 records the single final WRN / Passed result.
- S07: line 212 records the EOBT amendment to 1200; lines 244, 273, 297 and 326 identify the four validation executions; lines 327–330 list the hypothetical outcomes; line 331 records the single final WRN / Inconclusive result.
- The two screenshots supplied with this log confirm the corresponding yellow WRN tags and SUMMARY console messages. There is no fifth validation using `?` for either completed evaluation in the log.

### FULL console verification (S08)

Additional version 4.1.2 console output supplied on 18 December confirms both TLA cases in FULL view:

- **EOBT 0100:** WRN / Passed. Origin, SID, destination, exit, route, level, odd/even, suffix, restrictions and syntax are reported, with the jet-specific time advisory preserved and expressly conditional on engine type J. No route ban is reported.
- **EOBT 1200:** WRN / Inconclusive. Origin, SID, suffix and syntax retain their common confirmed results. Destination, exit point, route, level, odd/even, restrictions and bans display “No common result confirmed across all possible engine types.” This reflects the fact that the jet evaluation stops earlier at the restriction failure; it is not an assertion that those individual checks fail. The warning identifies the four individual outcomes and requests confirmation of the actual engine type. No uncontrolled hypothetical route alternative is displayed in this case.

FULL and SUMMARY presentation for both TLA cases is therefore verified. A targeted route-error alternative test remains outstanding.

**Additional observation:** The 0100 output includes “Exit Point: Passed Exit Point. Not Found.” This wording appears contradictory. It is recorded for separate investigation/comparison with the known-engine baseline; it does not by itself establish a new engine-type consolidation defect.

### Step 3 known-engine-type regression (S10)

After the temporary unknown-engine-type override was removed and the DLL rebuilt, the normal A320/A321 engine type was recorded as J. The six Step 1 regression scenarios were repeated, together with corrections of all three GOSAM failures.

| UTC | Flight plan | Test condition | Expected | Actual tag / status | Outcome |
|---|---|---|---|---|---|
| 17:30:00 | A | Valid route, FL240 | OK! | OK! / Passed | Pass |
| 17:30:14 | A | FL250, odd/even failure | OER | OER / Failed | Pass |
| 17:30:26 | A | Restore FL240 | OK! | OK! / Passed | Pass |
| 17:30:37 | A | Insert TRN after P600 | RTE | RTE / Failed | Pass |
| 17:30:46 | A | Restore valid route | OK! | OK! / Passed | Pass |
| 17:31:15 | A | FL260, min/max failure | LVL | LVL / Failed | Pass |
| 17:31:24 | A | Restore FL240 | OK! | OK! / Passed | Pass |
| 17:32:35 | B | TLA/N864 EOBT 0100 | WRN | WRN / Passed | Pass |
| 17:32:55 | B | TLA/N864 EOBT 1200 | RST | RST / Failed | Pass |

**Evidence:**

- `vfpc-20261218172924.log`: line 39 identifies type J; completed results at lines 95, 123, 150, 182, 209, 233 and 260. Flight plan amendments trigger single J evaluations and correct result updates.
- `vfpc-20261218173159.log`: line 39 identifies type J and 0100 EOBT; line 115 records WRN / Passed; line 117 records the EOBT amendment to 1200; line 145 records RST / Failed.

Neither log contains any "Unknown engine type evaluation" entries or error/critical log entries. Each completed result follows one known-engine validation. The known-type regression suite S10 passes. S11 is partially evidenced by returning to normal J after the rebuild, but no same-session transition from unknown to known has been observed. The normal-path result does not establish whether the contradictory exit-point wording noted above is present with known types, because FULL output was not included in these logs.

## 7. Step 4 – Potential configuration issue

### Agreed design

- Count distinct usable aircraft designators from original flight plan observations throughout the connected session, across observed airports; do not count hypothetical validation passes or repeated tag callbacks.
- The default threshold is five. A known engine type (P/T/J/E) observed before the warning suppresses it for the session.
- Warn once in the console and at WARN level in the log, using the actual number of sampled aircraft designators. State that this **may** indicate an aircraft data configuration problem and suggest checking ICAO_Aircraft.txt.
- Reset when disconnecting. Flight plan validation, cache pruning and airport scope changes do not reset the diagnostic.
- Blank, malformed and ZZZZ aircraft designators are excluded from the unknown sample; casing and surrounding whitespace are normalised.
- Session-wide sampling cannot detect a later systemic failure after a known type has already been observed in that session. This is an accepted trade-off; the diagnostic is indicative, not a comprehensive audit of all EuroScope flight plans.

### Step 4a – Configurable threshold

The runtime setting is `diagnostics.unknown_engine_type_warning_threshold` (default 5; 0 disables the systemic warning only). Existing configurations remain valid when the optional section or field is absent; an invalid explicit value falls back to 5 with a non-fatal warning. Defaults are applied in memory; existing valid JSON is not rewritten. New default files include the parameter.

The developer reported that all eight configuration tests passed. IDs below use D01–D08 to distinguish them from the Step 3 isolated consolidation tests C01–C09 (the Step 4a instructions originally called these C01–C08). No separate logs were supplied.

| ID | Configuration | Expected effective value | New parameter warning | Outcome |
|---|---|---|---|---|
| D01 | Diagnostics section absent | 5 | No | Pass |
| D02 | 5 | 5 | No | Pass |
| D03 | 3 | 3 | No | Pass |
| D04 | 0 | 0 | No | Pass |
| D05 | -1 | 5 | Yes | Pass |
| D06 | "abc" | 5 | Yes | Pass |
| D07 | Parameter absent within diagnostics section | 5 | No | Pass |
| D08 | New default configuration generated | 5 | No | Pass |

### Step 4b – Detector implementation and test plan

The proposed detector is sampled from original tracked rows and emits its notification from the existing OnTimer coordinator. Session state is synchronised by the tracked flight plan mutex and reset alongside tracked flights on disconnect. No notification is generated while holding the lock.

An isolated C++20 harness using the detector methods and minimal host stubs passed 11 scenario groups: normalisation/deduplication, threshold boundary, exactly-once warning, reset, known-first suppression, known-before-notification suppression, unusable designators, threshold 3, disabled threshold, unrecognised engine codes not counted, and actual sample count above threshold. This does not constitute a full DLL build or host test.

| ID | Scenario | Expected behaviour | Host outcome |
|---|---|---|---|
| W01 | One unknown flight or fewer than five distinct types | No systemic configuration warning | Pass for the single-designator INV test sessions (19 December); wider below-threshold matrix not repeated |
| W02 | Known type observed before threshold/notification | No all-unknown warning | No warning observed as expected in mixed-type session; positive detector test pending |
| W03 | Five distinct usable types all unknown | One configuration warning, in console and log | Developer confirmed warning in repeat test; detailed positive-test log evidence not yet incorporated |
| W04 | Continued polling and a sixth unknown type | No repeated warning | Pending |
| W05 | Multiple flights sharing the same aircraft designator | Count once | Pending |
| W06 | Disconnect/reconnect and repeat threshold test | Sample and warning reset, one new warning | Pending |
| W07 | Multi-airport or en-route controller scope | Shared session sampling, no duplicate warning | Pending |
| W08 | Threshold 3, three distinct types all unknown | One warning at three | Pending |
| W09 | Threshold 0, at least five unknown types | No systemic warning; validation handling still works | Pending |
| W10 | Known-only normal session | No systemic warning, existing results unchanged | Pass in targeted J-only sessions on 19 December; see Section 8 |

### Host diagnostic test attempt – 19:05 UTC

Log `vfpc-20261218190542.log`, line 21, confirms effective threshold 5. The session connected at line 37. Initial observations at lines 41, 46, 51, 56, 61 and 66 contain five known J engine types (A320, A321, A319, B738 and B736) and one unknown (A330). Later amendments at lines 663, 801, 900, 980, 1079 and 1210 produce blank aircraft designators and engine type `?`; line 1178 also records a known J observation. No systemic configuration warning was recorded.

The absence of a warning is consistent with the agreed rules: a known engine type already observed suppresses the warning for the session, and blank aircraft designators are excluded. This is not a failed positive-warning test (W03), because five eligible distinct designators with unknown engine types were not observed in a fresh session. Repeat in a new session using a temporary unconditional engine-type override while leaving the real aircraft designators intact.

The developer subsequently confirmed on 18 December that the warning was produced on a repeat test. The corresponding positive-test log has not been supplied in this record, so the precise count, timing, console/log agreement and once-per-session behaviour remain to be evidenced. This is distinct from the eight passed configuration tests in Step 4a.

## 8. Step 5 – INV result semantics and targeted acceptance (19 December 2026)

### 8.1 Change rationale and build

Review identified that the original generic ERR outcome conflated a confirmed invalid flight plan with a plugin error. The new red `INV - Invalid Flight Plan` tag represents a completed validation in which all four hypothetical types fail but no common specific failure code can safely be established. A common confirmed specific failure takes precedence; ERR remains available for plugin errors (including the existing invalid-version and exception handling). The `ValidationStatus::Failed` classification is unchanged.

The clean tested diagnostic baseline was committed locally as `94a026ab` after `6329ae90`. The INV diff was reviewed before building; it changed only `src/analyzeFP.cpp` and `src/analyzeFP.hpp`. `git diff --check` produced no output. All four logs below identify Release v4.1.2, DLL v4.1.2.0, Git `94a026ab4e83a529c24f53ab8b5a415630dbfb63`, `dirty=true`. This identifies the pre-commit working-tree test build, not a final release commit.

Unknown-type tests used the temporary override with RYR86GY and the same EGPH runway 24 constraint data (AIRAC 2612). The normal-type tests used actual J returned by EuroScope.

### 8.2 Initial INV test and recovery

Flight plan B: A321, EGPH–EGLL, TLA6C, route `TLA N864 DCS AKOMU VAMEB NUGRA`. EOBT and RFL changes were deliberately used to exercise the known restriction window and independent odd/even-level rule.

| Log / UTC | EOBT | RFL | P | T | J | E | Consolidated tag / status |
|---|---|---|---|---|---|---|---|
| 145310 / 14:53:53 | 0100 | FL310 | OK! | OK! | WRN | OK! | WRN / Passed |
| 145310 / 14:54:58 | 1200 | FL310 | OK! | OK! | RST | OK! | WRN / Inconclusive |
| 145310 / 14:56:28 | 1200 | FL320 | OER | OER | RST | OER | INV / Failed |
| 150052 / 15:01:28 | 1200 | FL310 | OK! | OK! | RST | OK! | WRN / Inconclusive |
| 150052 / 15:02:33 | 1200 | FL320 | OER | OER | RST | OER | INV / Failed |
| 150052 / 15:03:32 | 0100 | FL320 | OER | OER | OER | OER | OER / Failed |
| 150052 / 15:04:11 | 0100 | FL310 | OK! | OK! | WRN | OK! | WRN / Passed |
| 150052 / 15:05:23 | 1200 | FL310 | OK! | OK! | RST | OK! | WRN / Inconclusive |

In the first session the screenshots confirm yellow WRN followed by red INV and the SUMMARY heading `INV - Invalid Flight Plan`. The SUMMARY and FULL messages identify the four outcomes:

> Engine type unknown. Flight plan invalid for all possible engine types; no common specific failure code could be established (P=OER, T=OER, J=RST, E=OER).

FULL reports the overall status Failed; individual fields without a confirmed common result are not asserted as failures. For the common OER case FULL retains “Failed Odd-Even Rule. Required: Odd.” Correcting FL320 to FL310 inside the permitted jet window recovers a confirmed pass with conditional advice (yellow WRN); returning the EOBT to 1200 restores Inconclusive, not Failed. The OER FULL output also repeats the previously noted “Passed Exit Point. Not Found.” wording; it remains a separate investigation, not an INV test failure.

Flight plan A, A320 EGPH–EIDW GOSAM1C, `GOSAM P600 BLACA P620 NIMAT`, EOBT 1200 / FL240, confirmed the unconditional-pass result at 15:10:01 UTC: all four evaluations returned OK! / Passed and the green tag, FULL message “No Warnings.” and final status Passed were correct.

### 8.3 Regression after restoring the actual engine type

The next test build was run without the unknown-type override; the log confirms J on all original flight-plan observations and no hypothetical evaluation entries.

| UTC | Flight plan / amendment | EOBT | RFL | Expected | Actual | Outcome |
|---|---|---|---|---|---|---|
| 15:19:51 | A GOSAM1C | 1200 | FL240 | OK! | OK! / Passed | Pass |
| 15:20:33 | A above maximum FL255 | 1200 | FL260 | LVL | LVL / Failed | Pass |
| 15:21:01 | A restore level | 1200 | FL240 | OK! | OK! / Passed | Pass |
| 15:22:44 | B TLA6C, same plan that gave INV with unknown type | 1200 | FL320 | RST | RST / Failed | Pass |
| 15:23:54 | B restore level | 1200 | FL310 | RST | RST / Failed | Pass |
| 15:24:12 | B move inside jet window | 0100 | FL310 | WRN | WRN / Passed | Pass |

Screenshots confirm the standard tag colours and existing messages, including the FL260 maximum-level explanation, the specific jet restriction and time advisory. A known jet correctly receives RST, not INV, for the same noon/FL320 plan.

### 8.4 INV acceptance matrix

| ID | Requirement | Result / evidence |
|---|---|---|
| INV-01 | All four engine types fail for four different reasons | Pending as a separate isolated input case; the original C07 tested the pre-INV generic ERR path, not the new mnemonic. |
| INV-02 | All fail, some share a failure but no common specific failure | Pass – OER/OER/RST/OER produces red INV / Failed. |
| INV-03 | Common failure takes precedence | Pass – all OER produces OER / Failed. |
| INV-04 | Mixed pass/failure remains inconclusive | Pass – 1200 / FL310 TLA, WRN / Inconclusive. |
| INV-05 | All pass without warnings | Pass – GOSAM FL240 with unknown type; green OK!. |
| INV-06 | All pass with common advisory | Conditional advisory case passes (TLA 0100 / FL310); identical advisory common to all four remains a distinct presentation test. |
| INV-07 | Genuine plugin error remains ERR | Existing invalid-version and exception tag branches unchanged by reviewed diff. Internal error not deliberately injected in Sweatbox. |
| INV-08 | Recovery from INV to a valid flight plan | Pass for recovery to WRN / Passed via OER; unconditional OK! verified separately, not directly from INV in the same flight. |
| INV-09 | Known engine type ordinary specific validation failures | Pass – J-only LVL, RST, plus OK! and WRN; no hypothetical evaluations. |
| INV-10 | INV tag, FULL, SUMMARY and log presentation | Pass – red tag, clear consolidated message and Failed status. |

### 8.5 Log and screenshot evidence

| Evidence file | Relevant lines / details |
|---|---|
| `vfpc-20261219145310.log` | 41 (unknown type), 204–208 (WRN / Passed), 325–329 (WRN / Inconclusive), 445–449 (INV). |
| `vfpc-20261219150052.log` | 41 (unknown type), 186–190 (WRN / Inconclusive), 307–311 (INV), 441–445 (OER), 579–583 (WRN / Passed), 699–703 (WRN / Inconclusive). |
| `vfpc-20261219150931.log` | 41 (unknown type), 166–170 (OK! / Passed). |
| `vfpc-20261219151909.log` | 41 and 165 (J), 97 and 149 (OK!), 122 (LVL), 200 and 230 (RST), 277 (WRN / Passed). |
| Screenshots/console extracts, 19 December | 14:56–14:57 SUMMARY WRN and INV; 15:02–15:06 FULL INV, common OER and recovery; 15:10 FULL OK!; 15:20–15:24 known-type results. |

Across completed unknown-type evaluations exactly four hypothetical DEBUG results and one consolidated INFO result were logged. There were no error or critical entries in these four logs; neither the below-threshold unknown sessions nor the normal known-type sessions produced a systemic configuration warning. Initial OFF/PDG outcomes during scope/data acquisition are expected and not completed validation results.

The targeted INV acceptance and known-type regression are successful. This is not final release acceptance: additional isolated inputs, the untested internal-error runtime path, actual issue #47 flight-plan replay, repeated-advisory grouping, configuration migration review, remaining detector checks, wider repository/Log Analyser compatibility, final source diff and final release commit remain open or require an explicit follow-up decision.

## 9. Final release and PR checklist

- [x] Step 1 known-engine regression tests confirmed.
- [x] Step 2 unknown-engine diagnostic scenarios completed.
- [x] Proposed Step 3 isolated consolidation scenarios passed.
- [x] Step 3 GOSAM confirmed pass, OER and RTE Sweatbox results verified.
- [x] Step 3 TLA/N864 conditional-advisory and inconclusive Sweatbox results verified.
- [x] Step 3 recovery from OER and RTE verified.
- [x] Step 3 known-engine regression tests R01–R06 passed.
- [ ] Additional Step 3 route-suggestion, same-session transition and Log Analyser checks completed or tracked for follow-up.
- [x] Step 4a configuration parameter tests passed.
- [x] Step 4b isolated detector checks passed.
- [x] Step 4b DLL built and normal/mixed host path tested; positive warning reported by developer.
- [ ] Detailed positive warning evidence and remainder of Step 4b host matrix completed or tracked.
- [x] Temporary single-aircraft test override removed for Step 3 known-type regression build.
- [x] Targeted Step 5 INV Sweatbox acceptance and J-only regression passed.
- [ ] Verify final production diff excludes all temporary test code; rebuild recorded final release candidate.
- [ ] Remaining INV matrix, original issue #47 real-flight replay, advisory grouping and configuration compatibility review completed or tracked.
- [ ] Final regression testing with unmodified EuroScope engine types.
- [ ] Review logging, performance and vFPC Log Analyser compatibility.
- [ ] Update user-facing validation-result and troubleshooting documentation, changelog and release notes as applicable.
- [ ] Record final build/commit identifier and test evidence.
- [ ] Link this test record in the PR description and reference issue #47.

**Conclusion as at 18 December 2026:** The independent engine-type evaluations and four principal consolidated outcomes (unconditional pass, advisory pass, inconclusive, and specific confirmed failure) are verified in Sweatbox. The generic all-failed ERR outcome had been verified only in the isolated Step 3 harness at this date. The false RST has been eliminated in both TLA tests while retaining the conditional jet advisory and identifying inconclusive validation. The GOSAM tests preserve valid results and confirmed route and direction failures. Recovery from both independent errors is verified. All six known-engine-type regression scenarios are verified with type J, including recovery from three failures, without invoking the hypothetical path. All eight configuration tests and isolated detector checks are reported passed. Additional diagnostics/transition and Log Analyser checks, host warning tests and final regression testing are outstanding. The cause of the original user's unknown engine types remains unconfirmed.

**Update as at 19 December 2026:** The previously proposed generic ERR has been replaced by red INV, while common specific failures remain preferred. The new result and recovery sequence were verified in both console views (INV) and in the logs; an unconditional OK! and actual J regression were also verified. Remaining acceptance and review work is explicitly listed above; the issue is not yet ready for handover or release.
