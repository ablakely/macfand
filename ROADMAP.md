# Macfand and MacControl Roadmap

## Current checkpoint

Branch: `dev-applesmc-hwmon-safety`; checkpoint `33caa2f` is pushed. Current working changes return `EX_TEMPFAIL` for competing-controller/process-table failures and set `RestartPreventExitStatus=75` in the systemd unit. Analyzer build, full synthetic suite, staged install/uninstall, and daemon sanitizer tests pass. `master` is unchanged.

**Safety boundary:** qualification is synthetic only. `mbpfan` remains the physical fan controller. Macfand has not been started against real fan sysfs, no kernel/firmware/boot state was changed, and Radeon power was not touched.

Startup now scans `/proc/*/comm` for `mbpfan`, `macfanctld`, `macfan`, `fancontrol`, and `thinkfan`; it refuses to continue if any are present or if `/proc` cannot be inspected. It fails closed on read/permission/directory iteration errors while treating `ENOENT`/`ESRCH` for a vanished process as a normal race. Synthetic process-table fixtures assert this happens before any fan mode/target writes and lock cleanup occurs. This is a startup guard, not an ownership lock shared with those daemons; a competing process could launch after the scan, so the independent physical qualification ownership gate remains required.

**Builds:** clean D-Bus-enabled build with `-Wall -Wextra -fanalyzer` and the full `sh tests/run-all.sh` suite passed after the current changes on 2026-12-12, ending with `all macfand regression tests PASS`; staged install/uninstall and synthetic daemon deadline tests also passed. The compiler/analyzer emitted no warnings. Optional `make WITH_DBUS=0` passed previously and remains part of staged installation qualification. Profile/config, hwmon, private D-Bus (including short authorization timeout), and daemon/bus restart/deadline suites pass ASan/UBSan (`ASAN_OPTIONS=detect_leaks=0`); the expanded config/profile tests were rerun under ASan/UBSan after adding malformed sensor-group cases. LeakSanitizer is disabled because it faults in this host environment. `cppcheck`, `clang`, and `scan-build` are not installed.

**Profile/config coverage:** missing, malformed, empty and unsupported profiles; path traversal; long paths/strings; invalid top-level config; MacPro5,1 profile behavior; and thermal-history retention defaults, explicit disable, bounded count and invalid-value fallback. Fan sensor groups reject duplicate IDs, overlong keys, scalar groups, non-string elements, missing/empty groups without average mode, and lists beyond `MAX_TARGETS`; empty groups remain valid with all-sensor averaging. Strict bounded key copying prevents silent identity truncation. Tests cover config and profile parser behavior; every shipped machine profile parses. Normal and ASan/UBSan profile suites pass. Failure paths return errors and clean profile/discovery allocations.

Read-only model detection requires Apple DMI vendor data and a recognized product-family string; absent, malformed, non-Apple, or overlong values remain unavailable. `GetStatus` exposes DMI `model_id` separately from the configured `profile_model_id`; synthetic DMI fixtures and private-bus status assertions pass normally and under ASan/UBSan.

Top-level config parse failures now return an invalid `mfdconfig` result rather than terminating inside the parser. Foreground startup rejects it, cleans the owned PID lock, and returns failure. The synthetic daemon fixture verifies malformed config, missing profile, and no-sensor startup rejection all remove the PID file; tests run normally and under ASan/UBSan. Allocation failure of either startup object exits before instance lock acquisition, and each injected failure is exercised by the same synthetic fixture.

Profile allocation failures are injected at each allocation in `read_profile`; the loader returns cleanly and can load the same profile on the next call. Both daemon-init allocations are independently failed through a test-only calloc wrapper; startup exits before creating the PID lock or touching the synthetic hardware tree. Both hwmon discovery allocations are independently failed and checked for complete cleanup. A malformed HUP reload restores the fixture fan to firmware mode and removes the held PID lock. Profile and complete synthetic daemon/bus lifecycle tests pass normally and under ASan/UBSan (`detect_leaks=0`).

