# Troubleshooting and Limitations

This page covers common issues that may prevent vFPC from validating a flight
plan or displaying the expected result.

For information about individual validation result codes, see the
[Validation Reference](validation-results.md).

## vFPC Does Not Appear in the Departure List

Check that:

- `VFPC.dll` has been loaded in EuroScope.
- The **VFPC/VFPC** tag item has been added to the Departure List.
- The **FPL** column is visible.

If necessary, repeat the configuration steps in
[Installation and Configuration](installation.md).

## A Flight Plan Is Not Being Validated

vFPC validates IFR departure flight plans for airports within the current controller scope.

A flight plan may not be validated if:

- The flight plan is VFR.
- A departure runway has not yet been assigned.
- Validation checks have been disabled using **Toggle Checks**.
- The departure airport is outside the current controller scope.
- The airport's DEP flag is not selected in Runway Activity, or Runway Activity could not be read.
- The required airport validation data is not available.

The code displayed in the **FPL** column may provide more information. See the
[Validation Reference](validation-results.md).

## Validation Remains Pending

A **PDG** result indicates that vFPC is waiting for information required to
perform validation.

This may occur while airport validation data is loading or when a departure
runway has not yet been assigned.

If **PDG** remains displayed after the required information is available,
select **Show Checks (SUMMARY)** or **Show Checks (FULL)** and review the
information displayed in the EuroScope message area.

## An Unexpected Validation Result Is Displayed

If a result does not appear to agree with the filed flight plan:

1. Select **Show Checks (SUMMARY)**.
2. If necessary, select **Show Checks (FULL)** for the individual validation checks.
3. Compare the result with the applicable UK procedures and the filed flight plan.

If the result still appears incorrect, see [Reporting an Issue](reporting-issues.md).

## An INC Result Is Displayed

An amber **INC** means the validation is complete, but the flight plan passes
under some engine-type assumptions and fails under others.

1. Select **Show Checks (SUMMARY)** to see the possible outcomes.
2. Confirm the actual engine type and review the applicable route and
   restriction information; **Show Checks (FULL)** provides more detail.
3. If many aircraft have unknown types, check the configuration guidance
   below and report the issue if it persists.

INC is distinct from yellow WRN (passed with advice), amber RST (passed with
a restriction advisory) and red INV (all possible engine types fail, without
a common specific failure code). It is not a plugin error and does not mean
validation is still loading.

## An Exit Warning Is Not Shown in the FPL Code

An existing validation failure takes priority over **WRN**. Select
**Show Checks (FULL)** and review **Warnings**. A permitted exit can be absent
from the filed route while the FPL code reports a separate failure, such as
**OER**.

## An Exit Is Missing from the Filed Route

EuroScope can extract a permitted intermediate waypoint that is not explicitly
filed. In that case vFPC passes the exit-point check and records a warning.
Review the filed route and the extracted waypoint list; do not interpret the
warning alone as an XIT failure.

If no known exit is identified in the extracted list, vFPC instead reports
**XIT**. Deleting a waypoint from the filed route does not guarantee that it
will remain in EuroScope's extracted list. See
[Exit Point Diagnostics and Warnings](using-vfpc.md#exit-point-diagnostics-and-warnings).

## All Aircraft Engine Types Are Unknown

vFPC may automatically display a message in the EuroScope message area, for
example:

> EuroScope has returned an unknown engine type for all 5 distinct aircraft designators sampled. This may indicate an aircraft data configuration issue. Please check that ICAO_Aircraft.txt is correctly configured.

The warning is generated at most once per connected session when the configured
threshold is reached and EuroScope has not yet reported a known engine type.
It counts distinct usable aircraft designators, not individual flights. The
reported count may exceed the threshold. If a known type is observed before
notification, the warning is suppressed for the rest of that session. The
diagnostic resets on disconnect.

This is an indication of a possible aircraft-data configuration issue, not
proof that `ICAO_Aircraft.txt` is misconfigured or that vFPC is broken.

- Check that the EuroScope aircraft data file `ICAO_Aircraft.txt` is present
  and correctly configured for your active profile and controller pack.
- Use **Show Checks (SUMMARY)** or **Show Checks (FULL)** to inspect individual
  flight-plan results. The session warning does not change their validation.
- If the warning persists, include the vFPC log and the warning text when
  [reporting an issue](reporting-issues.md).

The default threshold is five distinct aircraft designators. See
[Optional Engine-Type Diagnostic Setting](installation.md#optional-engine-type-diagnostic-setting)
for configuration. Disabling this warning does not disable unknown-engine
validation.

## Known Issues

The cause of the reported EuroScope session returning unknown engine types
for all aircraft remains unconfirmed. vFPC accounts for unknown engine types
and provides the diagnostic described above.

Issues that have been resolved are documented in the release notes.

## Known Limitations

vFPC is designed to validate IFR departure flight plans against the available vFPC validation data. It does not validate VFR flight plans.

Validation is dependent on the coverage and accuracy of the available validation data. A successful validation does not remove the controller's responsibility to ensure that a flight plan and clearance are appropriate.
