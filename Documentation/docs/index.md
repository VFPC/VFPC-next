# VFPC Guide

vFPC is a EuroScope plugin for UK VATSIM that checks filed IFR departure flight
plans against the available validation data and shows the result directly in
the Departure List.

!!! note "Note"
    Use current EuroScope UK sector files and the VATSIM UK Controller Pack
    before using vFPC.

## Updates in 4.1.2

vFPC uses EuroScope's airport-level **DEP** selections in Runway Activity
to determine which departure airports are in scope for automatic IFR
validation. Controllers can select multiple airports. This replaces
controller callsign and UKCP coverage filtering. See
[Controller Scope](using-vfpc.md#controller-scope) for setup.

Exit-point diagnostics distinguish known prohibited exits from unidentified
exits, and warn when a permitted exit is extracted but not explicitly filed.
Existing validation failures retain priority over the warning. See
[Exit Point Diagnostics and Warnings](using-vfpc.md#exit-point-diagnostics-and-warnings)
for the SUMMARY and FULL messages.

## Unreleased changes (Issue #47)

The next release introduces handling of unknown engine types reported by
EuroScope without assuming that the aircraft is a jet. vFPC evaluates the
possible engine types, reports amber **INC** when validity cannot be
confirmed, and reports red **INV** when all possible types fail without a
common specific failure code. Common restriction advisories retain amber
**RST**; general or conditional advice is shown as **WRN** when applicable.
A session-level aircraft-data diagnostic also helps identify potential
configuration issues.
See [Unknown Engine Types](validation-results.md#unknown-engine-types) and
[All Aircraft Engine Types Are Unknown](troubleshooting.md#all-aircraft-engine-types-are-unknown).

## Guide Version

The published User Guide PDF covers **vFPC 4.1.2**. The unreleased
changes described above apply to the proposed next release, not to the
published 4.1.2 DLL. The release version and date will be confirmed before
publication.

## PDF User Guide

- [Published User Guide for vFPC 4.1.2 (PDF)](downloads/vFPC-User-Guide-v4.1.2.pdf)
- [Archived User Guide for vFPC 4.1.0 (PDF)](downloads/vFPC-User-Guide-v4.1.0.pdf)
- [Archived User Guide for vFPC 4.0.0 (PDF)](downloads/vFPC-User-Guide-v4.0.0.pdf)

## Guides

- [Installation and Configuration](installation.md) - installing and configuring vFPC.
- [Using vFPC](using-vfpc.md) - normal operation, sector-controller setup and validation results.
- [Validation Reference](validation-results.md) - result codes and how to interpret them.
- [Troubleshooting and Limitations](troubleshooting.md) - common problems and known limitations.
- [Reporting an Issue](reporting-issues.md) - getting support and reporting issues.

!!! warning "Controller Responsibility"
    vFPC is a controller aid, not a clearance engine. Validation results do not
    replace current procedures, local instructions or controller judgement.