Normal shutdown now uses the same cleanup path as rejected startup, releasing sensor/fan arrays, profile allocations, model ID, and lock file after attempting firmware restoration. Synthetic SIGTERM/reload tests verify the lock and fan mode; lifecycle qualification passes with ASan/UBSan. LeakSanitizer remains unavailable in this runtime.

**Hardware fixtures:** legacy `fanN_output`/`fanN_manual` and modern `fanN_target`/`pwmN_enable`; unrelated hwmon candidate; sparse sensor indices; invalid and disappearing sensors; invalid curves and limits; emergency max target; rampdown deadband/step and temperature hysteresis; target and mode attribute disappearance after discovery; injected read/write `EINTR`, short sensor read chunks and positive short target writes; injected sensor `EIO`; open/write failure (`/dev/full`); multiple-fan partial acquisition; restoration failure; already-manual discovery; external mode change; and no usable sensors. Interrupted reads/writes retry; short read chunks are accumulated; positive short writes fail safely and roll back. Sensor `EIO` invalidates the observation and forces maximum cooling. Failed target writes restore automatic mode when the fixture permits. Failed restoration is reported and ownership remains marked. Fixtures do not emulate all kernel-specific sysfs errors.

Fan-control failure state is explicit: acquisition, mode-validation, or target-write failure sets `control_fault`; a firmware rollback preserves the diagnostic; a later successful controlled write clears it. A restoration failure also sets the flag. Legacy and modern synthetic tests assert these transitions; private D-Bus tests verify status and transition-signal visibility. No physical fan control was used.

Sensor freshness handling retains the timestamp of the last good sample when the latest read fails. This preserves a useful stale age for diagnostics while marking the reading invalid; thermal control treats invalid/missing sensor groups as emergency maximum on that same pass. No stale-data grace period is enabled. Unit and D-Bus tests distinguish an invalid sensor with an old valid sample from one that has never been valid.

Discovery fixtures now also cover unreadable temperature input and read-only fan control attributes via file permissions. The discovery suite passes with the invoking user unprivileged relative to those temporary fixture modes; this host test still does not reproduce sysfs-specific permission behavior.

Thermal policy accepts `config.temp_hysteresis` in the bounded range 0–10 °C; out-of-range values are ignored and tested. It retains the last accepted ordinary control temperature while fluctuations stay inside the configured deadband; movement beyond it updates the interpolated target. Optional `config.rampup_step` limits ordinary requested-target increases per polling cycle; default zero preserves immediate increases. Critical/unavailable sensor overrides bypass ramp-up and ramp-down smoothing and use the discovered hardware maximum immediately. Named profile transformations use the validated curve and discovered min/max RPM: quiet interpolates 25% toward hardware minimum, balanced/configured preserve the curve, performance interpolates 25% toward its validated upper target, and maximum-cooling requests discovered hardware maximum immediately. The hwmon suite asserts that critical or unavailable sensor data overrides all named profiles, while an explicitly selected maximum-cooling profile alone does not mark a thermal emergency. A two-fan synthetic case now verifies independent sensor groups and curve targets (CPU sensor 65 C -> 4000 RPM; GPU sensor 55 C -> 1667 RPM with fixture limits); hottest-of-group aggregation remains conservative. Legacy and modern synthetic fixtures pass these policies under normal and ASan/UBSan builds. These policies have synthetic qualification only; physical thermal response remains unqualified.

