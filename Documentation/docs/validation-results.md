# Validation Reference

vFPC displays a short validation code in the **FPL** column of the EuroScope
Departure List. The code provides a quick indication of the validation status
of the flight plan.

This page explains the validation colours and result codes used by vFPC.
For information about viewing Summary and Full validation results, see
[Using vFPC](using-vfpc.md).


## How Validation Works

When an IFR flight plan is ready for validation, vFPC checks the filed
information against the data available for the departure airport.

The diagram below provides a simplified overview of the validation process.
Individual checks may depend on the results of earlier checks.

![Validation Flowchart](images/validation-flow.svg){.vfpc-screenshot .vfpc-screenshot--50percent}

*Figure 6: Simplified vFPC validation process.*{.vfpc-caption}

The validation data is primarily generated from the NATS Standard Route Document (SRD) and may also include airport-specific operational rules and local procedures.

## Result Colours

The colour of the FPL column provides the quickest indication of the validation status.

| Colour    | Meaning                                                                                          |
| --------- | ------------------------------------------------------------------------------------------------ |
| <span class="vfpc-colour vfpc-colour--green"></span>Green | Flight plan validated successfully. |
| <span class="vfpc-colour vfpc-colour--yellow"></span>Yellow | Validation is pending or advisory information is available. |
| <span class="vfpc-colour vfpc-colour--amber"></span>Amber | A level, odd/even or suffix issue, a passed restriction advisory, or an inconclusive result requiring review. |
| <span class="vfpc-colour vfpc-colour--red"></span>Red | Validation failure or internal plugin error. Controller attention required. |
| <span class="vfpc-colour vfpc-colour--grey"></span>Grey | Flight plan is not currently being validated (for example VFR traffic or validation disabled). |
| <span class="vfpc-colour vfpc-colour--cyan"></span>Cyan | Controller override has been applied. |

!!! note
    The exact colours used are configurable within the vFPC configuration file. The colours shown above represent the default behaviour.

## Result Codes

The following table provides a quick reference to the result codes displayed
in the **FPL** column. More detailed information about each result is provided
below.

| Code | Meaning |
| --- | --- |
| <span class="vfpc-tag vfpc-tag--green">OK!</span> | All validation checks passed |
| <span class="vfpc-tag vfpc-tag--yellow">WRN</span> | Validation passed with advice |
| <span class="vfpc-tag vfpc-tag--amber">INC</span> | Validation inconclusive; actual engine type must be confirmed |
| <span class="vfpc-tag vfpc-tag--yellow">PDG</span> | Validation is pending |
| <span class="vfpc-tag vfpc-tag--grey">VFR</span> | VFR flight plan — not validated |
| <span class="vfpc-tag vfpc-tag--grey">OFF</span> | Outside selected controller scope, checks disabled, or EuroScope disconnected |
| <span class="vfpc-tag vfpc-tag--cyan">OVR</span> | Controller override applied |
| <span class="vfpc-tag vfpc-tag--red">SID</span> | SID validation failed |
| <span class="vfpc-tag vfpc-tag--red">DST</span> | Destination validation failed |
| <span class="vfpc-tag vfpc-tag--red">XIT</span> | Exit-point validation failed |
| <span class="vfpc-tag vfpc-tag--red">RTE</span> | Route validation failed |
| <span class="vfpc-tag vfpc-tag--amber">LVL</span> | Flight-level validation failed |
| <span class="vfpc-tag vfpc-tag--amber">OER</span> | Odd/even flight level validation failed |
| <span class="vfpc-tag vfpc-tag--amber">SFX</span> | SID suffix validation failed |
| <span class="vfpc-tag vfpc-tag--red">RST</span> | SID or route restriction caused validation to fail |
| <span class="vfpc-tag vfpc-tag--amber">RST</span> | Validation passed with a SID or route restriction advisory |
| <span class="vfpc-tag vfpc-tag--red">BAN</span> | Applicable route or SID ban triggered |
| <span class="vfpc-tag vfpc-tag--red">SYN</span> | Flight plan syntax validation failed |
| <span class="vfpc-tag vfpc-tag--red">INV</span> | Invalid flight plan for all possible engine types; no common specific failure code established |
| <span class="vfpc-tag vfpc-tag--red">ERR</span> | Plugin/internal error |

---

<span class="vfpc-tag vfpc-tag--green">OK!</span> indicates that all applicable
validation checks have passed.

No further vFPC action is required.

---

<span class="vfpc-tag vfpc-tag--yellow">WRN</span> indicates that the flight
plan passed validation with advisory information.

