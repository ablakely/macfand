# Macfand and MacControl Roadmap

## Current checkpoint

Branch: `dev-applesmc-hwmon-safety`, current pushed commit `8c750b0`. Working tree was clean at this review. Changes since baseline `216c315` are committed and pushed; `master` is unchanged.

Candidate now has synthetic qualification only. It has not been activated against physical fans. The active physical cooling service remains mbpfan. No kernel or production hardware state has been modified.

Latest verification: clean default build warning-free; optional `WITH_DBUS=0` build succeeds; `-fanalyzer` build reports no findings. `tests/run-hwmon.sh`, `tests/run-profile.sh`, `tests/run-dbus.sh`, and `tests/run-daemon-bus.sh` pass. Hwmon fixtures cover legacy/modern control, unrelated competing hwmon chip discovery, invalid/malformed temperature, disappearance, failed target write after manual acquisition, restoration, bounds, emergency behavior, and rampdown policy. Profile tests cover malformed top-level config, missing/malformed/empty/unsupported profiles, path traversal, long paths/strings, list caps, and MacPro5,1. Sanitizer suites pass with `ASAN_OPTIONS=detect_leaks=0`; LeakSanitizer faults in this environment. Private bus tests cover API signatures, duplicate ownership, unknown method, serial and concurrent clients, client disconnect, and service reconnect. End-to-end synthetic daemon test restarts its private bus and confirms daemon re-registration and automatic mode restoration.

Profile regression suite now also verifies malformed top-level configuration exits with failure, both normally and under ASan/UBSan.

Hwmon fixture now places an unrelated fan-capable chip before applesmc in class enumeration; both legacy and modern discovery tests still select the applesmc device by its `name`, under normal and ASan/UBSan runs.

Thermal fixture assertions additionally verify inverted threshold and contradictory RPM policy fail hot, critical override reaches the actual validated fixture maximum, and requests exceeding observed hardware min/max stay clamped. `cppcheck`, `clang`, and `scan-build` are not installed on this host.

Packaging follow-up: unified the profile location at `/usr/share/macfand/machines`, declared `libsystemd` for the default D-Bus-enabled AUR build, added `backup=('etc/macfand.conf')`, fixed staged `/etc` and systemd directory creation, and repaired uninstall paths. `make install` and `make uninstall` passed under a temporary DESTDIR with `/usr` prefix; no files were installed into the host.

Optional dependency verification: `make clean && make WITH_DBUS=0` succeeds without libsystemd linkage, followed by the default D-Bus-enabled clean build. Private-bus tests cover concurrent clients, client disconnect/reconnect, duplicate name, unknown method, serial traffic, and synthetic main-daemon recovery after bus restart. Deadline behavior is structurally bounded and must still be measured under sustained traffic.

Read-only API includes typed `GetCapabilities`, `GetFans` and `GetSensors` methods. Fan data separates requested target from observed RPM and includes validity and manual-ownership booleans. Sensor data includes monotonic last-valid age, and `GetStatus` includes emergency state. These methods are tested against private-bus signatures and response contents.

`GetStatus` now includes an emergency-state boolean. The control calculation sets it for critical temperature, missing/invalid control observations, or invalid fan curve bounds; it clears on a subsequent normal calculation. Fixture tests assert normal and emergency states, and private D-Bus tests verify status field presence.

Sensor reads now retain a monotonic timestamp for the last valid sample. `GetSensors` reports that sample age in microseconds, with `UINT64_MAX` plus `valid=false` before any valid observation. Private-bus tests check both valid age and unavailable sentinel. Timestamp-based stale-policy thresholds still need configuration and safety review.

Advanced thermal policy work: optional `rampdown_deadband` and `rampdown_step` config keys now smooth target decreases using the last successfully written target. Rampup remains immediate, emergency/unavailable-sensor max cooling bypasses both limits, and targets remain clamped to observed hardware bounds. Synthetic fixtures cover deadband, step limiting, rampup and critical override.

Private D-Bus service test now closes its service connection, reopens/registers the name, and confirms a fresh client call. This exercises API teardown and reacquisition; restarting the actual bus daemon while the macfand main loop is running remains pending.

End-to-end `tests/run-daemon-bus.sh` now builds a test daemon with temporary config and synthetic hwmon files, restarts a private bus, confirms bounded retry/re-registration, terminates the daemon, and verifies the fixture's `pwm1_enable` returned to automatic mode. Test passed with sandbox escalation for local sockets. Physical hardware and the system bus were not used.

GCC `-fanalyzer` clean-build completed without findings. Profile model IDs now reject path separators and unexpected characters before path construction; traversal regression coverage passes. D-Bus processing yields for up to 1 ms after exhausting a 32-message batch to prevent a busy client from causing a tight dispatch loop; thermal deadline remains independently checked by the main loop.

## Issue review