**D-Bus:** version/status/capabilities/fan/fan-sensor/sensor/history/profile methods and `ThermalStateChanged` are exercised over a private bus. `GetFanSensors` reports each cached configured fan/sensor mapping and latest validity; a sensor disappearing is visible without any extra sysfs read from the D-Bus callback. The signal reports emergency state, coarse health (`healthy`, `emergency`, `sensor-unavailable`, `fan-control-fault`), and active profile only when values change. Tests cover profile transitions and emergency, recovery, and synthetic fan-fault notifications, signatures, malformed/unknown calls, bounded profile IDs with stable `InvalidArgument`, duplicate name/process ownership, concurrent and serial traffic, PolicyKit allow/deny, unsupported profiles, caller disconnect during delayed authorization, four pending profile changes per sender and eight daemon-wide (excess returns `Busy`), authority timeout and authority absence returning `AuthorizationUnavailable`, read-only status availability without Polkit, recovery after timeout, bus absent at startup, bus restart/re-registration, and shutdown restoration. Normal and ASan/UBSan builds pass for both normal and shortened test timeouts. Four continuous clients issue calls while six repeated one-second synthetic cooling writes are measured; three runs observed maximum intervals of 1.002–1.007 seconds on this host, below the 2-second fixture bound. This is evidence for the tested case, not a worst-case latency guarantee. Authorization uses an asynchronous 30-second Polkit call and five-second-bounded caller check; the action policy is installed only by the D-Bus build. No desktop Polkit agent flow was exercised.

The private daemon fixture also sends SIGHUP during active control, confirms D-Bus ownership returns under the same PID, verifies a competing process remains rejected through re-exec, and checks clean PID-file removal on shutdown. This passes normally and under ASan/UBSan.

`GetHistory` reads an in-memory ring with a hard 60-sample maximum; config controls retention (0 disables it). Samples are added once per control calculation and returned oldest first. Synthetic tests verify valid/invalid values, emergency state, ring wraparound, configured retention and invalid retention fallback. History is volatile.

**Packaging:** PKGBUILD syntax, policy XML parsing, default/no-D-Bus staged `/usr` installs and uninstall are checked under temporary DESTDIR by `tests/run-install.sh`. It verifies the executable, `/etc/macfand.conf`, systemd unit type, ExecStart, HUP reload, restart behavior, machine profiles, and Polkit action; uninstall removes package-owned executable/unit/policy while preserving config and profiles. No host package files were installed or systemd units activated. Profile path is `/usr/share/macfand/machines`; AUR backup behavior is preserved. The Makefile source-install default is now `/usr` rather than `/usr/local`.

`sh tests/run-all.sh` now runs the profile/config, synthetic DMI, legacy/modern hwmon, discovery/allocation-failure, private D-Bus, daemon/bus restart and deadline, and staged installation suites. Full unified run passed on 2026-12-12, including ASan/UBSan variants with `ASAN_OPTIONS=detect_leaks=0`, and ended with `all macfand regression tests PASS`. This is synthetic qualification; it neither accessed nor modified physical fan controls. README documents the runner and sanitizer invocation.

**Remaining qualification limits:** physical fan bounds/thermal response, actual Polkit desktop authorization, authorization timeout and eight-request saturation, precise control-loop jitter across repeated periods, complete sysfs permission/error emulation, and SIGKILL/power-loss restoration cannot be qualified by current fixtures. [The physical qualification procedure](docs/physical-qualification.md) is prepared; actual activation still needs separate approval.

## Issue review

