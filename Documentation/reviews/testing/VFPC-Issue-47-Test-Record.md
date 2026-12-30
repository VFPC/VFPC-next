# Issue #47 – Unknown engine types: test record

**Issue:** [#47 – Investigate unknown engine types returned by EuroScope and their impact on flight plan validation](https://github.com/VFPC/VFPC-next/issues/47)\
**Branch:** `47-investigate-unknown-engine-types-returned-by-euroscope-and-their-impact-on-flight-plan-validation`\
**Baseline:** `acdafdc3` – Use installed vFPC version in HTTP User-Agent (#48)\
**Test dates:** 18–19, 24 and 30 December 2026 (UTC)\
**Overall status:** Agreed original and supplementary functional testing complete; reviewed production source committed as `c07c81d1`. Supplementary PR review and documentation updates pending; not merged or approved for public release.\
**INV test baseline:** `94a026ab` – Add unknown engine type session diagnostics and test record (local commit; INV changes tested in the working tree).\
**Pull request:** [#50](https://github.com/VFPC/VFPC-next/pull/50)\
**Supplementary implementation commit:** `c07c81d1` — Distinguish inconclusive validation and preserve common restriction advisories.

Historical test results in Sections 4–11.3 reflect the implementation tested at the time. In particular, WRN/Inconclusive was the original mapping; it was superseded by INC/Inconclusive in the supplementary implementation. See Section 11.4 for the current evidence.

## 1. Purpose and scope

EuroScope's `GetEngineType()` returned `?` for every flight plan in one reported log. A EuroScope configuration problem is suspected but has not been established. The objectives are to:

- Prevent false validation errors caused solely by the unknown engine type without suppressing genuine flight plan failures.
- Distinguish a confirmed pass with warnings from an engine-dependent, inconclusive result.
- Retain relevant advisories and avoid publishing unconditional route suggestions derived from hypothetical engine types.
- Detect and report a possible systemic EuroScope configuration issue when all observed engine types are unknown.
- Preserve existing behaviour for known engine types.

The SDK header in both `lib/EuroScopePlugIn.h` and `src/EuroScopePlugIn.h` (lines 856–868) documents `?` (unknown), `P` (piston), `T` (turboprop/turboshaft), `J` (jet) and `E` (electric). The four known values are used for hypothetical evaluations of an unknown engine type.

## 2. Test environment and method

- vFPC C++ plugin, Windows / Visual Studio, EuroScope Sweatbox simulator, EGPH on runway 24 and EGCC on runway 23R for the original-report replay (Section 9).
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
| 3 | Consolidate results, retain advisories and eliminate the fifth pass using `?` | Passed for agreed scope – isolated checks, principal outcomes, recovery and all six known-type regression scenarios passed; remaining transition/diagnostic coverage documented as follow-up |
| 4 | Warn of a potential systemic EuroScope configuration issue | 4a configuration tests and old-file hash check passed; 4b isolated and single-airport host tests passed (see Section 7); multi-airport host coverage outstanding |
| 5 | Distinguish confirmed generic validation failure (INV) from plugin error (ERR) | Targeted Sweatbox acceptance, presentation and known-type regression passed; remaining edge cases recorded in Section 8 |
| 6 | Complete remaining original review observations, final regression and documentation | Passed – original-report replay (Section 9), advisory grouping and final known-engine regression (Section 10); original committed startup and handover disposition verified (Sections 11.1–11.3) |
| 7 | Supplementary PR #50 design changes: INC and common restriction advisory preservation | Passed – five targeted and final regression phases (Section 11.4); source committed as `c07c81d1`, supplementary review pending |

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

### Initial Step 3 intended result (historical; superseded by INV in Step 5 and INC in Step 7)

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
| D01 | Diagnostics section absent | 5 | No | Pass; repeated with SHA-256 verification on 19 December |
| D02 | 5 | 5 | No | Pass |
| D03 | 3 | 3 | No | Pass |
| D04 | 0 | 0 | No | Pass |
| D05 | -1 | 5 | Yes | Pass |
| D06 | "abc" | 5 | Yes | Pass |
| D07 | Parameter absent within diagnostics section | 5 | No | Pass |
| D08 | New default configuration generated | 5 | No | Pass |

### D01 repeat – Existing installation compatibility (19 December)

Review observation: the new setting must not recreate issue #49 by warning about a missing key in an existing valid configuration. Source diff at `94a026ab` confirms that `diagnostics` and `unknown_engine_type_warning_threshold` are registered in the respective recognised-key lists; the optional section and optional member are validated only if present. The getter supplies the built-in default of 5 if absent. Invalid explicit values retain the non-fatal default warning behaviour. Newly generated default configurations include the setting.

A working copy of the installed `vfpc_config.json` was backed up, the diagnostics section was removed, and the plugin was started and then closed. The developer supplied the SHA-256 before/after comparison and confirmed the section was absent.

| Check | Observed result |
|---|---|
| SHA-256 before startup | `4AF9CD86FD465A5F7294EECCD060BDBE85021FDEBFBD3C8F2C875A88461AE2CF` |
| Hash comparison after closing EuroScope | True (identical) |
| Parsed file contains diagnostics section | False |
| Effective warning threshold in startup log | 5 |
| `.vfpc config` status at 15:50:37 | Config warnings: none (screenshot) |
| Original configuration restored from backup | True (backup and restored file hashes match) |

**Evidence:** `vfpc-20261219154956.log`, line 1 (Release v4.1.2, Git `94a026ab`, dirty=true, the already-tested pre-commit DLL), lines 20–21 (diagnostics default 5); normal startup and version check. There were no warning/error/critical log entries. The file remained byte-identical and the setting was not written back. No code changes are needed for this compatibility observation; issue #49's broader on-disk migration/versioning strategy remains separate.

### Step 4b – Detector implementation and test plan

The proposed detector is sampled from original tracked rows and emits its notification from the existing OnTimer coordinator. Session state is synchronised by the tracked flight plan mutex and reset alongside tracked flights on disconnect. No notification is generated while holding the lock.

An isolated C++20 harness using the detector methods and minimal host stubs passed 11 scenario groups: normalisation/deduplication, threshold boundary, exactly-once warning, reset, known-first suppression, known-before-notification suppression, unusable designators, threshold 3, disabled threshold, unrecognised engine codes not counted, and actual sample count above threshold. This does not constitute a full DLL build or host test.

| ID | Scenario | Expected behaviour | Host outcome |
|---|---|---|---|
| W01 | One unknown flight or fewer than five distinct types | No systemic configuration warning | Pass – Scenario A, five flights but four distinct unknown designators; earlier single-designator INV sessions also passed |
| W02 | Known type observed before threshold/notification | No all-unknown warning | Pass – first observation J, followed by five distinct unknown designators in Scenario C; no warning |
| W03 | Five distinct usable types all unknown | One configuration warning, in console and log | Pass – Scenario B with five, Scenario C with six; exactly one per session; developer confirmed console delivery |
| W04 | Continued polling and a sixth unknown type | No repeated warning | Pass for continued host polling in B/C; sixth type arriving after warning not separately host-tested (covered in isolated detector tests) |
| W05 | Multiple flights sharing the same aircraft designator | Count once | Pass – A: five flights / four types, no warning; B: six flights / five types, warning count 5 |
| W06 | Disconnect/reconnect and repeat threshold test | Sample and warning reset, one new warning | Pass – same process, warning in B and again in C after disconnect |
| W07 | Multi-airport or en-route controller scope | Shared session sampling, no duplicate warning | Code review: one session-wide state, no airport key; multi-airport host test outstanding |
| W08 | Threshold 3, at least three distinct types all unknown | One warning reporting actual sample count | Pass – Scenario A; count 4 at notification, one WARN log entry |
| W09 | Threshold 0, at least five unknown types | No systemic warning; validation handling still works | Pass – Scenario C; six unknown types, 24 hypothetical evaluations, no warning log |
| W10 | Known-only normal session | No systemic warning, existing results unchanged | Pass in targeted J-only sessions on 19 December; see Section 8 |

### Host diagnostic test attempt – 19:05 UTC

Log `vfpc-20261218190542.log`, line 21, confirms effective threshold 5. The session connected at line 37. Initial observations at lines 41, 46, 51, 56, 61 and 66 contain five known J engine types (A320, A321, A319, B738 and B736) and one unknown (A330). Later amendments at lines 663, 801, 900, 980, 1079 and 1210 produce blank aircraft designators and engine type `?`; line 1178 also records a known J observation. No systemic configuration warning was recorded.

The absence of a warning is consistent with the agreed rules: a known engine type already observed suppresses the warning for the session, and blank aircraft designators are excluded. This is not a failed positive-warning test (W03), because five eligible distinct designators with unknown engine types were not observed in a fresh session. Repeat in a new session using a temporary unconditional engine-type override while leaving the real aircraft designators intact.

The developer subsequently confirmed on 18 December that the warning was produced on a repeat test. The original positive-test log was not supplied; the new 19 December controlled tests below provide separate, stronger host evidence.

### Controlled detector host acceptance – 19 December 2026

The detector diff at `94a026ab` was reviewed against the agreed design. `Observe()` samples original tracked rows (not hypothetical validation passes), filters unusable designators and uses a session-wide set. A known type clears the set and suppresses the warning until disconnect. `TakeWarningCount()` consumes the sample at or above threshold and marks the session warned. `MaybeWarnUnknownEngineTypes_()` sends its console and WARN notification outside the mutex. The sole production call site for `ResetTrackedFlightPlans_()` is in the disconnect path of `OnTimer()`. No changes to detector production logic were required.

The tests used Release v4.1.2 on local baseline `eefdf02a090b79633e05c837d3d74116cf1ca958`, `dirty=true` with a temporary engine-type override on the separate local test branch. All scenario aircraft originated at EGPH on runway 24, using the three developer-supplied files `ScenarioA.txt`, `ScenarioB.txt` and `ScenarioC.txt`. These examples exercise the diagnostic independently of individual route validity; an RTE or WRN on an individual plan does not imply a detector failure.

| Scenario | Flights | Distinct designators | Test intent |
|---|---:|---|---|
| A | 5 | A320, A321, A319, B738 (A320 repeated) | Four distinct types despite five flights |
| B | 6 | A320, A321, A319, B738, B736 (A320 repeated) | Reach threshold of five |
| C | 6 | A320, A321, A319, B738, A330, B736 | Six distinct; reset and above-threshold sampling |

**Default threshold (5), one uninterrupted plugin process:** the developer connected A, disconnected, connected B, disconnected, and connected C. The observations were all forced to unknown while retaining their filed designators.

| Scenario | Connect (UTC) | Distinct count | Warning (UTC) | Log count | Outcome |
|---|---|---:|---|---:|---|
| A | 16:15:50 | 4 | None before disconnect 16:16:36 | 0 | Pass |
| B | 16:16:50 | 5 | 16:16:52 – 5 distinct | 1 | Pass |
| C | 16:18:32 | 6 | 16:18:34 – 6 distinct | 1 | Pass |

B remained connected until 16:18:20; C until 16:20:15. No duplicate warnings occurred. The developer confirmed exactly one console warning in each of B and C. The new warning in C demonstrates disconnect reset without restarting the plugin.

**Configurable threshold and mixed-engine tests:**

| Test | Threshold | Scenario | Observed | Outcome |
|---|---:|---|---|---|
| W08 | 3 | A | 16:25:25: one warning reporting 4 distinct designators (actual count when timer ran); all five flights subsequently validated | Pass |
| W09 | 0 | C | Six distinct unknown designators; 24 hypothetical evaluations, six completed aggregate validation results; no systemic warning | Pass |
| W02 | 5 | C | First observed EZY123JP/A320 retained actual J; the other five distinct aircraft designators returned forced unknown; 20 hypothetical evaluations and one normal known-type pass; no systemic warning | Pass |

The mixed test retained the actual EuroScope engine type only for EZY123JP, instead of overriding it. The first observation was J, followed by five distinct unknowns. This is a stronger test of known-type suppression than a session in which the threshold is never reached. W08 and W09 outcomes are evidenced in the logs; no separate console capture was supplied for these runs.

| Log file | Relevant lines |
|---|---|
| `vfpc-20261219161532.log` | 21 (threshold), 37/667 (A connection/disconnect), 41–61 (A observations), 668/1331 (B connection/disconnect), 680–1228 (B observations), 1328 (five-designator warning), 1332/1995 (C connection/disconnect), 1344–1892 (C observations), 1992 (six-designator warning) |
| `vfpc-20261219162444.log` | 21 (threshold 3), 41–61 (A observations), 66 (warning with 4), 243–664 (five completed results) |
| `vfpc-20261219162729.log` | 21 (threshold 0), 41–66 (C observations), 260/359/458/595/700/780 (six completed results); no warning |
| `vfpc-20261219163145.log` | 21 (threshold 5), 41 (actual J), 46–66 (five unknown designators), 286 (known-type OK!), 260/385/522/627/707 (unknown-type consolidated results); no warning |

No error or critical messages were found in the four controlled detector logs. The developer subsequently confirmed removal of the temporary override, return to the issue #47 branch and normal DLL rebuild. The original cause of EuroScope returning unknown remains unconfirmed. Remaining detector coverage: W07 multi-airport host acceptance; sixth distinct type arriving after notification is covered by isolated testing rather than a separately injected host transition. No production changes were required for the detector review observation.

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
| INV-06 | All pass with common advisory | Pass – conditional advisory (TLA 0100 / FL310) and common advisory (DLH121, both console views; Section 10). |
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

The targeted INV acceptance and known-type regression are successful. The local commit `eefdf02a` contains the reviewed INV changes and removal of the previous temporary override. The optional threshold compatibility and single-airport detector review are also verified (Section 7); no further production changes were needed. This is not final release acceptance: additional isolated inputs, the untested internal-error runtime path, multi-airport detector host coverage, wider repository/Log Analyser compatibility, final source diff and final release commit remain open or require an explicit follow-up decision.

## 9. Step 6 – Replay of actual issue #47 flight plans (19 December 2026)

### 9.1 Original report and replay design

Source: `vfpc-20261203191601.log` (3 December 2026, Release v4.1.1, Git `f80c47a3`, clean). The original log contains 23 first-seen or changed-flight-plan observations of 13 unique callsigns, all departing EGCC and all with `type='?'`. Eight distinct aircraft designators were observed; no known engine type was recorded. The source log shows a change from runway 05L to 23R, flight-plan amendments and a controller override, so the replay selects one documented configuration per callsign rather than reproducing every historical transition.

The simulator input `EGCC-Issue47-Replay.txt` was constructed from the report and the developer's `EGCC_LISTO.txt` template. The callsigns, aircraft, origins, destinations, routes, RFLs and EOBTs are reproduced; runway/SID assignments were verified from the current logs rather than assumed from the scenario format. Stationary simulator positions and squawks are synthetic, and unlogged speed and duration use template values. No original route text was corrected, including EZY567's apparent `SANB1R` token. EIN2KY intentionally remained without a departure runway.

Two runs used the same replay scenario and Release v4.1.2 at baseline `eefdf02a090b79633e05c837d3d74116cf1ca958`, with server data (AIRAC 2612, both EGCC API responses 68,041 bytes; identical content not independently established).

- **Test A:** normal DLL, `dirty=false`, every aircraft identified as J; no override. All 13 plans appeared at 17:35:55 UTC.
- **Test B:** separate temporary test branch, `dirty=true`, with engine type forced to `?` at the flight-plan row. All 13 plans appeared at 17:44:40 UTC. The scope was initially empty, so OFF and subsequently data-loading PDG were expected; after EGCC snapshot publication at 17:44:43, 13 revalidations completed with zero errors.

All logged input fields in Test A and Test B match the selected original observations, apart from the intentionally controlled engine type. All 12 eligible plans in Test B generated exactly four hypothetical DEBUG results (48 total) and one final consolidated result; the J mnemonic and status matched Test A for all 12. EIN2KY stayed PDG/Pending before hypothetical evaluation, as no runway was assigned.

### 9.2 Results matrix

P/T/J/E columns are the observed hypothetical mnemonics in the 19 December Test B, not four live flight-plan verdicts. At that time WRN could mean Passed or Inconclusive. The original observations below are preserved; the supplementary replay in Section 11.4 confirms that the four inconclusive results now display INC.

| Callsign | Aircraft | SID | Original tag | Test A (J) | P | T | J | E | Test B tag / status |
|---|---|---|---|---|---|---|---|---|---|
| BAW7892 | A321 | LISTO2R | RST | RST | OK! | OK! | RST | OK! | WRN / Inconclusive |
| EZY218 | A320 | POL5R | OK!* | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| DLH121 | A343 | SONEX1R | WRN | WRN | WRN | WRN | WRN | WRN | WRN / Passed |
| RYR613 | B738 | KUXEM1R | OK! | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| EZY54PL | A21N | EKLAD1R | OK! | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| BAW6AW | B772 | SANBA1R | RST | WRN | RST | RST | WRN | RST | WRN / Inconclusive |
| EZY4AD | A320 | POL5R | OK! | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| VIR94JW | A333 | SANBA1R | RST | LVL | RST | RST | LVL | RST | INV / Failed |
| EZY9005 | A320 | POL5R | OK! | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| EZY932 | A320 | POL5R | OK! | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| SHT3R | A319 | LISTO2R | RST | RST | OK! | OK! | RST | OK! | WRN / Inconclusive |
| EZY567 | A320 | SANBA1R | RST | OK! | RST | RST | OK! | RST | WRN / Inconclusive |
| EIN2KY | A320 | Unassigned | PDG | PDG | – | – | – | – | PDG / Pending |

*EZY218's original OK! was logged for POL4S/runway 05L; the original log records the subsequent change to POL5R/runway 23R but no new tag. The current A/B inputs both use 23R and are directly comparable.*

### 9.3 Acceptance and interpretation

- Six unconditional OK! passes, one confirmed advisory pass (DLH121), four inconclusive warnings, one confirmed invalid plan (VIR94JW) and one pending plan. No completed plan is incorrectly asserted valid when any hypothetical pass fails. There is no ERR.
- BAW7892 and SHT3R are confirmed RST failures when actual J is known, but remain inconclusive when other assumptions pass. BAW6AW is a J advisory pass (XIDIL absent from filed route but present in extracted points) and EZY567 is a J unconditional pass; both correctly remain inconclusive with unknown engine type because P/T/E fail.
- VIR94JW confirms a real example for red INV: P/T/E fail RST, J fails LVL, so there is no common proven specific check failure and no possible engine type passes.
- DLH121 returns WRN/Passed for every engine type and the consolidated INFO field is the existing `Warnings Present.`, consistent with the identical-complete-result shortcut. This was subsequently verified in both console views, including the separate grouped-advice case where complete results differ (Section 10).
- The new session warning appeared exactly once in Test B at 17:44:40, reporting all eight distinct designators with threshold five, before the airport was selected. The supplied screenshot confirms the console notification and the INV/WRN/OK!/PDG display. Test A emitted no systemic warning. The two results demonstrate that the diagnostic is independent of airport validation readiness.
- No error or critical messages were found in either new log. The historical and current reference results differ for three original RST cases; these cannot all be attributed exclusively to the engine-type change because the original constraint/sector data and other unlogged inputs are not frozen. This is a controlled replay of the original flight plans, not a recreation of the cause of EuroScope returning unknown.
- **Outcome: original-report replay passed.** No production code change was required. The temporary forced-unknown override was subsequently removed; the final normal-DLL regression is recorded in Section 10.

### 9.4 Evidence

| File | Lines / detail |
|---|---|
| `vfpc-20261203191601.log` | 42–96: all 23 flight-plan observations, original results and amendments. |
| `EGCC-Issue47-Replay.txt` | 13 original flight plans, eight distinct aircraft designators. |
| `vfpc-20261219173328.log` | 1 and 21 (clean build and threshold); 44–54 (EGCC data); 55–348 (13 J inputs and final results). |
| `vfpc-20261219174352.log` | 1 and 21 (dirty test build and threshold); 41–105 (13 unknown input observations and initial OFF); 106 (only systemic warning); 279 (snapshot); 356–1233 (final results including 48 hypothetical evaluations); 1234 (13 attempted, zero errors). |
| `image(20261219-174547).webp` | Manchester departure list with all 13 tags and console warning reporting eight designators. |

## 10. Step 6 – Advisory message grouping and final known-engine regression (19 December 2026)

### 10.1 Design and source review

The original identical-complete-result shortcut already prevents repeated messages when all validation fields and statuses match. This was confirmed on real flight DLH121 in both console views at 17:51 UTC: all four hypothetical evaluations passed with a warning, and the ordinary airway-level mismatch advisory (filed L975, expected UL975) appeared exactly once.

The colleague's observation also applies when complete results are not identical but some successful evaluations contain the same advisory. Step 6 changes only the advisory text assembly inside `ConsolidateEngineTypeEvaluations_()`: group exact `SummaryDetail_` message text across successful, warning-bearing evaluations, accumulate distinct applicable engine types in P/T/J/E evaluation order and render each distinct message once. One engine retains the existing label; subsets list the applicable codes; all four use “Applies to all engine types:”. Different messages remain separate. The identical-complete-result shortcut, individual validation checks, status/mnemonic logic, and exclusion of failed evaluations from advisory collection are unchanged. Matching is on complete displayed detail strings (not semantic equivalence or partial messages embedded inside a combined field).

The isolated C++20 grouping harness passed ten assertions (no advice, single engine, two or three engines, all four, separate messages, duplicate detail within one engine, exclusion of a failed evaluation, case-sensitive distinct messages and empty detail). It exercises the text-grouping logic in isolation, not the entire DLL. The developer's reviewed production diff was confined to `src/analyzeFP.cpp`; `git diff --check` reported no whitespace errors. No header/configuration changes were required.

### 10.2 Host tests

The Manchester scenario was repeated with the Step 6 change, firstly with only the temporary forced-unknown override (console extracts at 18:20 UTC), then with the narrowly scoped synthetic test inputs below. The 18:20 console shows DLH121's ordinary advisory once, BAW6AW's inconclusive result with J-only advice, and VIR94JW's INV explanation. The separate complete log for this first Step 6 regression was not supplied; the 18:30 targeted session subsequently verified the final tags/statuses for all 13 flights.

| ID | Test | Observed result | Outcome |
|---|---|---|---|
| A01 | All complete results identical – DLH121, no injected advisory/details | Existing airway mismatch text once, WRN/Passed; confirmed SUMMARY and FULL before Step 6, and SUMMARY after Step 6 | Pass |
| A02 | Actual engine-specific advisory – BAW6AW | P=RST, T=RST, J=WRN, E=RST; “If engine type is J: XIDIL absent from filed route.”; WRN/Inconclusive | Pass |
| A03 | Shared advisory in successful subset – BAW7892; inject identical explicitly labelled test advisory into P/T/E passes, retain J failure | P=WRN, T=WRN, J=RST, E=WRN; one “If engine type is P, T or E: TEMPORARY TEST ONLY: Shared advisory.”; WRN/Inconclusive, SUMMARY and FULL | Pass |
| A04 | Shared real advisory across all types, differing complete results – DLH121; append test marker to P route detail only | All four WRN/Passed; one “Applies to all engine types: Route advisory: Airway level mismatch: filed L975, expected UL975..”; WRN/Passed, SUMMARY and FULL | Pass |
| A05 | Distinct messages, two-engine group, duplicate detail for one engine, failed-evaluation exclusion | Verified in isolated C++20 grouping harness; not separate host injections | Pass (isolated) |
| A06 | INV retained – VIR94JW | INV/Failed, P=RST, T=RST, J=LVL, E=RST | Pass |
| A07 | Complete Manchester replay with forced unknown and targeted inputs | All 13 final tags and statuses match original Test B; 48 hypothetical DEBUG outcomes, one eight-designator diagnostic, zero errors; BAW7892's three hypothetical pass mnemonics intentionally change to WRN | Pass |
| A08 | Remove both temporary test modifications; final normal-DLL regression | All 13 logged input rows and every final logged validation field identical to original Test A; actual J, zero hypothetical passes, no systemic warning | Pass |

The targeted test session used Release v4.1.2 at baseline `eefdf02a090b79633e05c837d3d74116cf1ca958` with `dirty=true`. Both test modifications were confined to the simulator test build: force the observed engine type to unknown and inject deliberate differences only in the two named evaluations. The grouped advice thus exercised the non-identical-result path without altering server constraint data. The developer's console output, rather than the INFO summary field, verifies the complete grouped text. The generic “conditional advice applies” preamble and existing doubled punctuation in the route advisory remain unchanged; the following label makes applicability explicit.

In the 18:30 log all 13 first-seen rows match Test B exactly. The 12 eligible plans generated 48 hypothetical evaluations; the only changed hypothetical results are the three intentional BAW7892 synthetic warning passes. All 13 final mnemonics and statuses match Test B, with one systemic warning at 18:30:29 before airport snapshot availability and no error/critical messages.

### 10.3 Final production-source review and known-engine regression

After removing both temporary test sections manually, the developer supplied a diff showing only the reviewed Step 6 grouping change (blob index `17d9cb14..256de137`). `git diff --check` returned nothing; `git grep -n -F "TEMPORARY TEST ONLY" -- src` returned nothing. The normal Release | Win32 DLL was rebuilt and deployed.

The final log `vfpc-20261219183814.log`, starting 18:38:14 UTC, identifies v4.1.2, baseline `eefdf02a`, `dirty=true` because the production grouping change was not yet committed. This is a clean-of-test-code normal DLL, not a clean committed release candidate. Current server data (AIRAC 2612; EGCC API response again 68,041 bytes) was loaded. The 13 input records match Test A exactly, including actual J engine type for every aircraft.

| Callsign | Test A | Final normal DLL | Final status |
|---|---|---|---|
| BAW7892 | RST | RST | Failed |
| EZY218 | OK! | OK! | Passed |
| DLH121 | WRN | WRN | Passed |
| RYR613 | OK! | OK! | Passed |
| EZY54PL | OK! | OK! | Passed |
| BAW6AW | WRN | WRN | Passed |
| EZY4AD | OK! | OK! | Passed |
| VIR94JW | LVL | LVL | Failed |
| EZY9005 | OK! | OK! | Passed |
| EZY932 | OK! | OK! | Passed |
| SHT3R | RST | RST | Failed |
| EZY567 | OK! | OK! | Passed |
| EIN2KY | PDG | PDG | Pending |

The comparison was not limited to tags: all final logged fields (including status, SID, destination, exit, route, level, odd/even, restrictions, warnings and bans) match the known-engine reference. Exactly zero hypothetical evaluations, zero systemic warnings and zero error/critical entries were recorded. Revalidation completed for 13 tracked plans with zero errors.

**Outcome: Step 6 advisory grouping and final known-engine regression passed.** All five colleague review observations have now been addressed. This does not establish the original EuroScope configuration cause or settle the remaining release acceptance checklist.

### 10.4 Evidence

| Source | Relevant details |
|---|---|
| Developer console extracts, 17:51 and 18:20 UTC | Identical advisory once in SUMMARY and FULL; post-change DLH121, BAW6AW and VIR94JW SUMMARY regression. |
| Isolated C++20 harness | Ten grouping assertions passed under g++ with warnings enabled and treated as errors. |
| `vfpc-20261219183010.log` | 1 (test build), 41–105 (13 unknown inputs), 106 (one systemic warning), 447–451 (BAW7892), 746–750 (DLH121), 670 (INV), 356–1233 (all final results), 1234 (13 attempted, zero errors). |
| Developer console extract, 18:30 UTC | A03 and A04 complete SUMMARY and FULL messages, each shared advisory emitted once. |
| Developer Git diff/status, after targeted tests | Only production grouping change remains; no TEMPORARY TEST ONLY marker or whitespace error. |
| `vfpc-20261219183814.log` | 1 (normal, uncommitted build), 41–101 (all 13 J inputs), 278 (snapshot), 300–560 (final result fields), 561 (13 attempted, zero errors). |

## 11. Committed builds, handover and supplementary review evidence

The developer elected on 19 December 2026 to conclude the original agreed functional scope and treat additional coverage as non-blocking follow-up for colleague review. PR #50 was subsequently opened; two design improvements were then agreed and tested (Section 11.4). This is not a declaration that every possible edge case has been tested or that the plugin is approved for release.

### 11.1 Original committed source and startup verification (19 December)

| Commit | Description |
|---|---|
| `94a026ab` | Add unknown engine type session diagnostics and test record |
| `eefdf02a` | Introduce INV validation result and remove temporary engine type override |
| `ed7e2f27` | Consolidate identical advisories across hypothetical engine types |
| `754eafb4` | Document issue 47 implementation and regression testing |

The production branch was confirmed at `754eafb4`, four commits ahead of its remote tracking branch, with a clean working tree. The final code change was committed as `ed7e2f27`. The first startup at 18:52:18 reported the previous build identity (`eefdf02a`, `dirty=true`); the developer repeated the Release | Win32 rebuild and redeployment, correcting the discrepancy.

The subsequent startup log `vfpc-20261219185515.log` line 1 records:

```text
[2026-12-19 18:55:15Z] [info] VFPC startup: version=4.1.2 dll_version=4.1.2.0 configuration=Release git=754eafb4f3dec220ec7e3725bc24e95ea730ee1c dirty=false
```

The log confirms threshold 5, successful version API response and orderly shutdown; no error or critical entries. This is **clean committed build/startup verification**, not a new flight-plan regression run. The functional regression evidence remains the normal test at 18:38:14 (Section 10), with the same reviewed production code before its commit. Subsequent documentation-only commits did not change that tested source. Step 7 later modified `src/analyzeFP.cpp`; its separate regression and commit identification are recorded in Section 11.4.

### 11.2 Original five colleague review observations — disposition

| Observation | Disposition and evidence |
|---|---|
| ERR used for both plugin error and confirmed generic invalid plan | Resolved: INV separates generic confirmed invalidity from internal ERR; red tag and FULL/SUMMARY tested, including VIR94JW (Sections 8–9). |
| New threshold could reintroduce issue #49 config warning | Resolved: optional default 5, known keys recognised, existing file absent diagnostics produces no warning and unchanged SHA-256; invalid explicit values default with warning (Section 7). |
| Detect all-unknown condition | Resolved for the agreed scope: distinct designator threshold, default/alternate/disabled settings, known-type suppression, one warning per session, reset and original-log replay verified (Sections 7 and 9). Original EuroScope fault not confirmed. |
| Replay actual flights from issue #47 | Resolved: 13 original EGCC plans, 12 eligible and one pending; all 48 hypothetical evaluations and reference comparison, all final normal J result fields matched (Sections 9–10). |
| Repeated advisory text | Resolved: identical-result shortcut retained, exact displayed-detail grouping in differing-result path; isolated assertions and simulator console tests for subset and all four applicability passed (Section 10). |

### 11.3 Deferred additional coverage (non-blocking for colleague review)

| Follow-up | Current evidence and remaining work |
|---|---|
| Multi-airport/en-route host test W07 | Detector state is session-wide by code review; threshold, reset and single-airport host testing passed. Two-airport scenario prepared but not executed. W04 sixth-after-warning covered in isolated harness, not a separately injected host arrival. |
| Same-session unknown-to-known validation transition | Fingerprint includes engine type; known-first suppression and separate normal/unknown runs tested. Explicit same-flight transition within a live session remains untested. |
| Route alternatives with differing hypothetical outcomes | TLA FULL/SUMMARY tested; no unconditional hypothetical alternatives observed. Dedicated route-error alternative case remains. |
| Remaining INV edge cases | Common failure and mixed specific failures, red INV and recovery through OER to WRN/Passed verified. Four distinct failure codes as a separate isolated input, direct same-flight INV-to-unconditional-OK recovery and deliberate internal error injection remain untested. Existing ERR error paths unchanged by review. |
| Log Analyser compatibility and performance | Normal INFO result and DEBUG hypotheses inspected in plugin logs; dedicated analyser compatibility and performance benchmark not run. |
| User-facing release documentation | Original guide/PDF and changelog approved and committed; amend them for INC and common advisory RST, settle draft/PDF release preparation, and complete release notes and website updates before public release. |

The deferred items in the table have not been executed as additional tests and no new follow-up issues are claimed created. They may be scheduled separately; they do not block supplementary colleague review. Public release and merge remain subject to the repository's review and release process.

### 11.4 Step 7 — Supplementary PR #50 changes (24 and 30 December 2026)

#### Review rationale and production scope

The colleague identified that the same yellow WRN tag represented both a successful validation with advice and an inconclusive result. BAW7892 and SHT3R demonstrate the risk: genuine jet restriction failures remained inconclusive (appropriately not confirmed failures) when the engine type was unknown, but the original display did not distinguish that uncertainty from a successful advisory result. A separate amber INC tag was agreed.

The reviewer also identified the downgrade of a shared restriction advisory to WRN/Passed with the Restrictions field marked Not Checked where complete results differ. A common non-failing restriction advisory is now preserved only when every evaluation passes and the complete restriction field is identical. Additional warnings retain their engine applicability, and SUMMARY explains a Passed RST result on both known- and unknown-engine paths. Differing or subset-only restriction advice remains conditional.

The reviewed production change is confined to `src/analyzeFP.cpp`. No enum values, validation rules, configuration, SDK or server schema were changed. The original five observations and non-blocking deferred coverage remain as recorded above.

#### Test environment and build identification

All supplementary runs reused the 13-flight EGCC original-report replay scenario in the EuroScope simulator (Section 9), with 12 eligible plans and one pending without an assigned runway. Release | Win32, plugin v4.1.2, DLL version 4.1.2.0. All five startup logs identify `a00e5dcb54669146d98e4bfa5b5abda8a51b3e2c`, `dirty=true`; the source changes were tested before the supplementary source commit. The forced unknown value and synthetic advisories were temporary simulator instrumentation. They were not included in the final production-source regression or source commit.

| Phase | Run (UTC) | Test conditions | Result |
|---|---|---|---|
| 5A | 24 Dec 15:57:17 | Normal engine lookup, no synthetic advice | Pass |
| 5B-01 | 30 Dec 14:54:41 | Temporary row engine override to `?`, no synthetic advice | Pass |
| 5C | 30 Dec 15:08:19 | Forced unknown and four controlled advisory fixtures | Pass (logic and console output) |
| 5D | 30 Dec 15:15:41 | Actual engine lookup, temporary advisory fixtures retained | Pass |
| 6 | 30 Dec 15:24:05 | Both classes of temporary instrumentation removed; production source rebuilt | Pass |

#### Phase 5A — Known-engine regression

All 13 first-seen rows recorded actual engine type J. The 13 input records and all 39 INFO validation records (including initial OFF and loading PDG) match the 19 December final normal-DLL replay `vfpc-20261219183814.log` after excluding timestamps. No hypothetical engine evaluation, systemic warning or error/critical message. This verifies that the supplementary code does not alter the normal known-engine validation outcomes.

#### Phase 5B — Forced-unknown regression and INC display

Compared with `vfpc-20261219174352.log` (19 December Test B), all 13 logged input records and all 48 hypothetical DEBUG engine results are identical after excluding timestamps. All 39 INFO validation records match after the intended change of the four WRN/Inconclusive mnemonics to INC; no other logged result fields differ. One eight-distinct-designator warning (default threshold 5) appeared before EGCC scope activation; no error/critical messages.

| Callsign | P | T | J | E | Original consolidated tag | Current tag / status |
|---|---|---|---|---|---|---|
| EZY567 | RST | RST | OK! | RST | WRN | INC / Inconclusive |
| BAW7892 | OK! | OK! | RST | OK! | WRN | INC / Inconclusive |
| EZY9005 | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| EZY218 | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| BAW6AW | RST | RST | WRN | RST | WRN | INC / Inconclusive |
| EZY54PL | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| DLH121 | WRN | WRN | WRN | WRN | WRN | WRN / Passed |
| RYR613 | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| EZY4AD | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| VIR94JW | RST | RST | LVL | RST | INV | INV / Failed |
| EZY932 | OK! | OK! | OK! | OK! | OK! | OK! / Passed |
| SHT3R | OK! | OK! | RST | OK! | WRN | INC / Inconclusive |
| EIN2KY | — | — | — | — | PDG | PDG / Pending |

The departure-list screenshot visibly distinguishes amber INC (four), yellow WRN (one), red INV (one), green OK! (six) and pending PDG (one). The developer's SUMMARY output confirmed the heading “INC - Validation Inconclusive” and prefix “Validation:” for BAW7892 and BAW6AW. BAW6AW retains the J-specific XIDIL advice; EZY9005 retains OK! / All checks passed. No FULL INC transcript was supplied in this run; Inconclusive status is verified in INFO logs and the previously tested FULL reporting path remains in use.

#### Phase 5C — Common restriction advisory consolidation

The forced-unknown override remained in place. Four synthetic restriction/advisory fixtures were injected after normal validation of successful results. They deliberately exercise consolidation rather than airport restriction data. Server data and actual validator checks were not changed.

| Case | Fixture | Expected and observed result | Evidence |
|---|---|---|---|
| EZY9005 | Same restriction advisory on all four; J route full-detail differs to bypass identical-result shortcut | RST/Passed; Restrictions: Applies to all engine types; No Warnings | SUMMARY/FULL; P/T/J/E all RST/Passed |
| EZY218 | Same restriction advisory on all four; extra J-only general warning | RST/Passed; common restriction once and separate J-only warning | SUMMARY/FULL; P/T/J/E all RST/Passed |
| RYR613 | Different restriction advice for each engine type | WRN/Passed; no common restriction confirmed; four distinct correctly labelled details | SUMMARY/FULL; P/T/J/E all RST/Passed |
| EZY54PL | J-only restriction advisory | WRN/Passed; no common restriction confirmed; J-only detail | SUMMARY/FULL; P/T/E OK!, J RST (all Passed) |

Each of the four cases passed. Complete conditional advice is verified from supplied console text: the INFO log intentionally retains a concise summary field, not all full advisory strings. Comparison with Phase 5B shows all 13 input records unchanged; exactly four final INFO result records differ (the injected cases), and all records and hypothetical results for the nine non-targeted flight plans are unchanged. All 48 hypothetical evaluations were performed; the 13 changed hypothetical mnemonics are the intended advisory injections. A single eight-designator diagnostic; no error/critical messages. No departure-list screenshot was supplied for this run, so the unknown-engine RST/WRN tag colours were not independently observed in Phase 5C; presentation uses the existing tag colour logic exercised in Phases 5B and 5D.

#### Phase 5D — Known-engine advisory reporting

Removed only the forced-unknown override; retained the temporary fixtures. All 13 first-seen inputs recorded actual engine type J and match Phase 5A. The four targeted flights display amber RST/Passed; the non-targeted flights' INFO results match Phase 5A. The screenshot also shows real BAW7892 and SHT3R red RST/Failed and the ordinary WRN and LVL results.

- EZY9005 SUMMARY: “RST - Restrictions”; common restriction detail, no unnecessary warning.
- EZY218 SUMMARY: “RST - Restrictions”; common restriction detail, then separate J-only warning.
- Zero hypothetical evaluations, no systemic diagnostic and no warning/error/critical diagnostic log entries.

This confirms the known-engine SUMMARY reporting improvement without altering its validation checks. Synthetic fixture text is not production advisory data.

#### Phase 6 — Final production-source verification and normal replay

Both forms of temporary instrumentation were removed. At the repository root, `git grep -n -F "TEMPORARY TEST ONLY" -- src` and `git diff --check` returned no output. The inspected production diff was confined to `src/analyzeFP.cpp`, blob `256de137..b7e5d88d`, 76 insertions and 7 deletions. The full diff retained only the intended Step 7 changes with explanatory comments. Release | Win32 was rebuilt and the normal EGCC replay performed.

All 13 first-seen inputs (J) and all 39 INFO validation result records match both prior actual-J references, `vfpc-20261219183814.log` and `vfpc-20261224155717.log`, after excluding timestamps. There are zero hypothetical engine results, systemic warnings, temporary markers, diagnostic warning/error/critical entries; shutdown is orderly.

| Final result | Status | Callsigns | Count |
|---|---|---|---:|
| OK! | Passed | EZY567, EZY9005, EZY218, EZY54PL, RYR613, EZY4AD, EZY932 | 7 |
| WRN | Passed | BAW6AW, DLH121 | 2 |
| RST | Failed | BAW7892, SHT3R | 2 |
| LVL | Failed | VIR94JW | 1 |
| PDG | Pending | EIN2KY | 1 |

The developer provided the final screenshot matching these outcomes, then committed the reviewed production source with the stated commit message. Git log confirms `c07c81d1`. The final simulator log still has `dirty=true` at baseline `a00e5dcb`, as the build preceded the commit; no functional replay or clean-stamped startup at `c07c81d1` is asserted. The version identifier and final clean-source acceptance are recorded separately from the earlier clean-committed startup evidence in Section 11.1.

#### Evidence inventory

| Source | Detail (one-based log line numbers where applicable) |
|---|---|
| `vfpc-20261224155717.log` | Phase 5A: line 1 build identity; 41–101 first-seen inputs; 45–560 all 39 validation records; 561 revalidation; no hypothetical results. |
| `vfpc-20261230145441.log` | Phase 5B: line 1 build; 41–101 inputs; 106 systemic warning; 352–1227 hypothetical evaluations; 356–1233 final records; 1234 revalidation. |
| `image(20261230-145706).webp` and 14:54 console extracts | Phase 5B: visible INC/WRN/INV colour separation, SUMMARY explanation and conditional J-only advice. |
| `vfpc-20261230150819.log` and 15:08 console extracts | Phase 5C: line 1 build; 106 warning; 523–527 EZY218; 599–603 RYR613; 842–846 EZY54PL; 1066–1070 EZY9005; complete SUMMARY/FULL transcripts in console evidence. |
| `vfpc-20261230151541.log`, `image(20261230-151620).webp` and 15:15 console extracts | Phase 5D: inputs 41–101; results 45–560; screenshot distinguishes amber advisory RST and red failed RST; SUMMARY restrictions and separate warning. |
| Developer production diff/status output | Phase 6: only intended source changes, no temporary marker or whitespace error. |
| `vfpc-20261230152405.log` and `image(20261230-152506).webp` | Phase 6: line 1 build; inputs 41–101; results 45–560; line 561 revalidation; final 13-aircraft departure list. |
| Developer Git log | `c07c81d1` — Distinguish inconclusive validation and preserve common restriction advisories. |

**Supplementary acceptance conclusion (30 December 2026):** All five planned supplementary phases passed; no additional synthetic or simulator tests are planned for this PR. The existing deferred coverage in Section 11.3 remains explicitly untested and non-blocking for merge. The colleague's subsequent supplementary code review confirmed that the INC tag, preservation of common restriction advisories and improved SUMMARY reporting were implemented correctly. No code defects blocking merge were identified. The reviewer is satisfied for PR #50 to be merged once the remaining documentation corrections have been completed. The original aircraft-data configuration cause is still unconfirmed.

## 12. Handover checklist

- [x] Step 1 known-engine regression tests confirmed.
- [x] Step 2 unknown-engine diagnostic scenarios completed.
- [x] Proposed Step 3 isolated consolidation scenarios passed.
- [x] Step 3 GOSAM confirmed pass, OER and RTE Sweatbox results verified.
- [x] Step 3 TLA/N864 conditional-advisory and inconclusive Sweatbox results verified.
- [x] Step 3 recovery from OER and RTE verified.
- [x] Step 3 known-engine regression tests R01–R06 passed.
- [x] Additional Step 3 route-suggestion, same-session transition and Log Analyser checks explicitly documented as follow-up (Section 11.3).
- [x] Step 4a configuration parameter tests passed.
- [x] Step 4b isolated detector checks passed.
- [x] Step 4a backward compatibility repeated: diagnostics absent, effective threshold 5, no warnings, unchanged SHA-256, backup restored.
- [x] Step 4b single-airport host acceptance evidenced for W01–W06 and W08–W10, including default/alternate/disabled thresholds and known-type suppression.
- [x] W07 multi-airport host coverage and W04 separate host injection explicitly documented as follow-up (Section 11.3), not marked tested.
- [x] Temporary single-aircraft test override removed for Step 3 known-type regression build.
- [x] Targeted Step 5 INV Sweatbox acceptance and J-only regression passed.
- [x] Final Step 6 production diff reviewed; both temporary test modifications removed, normal Release DLL rebuilt.
- [x] Rebuild the final committed review build and record clean build identification (`754eafb4`, dirty=false).
- [x] Configuration threshold compatibility and all-unknown detection review resolved without additional production code changes.
- [x] Original issue #47 flight-plan replay: known-J reference and forced-unknown comparison passed; actual INV, mixed outcomes, advisory pass, pending and eight-designator diagnostic verified.
- [x] Repeated/shared advisory grouping tested (ten isolated assertions; common and subset applicability in SUMMARY/FULL).
- [x] Remaining INV edge cases explicitly documented as follow-up (Section 11.3), not marked tested.
- [x] Final regression with unmodified EuroScope engine types: all 13 input rows and complete logged result fields match Test A; zero hypothetical evaluations, systemic warnings or errors.
- [x] Additional logging/Log Analyser compatibility and performance work explicitly documented as follow-up.
- [x] Original User Guide/PDF and changelog updates approved, committed and pushed (`a00e5dcb`, `bb62423d`).
- [x] Update and approve the Markdown User Guide and changelog to reflect supplementary INC and common restriction advisory behaviour.
- [x] Resolve review PDF placement: remove the review PDF from the current tracked documentation and exclude locally generated documentation through `.gitignore`.
- [ ] Agree the release version, finalise the User Guide and changelog, and generate the final publication PDF.
- [ ] Prepare release notes and coordinate website guide updates (separate website repository and deployment at release time).
- [x] Record final build/commit identifier and test evidence (Sections 10–11).
- [x] Original final technical documentation committed (`eea4dd66`), branch pushed and [PR #50](https://github.com/VFPC/VFPC-next/pull/50) opened.
- [x] Original colleague review received; two supplementary design improvements agreed.
- [x] Phase 5A/5B known and unknown regression passed; INC tag and console presentation verified.
- [x] Phase 5C common/subset/differing restriction advisory tests passed in both console views.
- [x] Phase 5D known-engine amber RST SUMMARY reporting passed.
- [x] Phase 6 temporary instrumentation removed, final reviewed production source rebuilt and normal EGCC replay matched both references.
- [x] Supplementary production source committed as `c07c81d1`.
- [ ] Approve and commit the revised technical records; complete supplementary guide/PDF/changelog updates.
- [x] Revised technical records, Markdown User Guide and changelog approved.
- [x] Supplementary documentation committed as `dd35eefd`.
- [x] Integrate the latest main branch, resolve Markdown whitespace warnings and verify the strict MkDocs build.
- [x] Push the supplementary implementation and documentation changes to GitHub; reviewed branch revision `14db119a`.
- [x] Request and complete the colleague's supplementary independent code review.
- [x] Supplementary review confirms no code defects blocking merge.
- [x] Complete the final documentation changes identified by the supplementary independent review.
- [ ] Update the Release Readiness Tracker.
- [ ] Merge PR #50 following final repository checks.
- [ ] Complete separate release-readiness activities, including Issue #49 for the release carrying PR #48.

**Conclusion as at 18 December 2026:** The independent engine-type evaluations and four principal consolidated outcomes (unconditional pass, advisory pass, inconclusive, and specific confirmed failure) are verified in Sweatbox. The generic all-failed ERR outcome had been verified only in the isolated Step 3 harness at this date. The false RST has been eliminated in both TLA tests while retaining the conditional jet advisory and identifying inconclusive validation. The GOSAM tests preserve valid results and confirmed route and direction failures. Recovery from both independent errors is verified. All six known-engine-type regression scenarios are verified with type J, including recovery from three failures, without invoking the hypothetical path. All eight configuration tests and isolated detector checks are reported passed. Additional diagnostics/transition and Log Analyser checks, host warning tests and final regression testing are outstanding. The cause of the original user's unknown engine types remains unconfirmed.

**Update as at 19 December 2026:** The previously proposed generic ERR has been replaced by red INV, while common specific failures remain preferred. The new result and recovery sequence were verified in both console views (INV) and in the logs; an unconditional OK! and actual J regression were also verified. The subsequent compatibility test confirmed absent optional configuration without a warning or rewrite, and controlled detector tests confirmed threshold, deduplication, reset, repeat suppression and mixed-type suppression. Remaining acceptance and review work is explicitly listed above; the issue is not yet ready for handover or release.

**Further update, 19 December 2026:** The original EGCC report has been replayed using 13 original flight plans. All 12 eligible hypothetical J evaluations matched the normal DLL reference; the consolidated results retained confirmed passes and uncertainty appropriately and produced INV for VIR94JW. One systemic warning reported all eight distinct unknown aircraft designators. The original root cause remains unconfirmed; advisory grouping and final acceptance are still outstanding.

**Final Step 6 update, 19 December 2026:** All five colleague review observations are addressed and the core host acceptance and final known-engine regression passed. The Step 6 test log was captured before its production commit; the grouping code was subsequently committed as `ed7e2f27`, and the original clean committed review startup was verified (Section 11.1).

**Handover conclusion, 19 December 2026:** The agreed functional testing is complete. Clean committed Release startup at 18:55:15 shows `754eafb4f3dec220ec7e3725bc24e95ea730ee1c` and `dirty=false`. All five observations are addressed with recorded evidence. Additional coverage and public-release work are explicitly documented in Section 11.3 and are not asserted complete. The original final documentation was subsequently committed as `eea4dd66` and pushed, with PR #50 opened and the colleague review received. That review prompted Step 7 (Section 11.4).

**Current handover conclusion:** All agreed original and supplementary functional and regression tests have passed. The supplementary production source is committed as `c07c81d1`, and the associated documentation revisions were committed as `dd35eefd`. The supplementary independent review of branch revision `14db119a` is complete, with no code defects blocking merge. The revised technical records, Markdown User Guide and changelog have been approved. Following the final documentation corrections, PR #50 is ready for repository integration through the agreed merge process. The Release Readiness Tracker must be updated to reflect the completed review and subsequent merge. Deferred test coverage remains explicitly documented and is not claimed to have passed. Configuration migration/versioning under Issue #49, release version selection, the final publication PDF, website documentation and release notes remain separate release-readiness activities. Approval to merge PR #50 does not constitute approval for public release.
