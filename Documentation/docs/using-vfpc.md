# Using vFPC

Once installed and configured, vFPC operates automatically while you are
controlling. Validation results are displayed in the **FPL** column of the
EuroScope Departure List.

## Normal Operation

vFPC validates IFR departure flight plans for the airports selected within
the current controller scope, using each flight's origin-airport data.

A flight plan is normally validated when:

- A new IFR flight plan is detected.
- A relevant part of an existing flight plan is changed.
- Updated validation data is loaded.

VFR flight plans are not validated.

!!! note
    vFPC requires a departure runway to be assigned before flight plan
    validation can take place.

## Controller Scope

vFPC checks eligible IFR departures from airports selected as departure-active
in EuroScope’s Runway Activity. Airport selection applies regardless of
controller callsign or position, and you can select more than one airport.

1. Connect to EuroScope.
2. In **Runway Activity**, enable the airport-level **DEP** selection for each
   departure airport you want vFPC to review.
3. Ensure each flight has an assigned departure runway. Each eligible flight is
   checked using its own origin airport's validation data.

The airport-level DEP selection matters: selecting runway departure symbols
alone, or making an arrival-only selection, does not select the airport for
departure validation. An airport appearing in the Departure List does not
automatically put it in vFPC scope. Local DEL, GND and TWR positions must also
select their airport's DEP flag.

vFPC does not filter selections by UKCP coverage or determine operational
responsibility. A selected airport is in scope even if another controller is
responsible for it. IFR flights outside the selected scope display **OFF**.
In-scope IFR flights waiting for airport data or their own assigned departure
runway display **PDG**. vFPC requires an assigned runway but does not check
whether that individual runway is active.

### Support Commands - vFPC Team Advice Only

These commands are for troubleshooting only. Use them only when advised by the
vFPC team; they are not required for normal setup or operation.

- `.vfpc scope` displays the selected airports and selection explanation.
- `.vfpc scope reload` refreshes the Runway Activity selection without changing
  the airport data source or EuroScope settings.

If Runway Activity cannot be read, validation pauses rather than using a partial
selection. Saving the Runway Activity dialog requests an immediate scan. vFPC
also checks periodically for changes made without the dialog, such as priming.

## The FPL Column

The **FPL** column within the Departure List displays a short code indicating the current validation result.

![vFPC validation results in the EuroScope Departure List](images/Departure-List-Tags.png){.vfpc-screenshot .vfpc-screenshot--50percent}

*Figure 4: vFPC validation results in the EuroScope Departure List.*{ .vfpc-caption }

For example:

- <span class="vfpc-tag vfpc-tag--green">OK!</span> — the flight plan passed validation.
- <span class="vfpc-tag vfpc-tag--yellow">WRN</span> — the flight plan passed validation with advisory information.
- <span class="vfpc-tag vfpc-tag--amber">INC</span> — validation is inconclusive; the actual engine type must be confirmed.
- <span class="vfpc-tag vfpc-tag--amber">RST</span> — a restriction advisory applies; validation passed. Red RST means a restriction caused validation to fail.
- <span class="vfpc-tag vfpc-tag--red">RTE</span> — the route requires attention.
- <span class="vfpc-tag vfpc-tag--red">INV</span> — the flight plan fails validation for every possible engine type; no common specific failure code can be established.
- <span class="vfpc-tag vfpc-tag--yellow">PDG</span> — validation is pending.
- <span class="vfpc-tag vfpc-tag--grey">VFR</span> — the flight plan is VFR and is not validated.
- <span class="vfpc-tag vfpc-tag--grey">OFF</span> — the flight is outside the selected controller scope, checks are disabled, or EuroScope is disconnected.
- <span class="vfpc-tag vfpc-tag--cyan">OVR</span> — a controller override has been applied.

The code is intended to provide a quick indication only. See the
[Validation Reference](validation-results.md) for a full explanation of
each result.

## Using the FPL Column

The **FPL** column is also used to access vFPC functions.

### Left-click — vFPC Options

Left-click the **FPL** result for a flight plan to open the vFPC options menu.

As shown in **Figure 5**, the menu provides four options:

- **Show Checks (SUMMARY)**
- **Show Checks (FULL)**
- **Toggle Override**
- **Toggle Checks**

The purpose and use of each option are described in the following sections.

![vFPC Options menu](images/Departure-List-Popup-Menu.png){ .vfpc-screenshot .vfpc-screenshot--wide }

*Figure 5: vFPC options available from the Departure List.*{ .vfpc-caption }

### Right-click — SRD Search

Right-click the **FPL** result to open **SRD Search** using the UK Controller
Plugin.

This provides quick access to the applicable Standard Route Document
information when reviewing a flight plan.

## Viewing Validation Results

More detailed information about a validation result can be displayed in the
EuroScope message window by selecting **Show Checks (SUMMARY)** or
**Show Checks (FULL)** from the menu shown in **Figure 5**.

### Show Checks (SUMMARY)

**SUMMARY** displays the principal validation result together with a short
explanation. This will normally provide sufficient information to understand
the result and any required action. For an amber RST result, SUMMARY explains
the applicable restriction advisory and reports any additional warnings
separately.