- [#19](https://github.com/ablakely/macfand/issues/19): the report describes a Linux 7.3 conversion/relocation and specifically says resolving `/sys/class/hwmon/hwmonN/device` lands at the platform node while attributes remain on the hwmon chip directory. The current upstream `applesmc.c` source still contains the legacy interface; the conversion is documented by the [kernel patch discussion](https://lkml.iu.edu/hypermail/linux/kernel/2607.1/08004.html) and may be present in downstream kernels. The implementation retains the hwmon chip path and detects legacy or modern attributes by capability and mode semantics, never kernel version. In the modern ABI, `fanN_output` becomes `fanN_target`, `fanN_manual` becomes `pwmN_enable`, and `fanN_safe` remains an extra attribute; values are automatic=2/manual=1. Synthetic tests cover both layouts, unrelated hwmon candidates, failure modes and restoration.
- [#20 / PR](https://github.com/ablakely/macfand/pull/20): the PR reports a MacPro7,1 test on a downstream Linux 7.3.3 kernel. Current upstream [`macsmc-hwmon.c`](https://github.com/torvalds/linux/blob/master/drivers/hwmon/macsmc-hwmon.c) documents an Apple Silicon SMC driver; its fan writer validates SMC min/max, enters manual mode with mode key 1 for an in-range target, and returns to automatic using target zero/mode key zero. Those semantics differ from applesmc `pwmN_enable` and must not share a control path. The PR's T2 compatibility claim is not independently established by the current upstream driver source. Its external-sensor identity and label parsing need redesign before considering a separate backend; T2 support remains unimplemented and unqualified.

PR #20 diff review: useful candidates are hottest-sensor policy, explicit validity, target clamping from actual min/max, gradual rampdown with immediate rampup, and config backup. Do not transplant code wholesale: its external sensor registry is process-global and capped, uses `atoi` for sysfs values (accepts malformed input), and directly polls arbitrary hwmon sensors such as `amdgpu:junction` without runtime-suspend awareness; that can violate the no-wake requirement. Its label parsing assumes a parenthesized SMC key; add strict parser tests if this backend is pursued. Its `release_fans` writes target zero for macsmc (correct per driver) but legacy applesmc control release must continue to use legacy manual mode. No T2 physical qualification is supplied for this host.

Driver references reviewed on 2026-12-12: [current upstream applesmc source](https://raw.githubusercontent.com/torvalds/linux/master/drivers/hwmon/applesmc.c), [applesmc ABI conversion patch discussion](https://lkml.iu.edu/hypermail/linux/kernel/2607.1/08004.html), and [current upstream macsmc-hwmon source](https://raw.githubusercontent.com/torvalds/linux/master/drivers/hwmon/macsmc-hwmon.c). The patch discussion and issue describe a downstream modern applesmc layout; current upstream source remains legacy. Interface support therefore remains capability-based. Sources do not substitute for per-device qualification.
- [#4](https://github.com/ablakely/macfand/issues/4): historical MacPro5,1 profile-load crash. Audit current profile allocation/parsing and add malformed/missing profile tests.
- Older closed issues include #2/#3 systemd executable path, #5 negative RPM conversion, #15 sensor count overflow, and #16 `(null)` config values. Preserve those fixes and add regression coverage where relevant.

## Phase 1: macfand safety and qualification

- Audit allocation, config validation/reload, model profile selection, bounds, sensor freshness/disappearance, partial writes, shutdown and service lifecycle.
- Expand synthetic hwmon fixtures and failure injection. Add warning-clean, sanitizer, and static-analysis runs where available.
- Verify legacy `fanN_output`/`fanN_manual` and modern `fanN_target`/`pwmN_enable` semantics by attributes and driver source, not kernel version.
- Discovery and sensor-scan failures now propagate to main for cleanup. Remaining control-layer process exits and concurrent signal/lifecycle behavior still need audit.
- Validate fan bounds from hardware; never guess limits.
- Keep emergency policy explicit: maximum cooling only when the control path and bounds are validated; otherwise return to firmware control where possible.
- Physical qualification remains blocked pending a separate procedure and explicit activation authorization.

## Phase 2: thermal policy

Multiple sensor groups, independent fans, freshness/plausibility, interpolation, hysteresis, acceleration/deceleration limits, emergency override, per-model limits, profiles (Apple automatic, Quiet, Balanced, Performance, Maximum cooling), logging and history. Quiet must not override safety. Preserve firmware CPU/GPU thermal protections; do not wake runtime-suspended GPUs for monitoring.

## Phase 3: macfand D-Bus

Operational API: `org.maccontrol.Macfand1` at `/org/maccontrol/Macfand1`; version/status, capabilities, fan/sensor observations, profile discovery and validated profile selection. The daemon remains sole fan writer. The private suite validates signatures, duplicate ownership, malformed/unknown methods, allow/deny, caller disconnection, serial/concurrent traffic and service reconnect. The synthetic daemon qualifies bus unavailable at startup, recovery/restart, duplicate process ownership, and target progress under 8,000 calls. D-Bus dispatch is bounded; three-second target-progress bound is fixture-specific, not a worst-case guarantee. Polkit action XML is installed with the D-Bus build; no policy agent or physical authorization flow was exercised.

## Phase 4: MacControl integration

Detailed component contracts and bootstrap plans are in [maccontrol-integration.md](maccontrol-integration.md).

Keep components modular:

- `macfand`: standalone thermal daemon.
- `maccontrold`: privileged platform service coordinating Linux graphics, CPU/power, battery, display/backlight, inventory and diagnostics interfaces; no driver reimplementation.
- `macctl`: unprivileged unified CLI communicating with responsible services, explicit unsupported-capability errors, human and versioned JSON output.
- `mac-applet`: separate GTK app/repository; Xorg/i3, tray, HiDPI, capability-aware; no direct sysfs writes and never root.
- `mac-overview`: separate optional userspace app/repository; i3 IPC, Xorg/Picom, Touchégg; previews/animations constrained by X11 and measured on Intel Iris Pro.
- `linux-crackbook`: separately maintained kernel project; do not modify or depend on it for ordinary macfand operation.

Do not create remote repositories without owner authorization. Prepare bootstrap plans in this repository. Do not force Radeon runtime PM, alter GMUX/PCI power, or power off Radeon. Graphics policies are only exposed when supported. Prefer UPower, logind, switcheroo-control and standard kernel interfaces. Never write undocumented SMC keys.

## Phase 5: CLI contract

Commands proposed in the owner roadmap (`status`, `info`, sensors, diagnostics; fan/GPU/power/battery/display/keyboard/overview operations) are contracts, not guarantees of capability. Status needs no sudo; mutations go through authorized services; session controls remain per-user.

## Phase 6: applet plan

GTK control panel/tray with Overview, Cooling, Graphics, CPU/Power, Battery, Display, Keyboard/Trackpad/Gestures, Hardware and Diagnostics pages. Native theme, Retina scaling, low idle use, capability-aware controls, history and classic system-profiler-inspired inventory. macfand must never depend on it.

## Phase 7: overview plan

i3 IPC workspace map preserving tiling layouts, selection/search/drag, hidden-workspace cached previews, floating/scratchpad and multi-monitor handling. Investigate XComposite/XDamage/Picom composition; document unmapped-window limits. Smooth 60 Hz at Retina is a target requiring measurement, not a qualification claim. Integrate with Touchégg without replacing i3/Picom or requiring Radeon. Provide cancellation and reduced motion.

## Phase 8: packaging

Preserve `macfand-git`; audit PKGBUILD backup behavior, standard `/usr` paths, service lifecycle, config/profile ownership and upgrades. Plan independent packages `macfand`, `maccontrold`, `macctl`, `mac-applet`, `mac-overview`, `linux-crackbook`, and headers. Future signed Arch repositories must remain optional; macfand builds on standard Linux. Debian and other distro packaging follow later.

## Next tasks

1. The signed Arch repository plan is documented in `docs/package-repository-plan.md`; actual repo creation, key generation, and publication remain separate owner-authorized work. The AUR package still builds with D-Bus enabled, preserves `/etc/macfand.conf`, and installs the generated `/usr` unit/policy. Continue checking package upgrades and macfand-git compatibility while preserving standalone operation.
2. D-Bus authorization now caps profile requests at four per unique sender and eight daemon-wide; normal and ASan/UBSan private-bus tests verify both limits, PolicyKit denial, client disconnect, timeout, and recovery. Retain these limits and add further mutation methods only with equally explicit authorization and input constraints.
3. Keep the no-grace policy for missing/stale configured sensors: retaining old data would delay cooling after a sensor disappears, while the current pass immediately commands validated hardware maximum. Revisit only with concrete hardware evidence.
4. Advance the MacControl integration contracts and Linux CrackBook signed-package repository plan while preserving the separate kernel project.
