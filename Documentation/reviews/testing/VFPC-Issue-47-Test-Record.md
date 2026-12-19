# Issue #47 – Unknown engine types: test record

**Issue:** [#47 – Investigate unknown engine types returned by EuroScope and their impact on flight plan validation](https://github.com/VFPC/VFPC-next/issues/47)  
**Branch:** `47-investigate-unknown-engine-types-returned-by-euroscope-and-their-impact-on-flight-plan-validation`  
**Baseline:** `acdafdc3` – Use installed vFPC version in HTTP User-Agent (#48)  
**Test date:** 18 December 2026 (UTC)  
**Overall status:** In progress; not yet ready for release.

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
| 4 | Warn of a potential systemic EuroScope configuration issue | Pending |
| 5 | Final regression tests and documentation | Pending |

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

### Intended final result

| Hypothetical evaluations | Tag | Validation status |
|---|---|---|
| All pass, without warnings | OK! | Passed |
| All pass, with conditional advisories | WRN | Passed |
| Some pass and others fail | WRN | Inconclusive |
| All fail with a common confirmed check failure | Applicable error code | Failed |
| All fail, no common confirmed check failure | ERR | Failed |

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
| C07 | All types fail different checks; generic ERR | Pass |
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
| S12 | Review vFPC Log Analyser compatibility with `Inconclusive` and generic ERR | Correct classification, or follow-up issue | Pending |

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

Implementation and tests pending. The warning should identify the possibility of an aircraft data/configuration problem, not assert that EuroScope configuration is definitely at fault.

| ID | Proposed scenario | Expected behaviour |
|---|---|---|
| W01 | One unknown flight or a small sample | No systemic configuration warning |
| W02 | Mixed known and unknown engine types | No all-unknown warning |
| W03 | All observed engine types unknown across the agreed sample threshold | One clear configuration warning in console and log |
| W04 | Continued polling of the same flights | No repeated warning spam |
| W05 | Multiple flights sharing the same aircraft designator | Do not mistake repeated aircraft types for sufficient independent evidence |
| W06 | Session reconnect / warning recovery | Verify reset and re-arm behaviour once agreed |
| W07 | Multi-airport or en-route controller scope | Verify appropriate sampling and no duplicate warning |

The threshold, sampling scope and warning reset behaviour are to be confirmed when Step 4 is designed. A threshold of five distinct aircraft designators has been discussed as a possible starting point, not a completed requirement.

## 8. Final release and PR checklist

- [x] Step 1 known-engine regression tests confirmed.
- [x] Step 2 unknown-engine diagnostic scenarios completed.
- [x] Proposed Step 3 isolated consolidation scenarios passed.
- [x] Step 3 GOSAM confirmed pass, OER and RTE Sweatbox results verified.
- [x] Step 3 TLA/N864 conditional-advisory and inconclusive Sweatbox results verified.
- [x] Step 3 recovery from OER and RTE verified.
- [x] Step 3 known-engine regression tests R01–R06 passed.
- [ ] Additional Step 3 route-suggestion, same-session transition and Log Analyser checks completed or tracked for follow-up.
- [ ] Step 4 configuration warning implemented and tested.
- [x] Temporary single-aircraft test override removed for Step 3 known-type regression build.
- [ ] Verify all temporary test code is removed and final production DLL rebuilt after Step 4.
- [ ] Final regression testing with unmodified EuroScope engine types.
- [ ] Review logging, performance and vFPC Log Analyser compatibility.
- [ ] Update user-facing validation-result and troubleshooting documentation, changelog and release notes as applicable.
- [ ] Record final build/commit identifier and test evidence.
- [ ] Link this test record in the PR description and reference issue #47.

**Conclusion as at 18 December 2026:** The independent engine-type evaluations and all five principal consolidated outcomes are verified in Sweatbox. The false RST has been eliminated in both TLA tests while retaining the conditional jet advisory and identifying inconclusive validation. The GOSAM tests preserve valid results and confirmed route and direction failures. Recovery from both independent errors is verified. All six known-engine-type regression scenarios are verified with type J, including recovery from three failures, without invoking the hypothetical path. Additional diagnostics/transition and Log Analyser checks, systemic warning tests and final regression testing are outstanding. The cause of the original user's unknown engine types remains unconfirmed.