### Show Checks (FULL)

**FULL** displays the individual checks performed by vFPC and their results.
Use this when more detail is required or when investigating an unexpected
validation result.

!!! note
    Validation details are displayed in the EuroScope message window only
    when **Show Checks (SUMMARY)** or **Show Checks (FULL)** is selected.
    The separate session-level warning about unknown engine types may be
    displayed automatically; see [Troubleshooting](troubleshooting.md#all-aircraft-engine-types-are-unknown).

## Exit Point Diagnostics and Warnings

vFPC distinguishes the route explicitly filed in the flight plan from
EuroScope's extracted waypoint list. The extracted list can include intermediate
waypoints that are not written individually in the filed route, for example
along an airway.

Exit-point validation uses the extracted waypoint list and the departure
airport's constraints. Route validation remains a separate check of the
normalized filed route. Finding an exit in the extracted list does not by
itself establish that the point is permitted for the filed departure or that
all other route requirements have passed.

### XIT for an Exit Point Failure

When a known exit point is not permitted for the filed departure, **SUMMARY**
identifies the point and departure. For example:

> ALOTI not permitted via BPK

**FULL** explains the failure and lists other departures only when supported
by the airport's exit-point constraints. For example:

> ALOTI is not a permitted exit point for the filed BPK departure. ALOTI is permitted via UMLAT or ULTIB departures.

The alternative departures are an unordered list; their order does not indicate
preference or priority. Exit-point advice does not establish that the complete
flight plan would pass every other check via an alternative departure. Review
the applicable route and procedures before making a change.

If no known exit is identified, **SUMMARY** displays:

> No known exit point identified

**FULL** explains that no known exit was identified in the extracted waypoint
list for the filed departure. This differs from a known point that is not
permitted for that departure. Later checks may be reported as not checked
because exit-point validation failed.

### WRN for a Permitted Exit Missing from the Filed Route

When an exit is permitted for the filed departure and appears in the extracted
waypoint list but is not explicitly included in the filed route, the exit-point
check passes and vFPC records a warning. If there is no higher-priority failure,
the FPL column displays **WRN**.

Example **SUMMARY**:

> ALOTI absent from filed route

Example **FULL** warning:

> ALOTI is a permitted exit point for the filed departure and appears in EuroScope's extracted waypoint list, but is not explicitly included in the filed route.

This warning is not an XIT failure. Review the filed route and EuroScope's
interpretation rather than treating the warning alone as proof of an invalid
route. The actual identified exit point is used in the message.

### A Failure Takes Priority over WRN

An existing validation failure retains its FPL code when the missing-filed-exit
warning also applies. For example, **OER** remains displayed for an odd/even
level failure even if a permitted exit is absent from the filed route.

Select **Show Checks (FULL)** and review **Warnings** to see the warning
alongside the failure. SUMMARY normally explains the principal failure rather
than displaying every warning. No additional unsolicited console messages are
generated for these exit diagnostics; use Show Checks to request the details.

## Unknown Engine Types

If EuroScope cannot provide the engine type, vFPC checks the flight plan
under four possible engine-type assumptions. It does not alter the filed
aircraft type or assume the aircraft is a jet. Aircraft-specific rules
continue to apply.

Use the result code and **Show Checks (SUMMARY)** to distinguish the outcomes:

- Amber **INC** means the checks are complete, but some possible engine
  types pass and others fail. Confirm the actual engine type; do not treat
  INC as an accepted or rejected flight plan.
- Yellow **WRN** means validation passed with advice. Check any engine-type
  conditions before acting on that advice.
- Amber **RST** means validation passed with a restriction advisory. A
  restriction advisory confirmed for all engine types is retained, and
  other warnings are displayed separately.
- Red **INV** means no possible engine type passes and no common specific
  failure code can be established. It is not a plugin error.

**Show Checks (FULL)** gives individual check details and overall status.
See the [Validation Reference](validation-results.md#unknown-engine-types)
for the possible outcomes.

## Toggle Override

**Toggle Override** allows the controller to override the validation status displayed in the **FPL** column.

An override does not change the filed flight plan or the underlying validation result. The **FPL** column displays **OVR** to indicate that a controller override has been applied.

Select **Toggle Override** again to remove the override.

## Toggle Checks

**Toggle Checks** disables validation for the selected flight plan. The
**FPL** column displays **OFF** while validation is disabled.

Select **Toggle Checks** again to re-enable validation.

This can be useful where vFPC validation is not appropriate for a particular
flight plan.

## When a Flight Plan Does Not Validate

A result other than **OK!** does not necessarily mean that the flight plan
should simply be rejected or changed.

1. Review the code displayed in the **FPL** column.
2. Select **Show Checks (SUMMARY)** to view the reason.
3. If further information is required, select **Show Checks (FULL)**.
4. Compare the result with the applicable procedures and current flight plan.
5. Take the appropriate controller action.

If vFPC does not behave as expected, see
[Troubleshooting and Limitations](troubleshooting.md).

!!! warning "Controller Responsibility"
    vFPC is a controller aid. Validation results should be considered alongside
    current procedures and the controller's own assessment of the flight plan.