Review **Show Checks (SUMMARY)** for the reason and **Show Checks (FULL)**
for the status and individual details. If advice relates to an unknown engine
type, observe the stated applicability rather than assuming it applies to
every engine type.

One warning condition
is a permitted exit point that appears in EuroScope's extracted waypoint list
but is absent from the filed route. The exit-point check passes in this case.

If another check fails, its failure code takes priority over WRN. The warning
remains available under **Warnings** in **Show Checks (FULL)**. See
[Exit Point Diagnostics and Warnings](using-vfpc.md#exit-point-diagnostics-and-warnings)
for examples.

---

<span class="vfpc-tag vfpc-tag--amber">INC</span> indicates that validation
is inconclusive: some possible engine types pass and others fail. The
validation is complete, but validity cannot be confirmed without knowing
the actual engine type.

Select **Show Checks (SUMMARY)** to review the possible outcomes and any
conditional advice, or **Show Checks (FULL)** to view the detailed checks
and **Status: Inconclusive**. Confirm the actual engine type and review the
applicable restrictions. INC is neither a passed result nor a confirmed
failure, and is distinct from PDG (waiting for validation information).
See [Unknown Engine Types](#unknown-engine-types).

---

<span class="vfpc-tag vfpc-tag--yellow">PDG</span> indicates that validation
is pending.

This is normally a temporary condition while vFPC is waiting for information
required to validate the flight plan, for example:

- Airport validation data is still loading.
- A departure runway has not yet been assigned.

Validation will proceed when the required information becomes available.

---

<span class="vfpc-tag vfpc-tag--grey">VFR</span> indicates that the flight
plan is VFR.

vFPC validates IFR departure flight plans only. VFR flight plans are therefore
not validated.

---

<span class="vfpc-tag vfpc-tag--grey">OFF</span> indicates that the flight is
outside the selected controller scope, checks have been disabled using
**Toggle Checks**, or EuroScope is disconnected.

For a scope exclusion, use **Show Checks (SUMMARY)** or **Show Checks (FULL)**
to read the origin/scope explanation. Only when advised by the vFPC team, use
`.vfpc scope` to inspect the selected
airports. Selecting **Toggle Checks** does not bring an excluded airport into scope.

If checks were explicitly disabled, select **Toggle Checks** again to re-enable
them. An in-scope VFR flight is reported as VFR rather than OFF.

---

<span class="vfpc-tag vfpc-tag--cyan">OVR</span> indicates that the controller
has applied an override to the validation status displayed in the **FPL**
column using **Toggle Override**.

The override does not change the filed flight plan or the underlying
validation result.

Select **Toggle Override** again to remove the override.

---

<span class="vfpc-tag vfpc-tag--red">SID</span> indicates that the flight
plan has failed SID validation.

Review the Summary result for details of the SID validation failure.

---

<span class="vfpc-tag vfpc-tag--red">DST</span> indicates that the destination
has failed validation against the applicable route requirements.

Review the Summary result for details of the destination validation failure.

---

<span class="vfpc-tag vfpc-tag--red">XIT</span> indicates that the exit point
has failed validation against the applicable route requirements.

SUMMARY distinguishes a known exit point that is not permitted for the filed
departure from a case where no known exit point was identified. FULL may list
constraint-supported alternative departures; their order does not imply
preference. No alternative is listed when the data does not support one.

A permitted exit that is extracted but absent from the filed route is a
warning, not an XIT failure. See
[Exit Point Diagnostics and Warnings](using-vfpc.md#exit-point-diagnostics-and-warnings)
for the messages and how to review them.

---

<span class="vfpc-tag vfpc-tag--red">RTE</span> indicates that the filed route
has failed validation against the applicable route requirements.

Review the Summary result for details of the route validation failure.

Suggested routes and mismatch explanations are limited to constraints that
survived the earlier checks and meet the requested level and odd/even rules.
Suggestions also respect applicable SID restrictions, including aircraft type,
suffix, EOBT and prohibitions. Duplicate alternatives are omitted; vFPC does
not widen the suggestion set to routes already rejected by those checks.

These suggestions help explain an RTE result. They do not change the filed
flight plan or replace the controller's assessment of the complete route and
current procedures.

---

<span class="vfpc-tag vfpc-tag--amber">LVL</span> indicates that the requested
flight level has failed validation against the requirements for
the applicable route.

Review the Summary result for details of the flight level validation failure.

---

<span class="vfpc-tag vfpc-tag--amber">OER</span> indicates that the requested
flight level has failed the odd/even flight level requirements for
the applicable route.

Review the Summary result for details of the odd/even validation failure.

---

<span class="vfpc-tag vfpc-tag--amber">SFX</span> indicates that the SID suffix
has failed validation against the requirements for the applicable route.

Review the Summary result for details of the SID suffix validation failure.

---

<span class="vfpc-tag vfpc-tag--red">RST</span> or
<span class="vfpc-tag vfpc-tag--amber">RST</span> indicates that a SID or route
restriction applies to the flight plan.

- <span class="vfpc-tag vfpc-tag--red">Red RST</span> indicates that the restriction
  has caused validation to fail (**Status: Failed**).
- <span class="vfpc-tag vfpc-tag--amber">Amber RST</span> indicates that the
  restriction is advisory (**Status: Passed**).

Review **Show Checks (SUMMARY)** for details of the applicable restriction
and any additional warnings. If engine type is unknown and all four possible
types pass with the same restriction advisory, amber RST is retained. Advice
that differs between engine types is reported conditionally instead of being
presented as a confirmed common restriction.

---

<span class="vfpc-tag vfpc-tag--red">BAN</span> indicates that the flight plan
has triggered an applicable route or SID ban.

Review the Summary result for details of the applicable ban.

---

<span class="vfpc-tag vfpc-tag--red">SYN</span> indicates that the flight plan
has failed syntax validation.

Review the Summary result for details of the syntax validation failure.

---

<span class="vfpc-tag vfpc-tag--red">INV</span> indicates a confirmed invalid
flight plan: all four possible engine-type evaluations have failed, but no
common specific failure code can be established.

Review **Show Checks (SUMMARY)** for the per-engine results and **Show Checks
(FULL)** for the validation details. This is a failed validation, not an
internal plugin error. If a specific failure is confirmed across all four
assumptions, the relevant existing code is retained instead of INV.

---

<span class="vfpc-tag vfpc-tag--red">ERR</span> indicates an internal/plugin
error. It is not a verdict that the filed flight plan is invalid.

Review the Summary result for further information. If the cause is not clear,
refer to [Troubleshooting and Limitations](troubleshooting.md).


## Unknown Engine Types

EuroScope normally supplies the aircraft engine type. If it reports an
unknown type (`?`), vFPC independently checks the flight plan under the four
possible assumptions: **P** (piston), **T** (turboprop or turboshaft),
**J** (jet) and **E** (electric). The filed aircraft designation is unchanged.

| Outcomes of the possible engine-type checks | Consolidated FPL result |
| --- | --- |
| All pass without advice | **OK!** — Passed |
| All pass with the same confirmed restriction advisory | **RST** (amber) — Passed |
| All pass with other shared or conditional advice | **WRN** (yellow) — Passed |
| Some pass, some fail | **INC** (amber) — Inconclusive |
| All fail with a confirmed common failure and specific code | Existing failure code (e.g. **LVL**, **OER** or **RST**) — Failed |
| All fail with no common specific failure code | **INV** — Failed |
| An evaluation is pending | **PDG** — Pending |

When the complete results agree, vFPC retains the common result without an
extra unknown-engine message. Where results differ, the message may include
the outcome under each assumption. Identical advice is shown once, with the
applicable engine types identified. A common restriction advisory is retained
under Restrictions; any other conditional advice is shown under Warnings. A
check not reached because of an earlier failure is not treated as passed.
FULL may report that no common result could be confirmed.

Examples:

- `P=OK!, T=OK!, J=RST, E=OK!` gives **INC / Inconclusive** if the jet
  restriction result is a failure.
- `P=OER, T=OER, J=RST, E=OER` gives **INV / Failed** where no common
  specific failure can be established.
- If all four engine types pass with the same restriction advisory, the
  result is **RST (amber) / Passed**. SUMMARY explains the restriction
  and lists any additional conditional warning separately.

![Simulator example showing INC, WRN, INV and OK! in the departure list](images/Issue47-Unknown-Engine-Results.webp){.vfpc-screenshot .vfpc-screenshot--wide}

*Figure 7: Simulator example with unknown engine types. Amber INC distinguishes inconclusive results from yellow WRN (passed with advice) and red INV (confirmed invalid).*{.vfpc-caption}

Confirm the actual engine type and review the applicable restrictions and
route before deciding what action to take. Hypothetical engine-type results
do not determine the actual aircraft classification. Route alternatives from
one assumption are not unconditional recommendations.

!!! warning "Controller Responsibility"
    vFPC is an advisory validation tool designed to assist controllers.

    Controllers remain responsible for applying current procedures, local
    instructions, SRD requirements, SID restrictions, level capping
    requirements and the semicircular rule.

    An **OK!** result should not be used as a substitute for operational
    knowledge and judgement.
