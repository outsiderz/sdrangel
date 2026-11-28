# SDRangel fork maintenance

This public fork tracks upstream SDRangel while keeping local changes separate.
No upstream pull request is being opened at this stage.

## Branches

- `master`: upstream tracking branch; keep free of fork-specific commits.
- `develop`: integrated fork changes.
- `fix/*`, `feature/*`: separately reviewable changes based on the tested upstream revision.
- `maintenance/fork-ci`: proposed fork documentation and CI, isolated from the tested code.

## Tested integration checkpoint

- Upstream base: `af7092a632dd8d44264b04e65e9797ab263c8281`
- Integrated commit: `447a83c567467bfd80f08d42c1eb20a7b30ebaac`
- Source tree: `83365e4c26764a5b7b026cb0a45fcfcbd4b1363d`

The local Fedora 45 x86_64 validation used GCC 16.2.1, CMake 4.3.0, Qt 5, Ninja and Release configuration. The configured build completed 4103 tasks; 11 selected binaries passed dynamic-link checks. LTO and Perseus were disabled; the latter requires CMake compatibility work in its external dependency. Other optional hardware dependencies were unavailable. This is not a claim of a complete platform or hardware compatibility test.

## Changes

1. SoapySDR device settings persistence and initialization.
2. DRM REST API settings handling.
3. Spectrum REST API settings validation.
4. FT8/SSB filter-index validation.
5. FT8/SSB REST API field mapping.
6. FT8 band preset synchronization.
7. RigCTL Hamlib compatibility and connection lifecycle.
8. SSB latency with AGC bypass.
9. FT4/FT8 decoder thread lifetime.
10. Persistent WSJT-X-compatible FT4/FT8 UDP decode export (receive-only).

The UDP export branch includes the filter-index validation patch for clean application; independent functional compatibility is not yet established.

## Validation scope

Earlier v8.2.0 local tests included 24 audio regression cycles, 12 matching A/B comparisons, 90 Release stress cycles, 36 instrumented stress cycles, and 10 successful ASan/LSan/UBSan processes. The receive-only export was exercised with GridTracker2. These are historical local results, not hosted CI results. ThreadSanitizer is incomplete; external libraries were not fully instrumented. The anonymized standalone test fixtures still need a repeatable build and rerun. Runtime validation of the upstream-based candidate and independent branch builds remain open.

## CI and releases

Start with inexpensive source checks, then validate an isolated Linux build. Retain the upstream workflows; review their triggers and permissions before enabling them on the fork. Fedora packaging, artifact verification and release publishing are separate future steps. Do not publish local configurations, recordings, credentials or private diagnostic logs. Do not create upstream PRs or release tags automatically.

Use explicit fork remotes for publishing. Do not rebase or force-push the tested integration checkpoint without a separately agreed migration plan.