- [#19](https://github.com/ablakely/macfand/issues/19): verified against the upstream applesmc hwmon conversion patch: temperature inputs/labels remain standard, fan output becomes `fanN_target`, manual control becomes `pwmN_enable`, and `fanN_safe` remains a nonstandard extra attribute. Applesmc automatic/manual values are 2/1, matching this candidate. Fixture gaps remain for disappearing attributes, permissions and multiple hwmon devices.
- [#20 / PR](https://github.com/ablakely/macfand/pull/20): upstream `macsmc_hwmon` source confirms fan writes require module `fan_control`, validate SMC min/max, switch manual with mode key 1 for a valid target, and return to automatic via target 0/mode key 0. These semantics differ from applesmc `pwmN_enable`; do not reuse applesmc control logic for T2. PR external-sensor identity and label parsing still need review. T2 support remains unimplemented and unqualified.

PR #20 diff review: useful candidates are hottest-sensor policy, explicit validity, target clamping from actual min/max, gradual rampdown with immediate rampup, and config backup. Do not transplant code wholesale: its external sensor registry is process-global and capped, uses `atoi` for sysfs values (accepts malformed input), and directly polls arbitrary hwmon sensors such as `amdgpu:junction` without runtime-suspend awareness; that can violate the no-wake requirement. Its label parsing assumes a parenthesized SMC key; add strict parser tests if this backend is pursued. Its `release_fans` writes target zero for macsmc (correct per driver) but legacy applesmc control release must continue to use legacy manual mode. No T2 physical qualification is supplied for this host.

Driver references reviewed: [applesmc hwmon conversion discussion](https://lkml.iu.edu/hypermail/linux/kernel/2607.1/08004.html) and [upstream macsmc-hwmon driver](https://github.com/torvalds/linux/blob/master/drivers/hwmon/macsmc-hwmon.c). The patch discussion supports the #19 rename/migration details; the current macsmc source documents its distinct fan target/mode behavior. Driver conclusions are scoped to these sources and not a substitute for per-device qualification.
- [#4](https://github.com/ablakely/macfand/issues/4): historical MacPro5,1 profile-load crash. Audit current profile allocation/parsing and add malformed/missing profile tests.
- Older closed issues include #2/#3 systemd executable path, #5 negative RPM conversion, #15 sensor count overflow, and #16 `(null)` config values. Preserve those fixes and add regression coverage where relevant.

## Phase 1: macfand safety and qualification

- Audit allocation, config validation/reload, model profile selection, bounds, sensor freshness/disappearance, partial writes, shutdown and service lifecycle.
- Expand synthetic hwmon fixtures and failure injection. Add warning-clean, sanitizer, and static-analysis runs where available.
- Verify legacy `fanN_output`/`fanN_manual` and modern `fanN_target`/`pwmN_enable` semantics by attributes and driver source, not kernel version.
- Add safe error propagation instead of process exits in reusable discovery/control paths.
- Validate fan bounds from hardware; never guess limits.
- Keep emergency policy explicit: maximum cooling only when the control path and bounds are validated; otherwise return to firmware control where possible.
- Physical qualification remains blocked pending a separate procedure and explicit activation authorization.

## Phase 2: thermal policy

Multiple sensor groups, independent fans, freshness/plausibility, interpolation, hysteresis, acceleration/deceleration limits, emergency override, per-model limits, profiles (Apple automatic, Quiet, Balanced, Performance, Maximum cooling), logging and history. Quiet must not override safety. Preserve firmware CPU/GPU thermal protections; do not wake runtime-suspended GPUs for monitoring.

## Phase 3: macfand D-Bus

Implement a stable versioned system-bus API for read-only capabilities/status/events and validated profile/config/reload/automatic-control requests. Read status without root; authorize mutations via Polkit. Include bounded inputs, stable errors, discovery, rate limits, and disconnect/bus-loss independence. The daemon remains the sole owner of fan writes. Initial API implementation started in `src/dbus_api.c`; method contract: `org.maccontrol.Macfand1` at `/org/maccontrol/Macfand1`, with `GetVersion` and `GetStatus`. Not yet integrated into main loop, service activation, or regression tested; do not claim an operational bus API yet.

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

1. Exercise system-bus owner loss/restart through the daemon reconnect path and measure thermal deadline behavior under bus load.
2. Expand hardware discovery fixtures for multiple hwmon candidates, missing/read-only attributes, sparse fan numbering and contradictory bounds.
3. Add sensor freshness thresholds and validate stale/missing-sensor response against configured fan groups.
4. Implement D-Bus authorization and profile selection only after asynchronous/bounded Polkit integration and synthetic mutation tests exist.
5. Implement capability-aware named thermal policies, hysteresis and rate-limited rampdown while preserving immediate emergency override.
6. Prepare separate bootstrap/integration contracts for maccontrold, macctl, mac-applet and mac-overview.
