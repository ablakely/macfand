# Changelog

## 2.0.0 — 2026-12-31

Compared with the 1.x stable line:

- Capability-based discovery of legacy and modern applesmc hwmon fan controls, validated per-fan limits and device identity, and controlled firmware handoff.
- Validated profiles/configuration, allocation and startup error handling, independent sensor groups, fail-hot handling of unavailable mapped sensors, emergency latch, adjustable polling, temperature hysteresis and target ramping.
- Optional system D-Bus API 1 with cached status, fan/sensor validity and age, history, capabilities, diagnostic events, named profiles and Polkit-authorized volatile profile selection/reload. The daemon continues cooling independently of D-Bus.
- Explicit external hwmon and power-supply temperature providers with ambiguity checks and runtime-aware GPU observation.
- Optional separate `macctl` 0.1.0 client and documented interface; no dependency on a desktop client or maccontrold.
- Staged source and AUR install improvements, generated systemd service, preserved administrator configuration, and no automatic activation during installation.
- Enumerate sparse temperatures by actual hwmon attributes instead of stopping at index 100; reject incomplete or oversized internal inventories and reserve slots for configured external channels. Verbose logging is append-only, uses one temperature formatter and prints unavailable values as N/A.
- Synthetic regression fixtures for profiles, control interfaces, error paths, D-Bus/client lifecycle and staged packaging.

Known limitations and qualification evidence are in [the release audit](docs/release-2.0.0.md). The MacPro6,1 sensor-index truncation correction passes synthetic fixtures; the full local regression suite passed and initial operation was verified on MacBookPro11,5. GitHub Actions was unavailable; the maintainer accepted local evidence and deferred MacPro6,1 physical follow-up. Independent per-model thermal qualification is still required. macsmc_hwmon/T2 support is not included.

## 1.2 — 2025-09-11

Previous stable release: merged PRs #11, #15 and #16, and corrected AUR packaging. See the [v1.2 release](https://github.com/ablakely/macfand/releases/tag/v1.2) for historical notes and attribution.
