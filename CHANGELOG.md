# Changelog

This document records significant changes in released versions and planned updates to vFPC.

## Unreleased

The next release version and date have not yet been agreed. Changes from
[Issue #44](https://github.com/VFPC/VFPC-next/issues/44) have been merged.
[Issue #47](https://github.com/VFPC/VFPC-next/issues/47) changes in
[PR #50](https://github.com/VFPC/VFPC-next/pull/50) have completed the agreed
original and supplementary testing. Independent review of the supplementary
code changes is complete, with no code issues blocking merge. The final
documentation changes have been completed; merge remains pending.

### Added

- A new red `INV` (Invalid Flight Plan) result when a flight plan fails
  validation under every possible engine type but no common specific failure
  code can be established. `ERR` remains reserved for plugin/internal errors.
  ([Issue #47](https://github.com/VFPC/VFPC-next/issues/47))
- A new amber `INC` (Validation Inconclusive) result when an unknown
  engine type prevents confirmation of flight plan validity. This is
  distinct from yellow `WRN` (passed with advice), red `INV` (confirmed
  invalid without a common specific failure code) and `PDG` (pending).
- A session-level diagnostic when EuroScope returns unknown engine types for
  at least five distinct usable aircraft designators (by default) and no known
  engine type has been observed before the warning is issued. The message
  recommends checking `ICAO_Aircraft.txt`; it indicates a possible aircraft
  data configuration issue, not a confirmed cause. At most one warning is
  issued per connected session, with the diagnostic reset on disconnect.
- The optional `diagnostics.unknown_engine_type_warning_threshold` setting in
  `vfpc_config.json`. The default is 5; setting it to 0 disables only the
  session-level warning, not unknown-engine flight-plan validation.

### Fixed

- Flight plans with an unknown engine type (`?`) are now evaluated against
  each supported engine type (P, T, J and E), without guessing the actual
  engine type or bypassing engine-dependent restrictions.
  ([Issue #47](https://github.com/VFPC/VFPC-next/issues/47))
  - If every evaluation passes without advice, the result is `OK!`.
  - If every evaluation passes with an identical common restriction
    advisory, the result retains amber `RST` with status Passed.
  - If every evaluation passes with other shared or conditional advice,
    the result is yellow `WRN` with status Passed.
  - If some evaluations pass and others fail, the result is amber `INC`
    with status Inconclusive.
  - If every evaluation fails, a common specific failure code is retained
    when confirmed; otherwise the result is `INV` with status Failed.
  - Pending validation remains `PDG`. Identical complete results retain
    their original result.
- Identical advisory messages across hypothetical engine types are
  consolidated in SUMMARY and FULL. Each distinct advisory is reported once,
  identifying the applicable engine types or stating that it applies to all.
  Common restriction advice is retained separately rather than repeated in
  the general warnings.
- SUMMARY now explains a passed amber `RST` result, including any additional
  general or conditional warnings, for both known and unknown engine types.

### Changed

- The HTTP User-Agent now uses the installed vFPC version automatically
  rather than a hard-coded version. The configurable
  `curl.user_agent_template` supports version substitution.
  ([Issue #44](https://github.com/VFPC/VFPC-next/issues/44),
  [PR #48](https://github.com/VFPC/VFPC-next/pull/48))
- The updated Markdown User Guide explains the new INC and INV results,
  yellow WRN advisory passes, amber RST advisory passes versus red RST
  failures, unknown-engine diagnostics and the optional diagnostic
  configuration setting. The final publication PDF will be generated
  once the release version has been agreed.
- The unused Material for MkDocs dependency and obsolete root configuration
  have been removed in the separate merged
  [PR #51](https://github.com/VFPC/VFPC-next/pull/51). The active User Guide
  retains the standard MkDocs theme; the associated Dependabot alert was
  marked fixed.

### Compatibility and status

- The normal validation checks for known engine types are unchanged.
  SUMMARY reporting of a passed restriction advisory is improved.
- Existing valid configuration files without the new diagnostics section or
  threshold setting use the default of 5 without issuing a missing-setting
  warning or rewriting the file. Invalid explicit diagnostic values produce
  a non-fatal configuration warning and use the default.
- Existing configuration files missing the User-Agent template use the
  built-in default with a configuration warning. The wider upgrade strategy
  for configuration files is tracked separately.
- The broader configuration migration and versioning work
  ([Issue #49](https://github.com/VFPC/VFPC-next/issues/49)) is separate and
  is not included in these changes. It remains a release-readiness dependency
  for the next release carrying the already-merged User-Agent change (#48).
- The agreed Issue #47 original and supplementary functional and regression
  testing is complete, including replay of the original reported flight
  plans and targeted advisory tests. The supplementary implementation was
  committed as `c07c81d1`; temporary test instrumentation was removed.
  Supplementary independent review is complete and the revised User Guide,
  implementation record and test record have been approved. The final
  documentation changes have been completed; PR integration remains pending.
  Release notes, version selection and publication remain separate
  release-readiness activities.
- vFPC remains a 32-bit (x86) EuroScope plugin.

## 4.1.2 - 23-11-2026

### Changed

- vFPC now uses the airport-level **DEP** selections in EuroScope’s Runway
  Activity to determine which airports are in scope for automatic IFR
  departure validation. This replaces controller callsign and UKCP coverage
  filtering. Multiple airports can be selected.
- Thanks to Ben Walker for the implementation ([PR #42](https://github.com/VFPC/VFPC-next/pull/42)).

## 4.1.1 - 16-11-2026

### Fixed

- Controller scope resolves relief callsigns such as `EGSS__GND` and local
  mentor callsigns such as `EGSS_M_GND` through their base UKCP position when
  no exact mapping exists. Exact mappings retain priority, sector identifiers
  are preserved, and local scope still requires one matching airport.

## 4.1.0 - 15-11-2026

### Added

- Sector-controller support for recognised APP and CTR positions: review IFR
  departures from multiple departure-active Runway Activity airports within the
  position's configured UKCP coverage.
- Explicit controller-scope explanations, observer review scope and UKCP lookup
  status and reload commands for support use.
- A warning when a permitted exit point appears in EuroScope's extracted
  waypoint list but is absent from the filed route.

### Fixed

- Route suggestions and mismatch explanations now use only constraints that
  survived earlier validation checks and meet the requested level and odd/even
  requirements. Broad fallback suggestions were removed and duplicate route
  alternatives are omitted.
- Suggested routes and expected-route explanations now respect applicable SID
  restrictions, including aircraft type, SID suffix, EOBT and prohibitions,
  while preserving existing filed-flight validation behaviour.
- Validation results produced after airport data becomes available are now
  stored and logged consistently. Revalidation handles errors per flight and
  records completion/error counts.
- Flights awaiting a departure runway reuse unchanged pending results instead
  of repeatedly attempting validation on tag callbacks. Assigning a runway or
  publishing airport data still triggers the appropriate revalidation.
- Changed flight-plan details are logged, and validation-result messages and
  duplicate suppression include the requested flight level (RFL). User-reported
  Sweatbox verification of FL230 -> FL370 -> FL350 recorded each change, including
  OER -> OER, with no duplicate entries in the supplied log.
- Out-of-scope flights retain OFF reporting and the scope explanation in cached
  results, logs, SUMMARY and FULL instead of being reported as VFR.

### Changed

- Exit-point diagnostics distinguish a known exit prohibited for the filed
  departure from a case where no known exit is identified. Alternative departures
  are shown only where supported by the applicable exit-point constraints.
- Existing hard validation failures retain priority over WRN; the warning remains
  visible in Show Checks (FULL).
- The User Guide now explains sector-controller setup, coverage limits, exit-point
  messages and warning priority, with a clearer vector validation diagram.

- Startup logs identify the public version, DLL revision, build configuration,
  Git commit and dirty-source state to help distinguish the build in use.
- Airport-data diagnostics record load duration, JSON memory use/capacity and
  snapshot publication, replacement and release. Shutdown stops and joins workers,
  releases snapshots and flushes logging in a controlled order.
- Background-worker messages are queued for delivery from host callbacks, with
  bounded draining and shutdown/discard handling. Multi-airport data remains
  isolated by flight origin, and obsolete load results are rejected.
- Updated download/release-host and support links, build instructions and guide
  documentation. Scope troubleshooting commands are documented for use on advice
  from the vFPC team.

### Compatibility and status

- vFPC remains a 32-bit EuroScope plugin. Sector support reviews departure flight
  plans; it does not validate aircraft progress through an en-route sector.
- Public version: `4.1.0`. Windows DLL version: `4.1.0.0`.
- If the plugin fails to load due to missing Microsoft C++ runtime files, install
  the x86 runtime linked in the User Guide.
- The MATCH/UTFAV even-level constraint remains an unresolved constraint-data
  investigation. No change to its odd/even requirement is included in v4.1.0.

## 4.0.0.0 - 11-10-2026

vFPC 4 represents a substantial rewrite of the previous vFPC implementation, with a new architecture designed to improve validation, reliability and maintainability.

### Added

- Flight plan tracking and automatic revalidation when relevant flight plan information changes.
- Airport-specific validation data loading and management.
- Improved validation result reporting, including support for multiple validation failures.
- Additional diagnostic and logging capabilities.
- Configuration validation with warnings for unrecognised settings.
- Version information embedded consistently in the plugin and Windows DLL resources.
- Source build documentation and third-party software notices.

### Changed

- Reworked the flight plan validation architecture.
- Reworked SID selection and restriction processing.
- Improved route, exit point, flight level, odd/even level and restriction validation.
- Improved handling of time, aircraft type, engine type and SID suffix restrictions.
- Improved route normalisation before validation.
- Improved handling of VFR and flight plans outside the active airport.
- Validation is deferred until a departure runway has been assigned.
- Improved plugin state handling when connecting to or disconnecting from EuroScope.
- Improved error handling when processing configuration and validation data.
- Third-party C++ dependencies are managed through vcpkg.

### Compatibility

- vFPC remains a 32-bit (x86) plugin for EuroScope.
- vFPC 4 supersedes the previous vFPC 3.x implementation.
