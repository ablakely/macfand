# macfand safety and failure modes

This document describes the current daemon behavior. Synthetic tests verify software paths; they do not establish fan limits, thermal thresholds, or physical response on an Apple model. See [the qualification procedure](physical-qualification.md) before any separately authorized physical test.

## Safety invariants

- The kernel, SMC, CPU, and GPU firmware thermal protections remain enabled. macfand does not change PROCHOT, thermal throttling, emergency shutdown, GPU power state, GMUX, firmware, or undocumented SMC keys.
- Fan targets are clamped to per-fan limits discovered from the active hwmon interface. Missing or contradictory limits prevent acquisition; macfand does not invent RPM limits.
- An unavailable, malformed, implausible, or missing required sensor is unavailable, never zero. Its mapped fan receives the discovered maximum target immediately. Other fans retain their independent sensor-group policies when their observations remain usable.
- A target-write, mode, identity, or ownership failure stops active control and attempts to return every fan macfand still owns to firmware control.
- D-Bus, Polkit, the CLI, and the GUI are not part of the cooling control path. Bus or client failure does not stop the control loop.

## Startup and acquisition

Configuration and the selected profile are validated before fan control starts. A missing/malformed profile, failed discovery, zero usable sensors, invalid fan bounds, or non-contiguous fan numbering rejects startup without fan writes. Startup scans for known competing controllers (`mbpfan`, `macfanctld`, `macfan`, `fancontrol`, and `thinkfan`) and fails closed if it cannot inspect `/proc`. The same scan runs before every control iteration; if a known controller appears or process-table access fails, macfand stops and attempts firmware restoration. This is detection, not a shared ownership lock: a competing process can still start between scans, so the separate physical ownership gate remains required.

Before manual acquisition or a target write, the daemon verifies that its cached hwmon path still resolves to the discovered applesmc device identity. For the legacy `fanN_manual` interface it accepts only mode `0` as automatic. For upstream applesmc's modern `pwmN_enable`, it accepts only mode `2` as automatic, rejects `0` (no control/full speed), `1` (manual), and other values, and restores mode `2`. The generic kernel [hwmon sysfs ABI](https://github.com/torvalds/linux/blob/master/Documentation/ABI/testing/sysfs-class-hwmon#L2608-L2622) describes `2+` as automatic in general, but upstream applesmc's driver-specific writer accepts only `1` or `2` ([driver source](https://github.com/torvalds/linux/blob/master/drivers/hwmon/applesmc.c#L1280-L1307)). Macfand follows the narrower detected applesmc contract rather than treating generic modes as valid for this chip. Ownership is marked before the manual-mode write so a partial write is included in rollback. These checks reduce risk but do not provide a kernel-level lock against another controller starting between process scans.

## Sensor inventory

Internal applesmc temperature input/label pairs are enumerated from actual directory entries, with numeric ordering and sparse IDs independent of channel count. Up to 512 channels per hwmon device are supported; over-cap, malformed index, unreadable input attribute, invalid label, missing pair or directory enumeration errors reject initial control rather than silently truncate. The profile description limit is separate (100), and inventory capacity reserves an additional slot for each possible configured fan target (18 × 10). Missing configured external channels are represented as unavailable and retain fail-hot policy. Duplicate internal keys are preserved as separate observations; external provider ambiguity is rejected. This is startup/reload discovery, not a promise to discover new attributes while already controlling hardware.

## Runtime observations and cooling

Temperature reads must parse completely as bounded integers and fall within the accepted plausibility range. Duplicate labels for one sensor key aggregate conservatively; an unavailable duplicate invalidates that logical key. Per-fan sensor groups are evaluated independently. No stale-data grace interval is used: every polling cycle refreshes observations, and a failed required observation takes the mapped fan to its discovered maximum on that cycle when macfand owns manual fan control. Ordinary fan curves, named profile transforms, temperature hysteresis, and configured ramp limits cannot reduce this emergency response. Each fan latches emergency cooling after a critical or invalid observation; with configured hysteresis `H`, it returns to ordinary policy only after both its mapped temperature and the global maximum are valid and below `emergency_temp - H`. An invalid observation cannot clear the latch. With hysteresis disabled, the latch clears below the emergency threshold. In `apple-automatic` mode, macfand intentionally keeps firmware control and reports the observed emergency state without acquiring manual control or writing a target; fan response then depends on the firmware policy, with platform thermal protections left enabled.

Configured external sensors use only the `coretemp`, `k10temp`, `zenpower`, `amdgpu`, and `radeon` hwmon chip names. The daemon resolves a chip plus temperature label to one unique source and verifies the captured hwmon device identity before reading; after disappearance or renumbering it accepts only a unique re-resolution. Unknown, ambiguous, missing, or malformed sources remain unavailable. GPU sources require a readable `device/power/runtime_status` value of `active` before the temperature attribute is opened, so monitoring does not wake a suspended GPU. These semantics are covered with synthetic fixtures and still require physical model qualification.

The maximum-cooling profile means the discovered hardware maximum, not an inferred safe thermal threshold. Emergency temperature defaults to the historical 90 °C setting unless a validated configuration override applies; this default is retained for compatibility and is not a model-specific qualification claim. No shipped profile should be treated as physically qualified solely because it parses or passes a synthetic test.

Monotonic timestamps support observation ages and history. If the clock read fails, the current sysfs sample can still be used for control, but its timestamp is reported unavailable and the last known valid per-sensor/per-fan timestamp is retained. D-Bus `GetStatus.observation_age_usec` reports the age of the latest poll attempt or `null`; clients can detect a control loop that has stopped advancing. A client-side stale indicator never changes daemon cooling policy.

## Fault response

| Failure | Current response |
|---|---|
| Config/profile invalid at startup | Reject startup before control acquisition; release the instance lock. |
| No usable sensor during operation | Treat required sensor groups as unavailable and request discovered maximum targets. |
| Sensor malformed, implausible, or disappears | Mark that observation unavailable; request maximum for fans that require it. |
| Fan tach unavailable or malformed | Report tach invalid and preserve last timestamped-valid age; do not substitute a fabricated RPM. |
| Hwmon path identity changes | Refuse target and restoration writes through the recycled path; report a device-identity fault and stop control. |
| Mode cannot be read or is unexpectedly changed | Refuse acquisition or stop owned control; attempt restoration of other fans still owned. |
| Target write fails or is short | Treat the write as failed, attempt firmware restoration for owned fans, and stop control. |
| Firmware restoration write fails | Retain ownership/fault diagnostics, return failure, and do not claim restoration succeeded. |
| D-Bus unavailable, disconnected, or busy | Continue cooling; retry bus connection at bounded intervals; reject excess mutations with `Busy`. |
| Polkit denies, times out, or is unavailable | Do not apply the requested mutation; report a stable authorization error. |
| Authorized reload requested | Restore firmware control first; queue the existing HUP/re-exec path only after successful restoration. |
| SIGTERM / orderly exit | Attempt automatic firmware restoration for every owned fan, close D-Bus, release allocations and lock. |

If one fan fails during a multi-fan acquisition or target update, rollback attempts every fan still marked as owned. A restoration failure remains visible as a daemon fault. If the device vanished or its identity changed, software cannot safely write to the former path; the process reports that limitation and refuses to write to a replacement device at the recycled name.

## Process and machine failure limits

Cleanup handlers cannot run after SIGKILL, kernel panic, power loss, CPU/platform failure, or abrupt SMC/device failure. A successful SIGTERM fixture does not prove restoration under those failures. The daemon does not claim that process restart or power cycling guarantees firmware control. Physical qualification must include independent monitoring and an explicit rollback procedure for the exact interface.

## Verification boundary

The regression suite uses synthetic legacy `fanN_output`/`fanN_manual` and modern applesmc `fanN_target`/`pwmN_enable` layouts, including failure injection. Modern fixtures verify mode `2` restoration, reject modes `0` and `1` before target writes, and reject mode `5` during discovery because upstream applesmc's callback accepts only `1` or `2`. The driver maps the manual bit in the SMC's global `FS! ` key to these per-fan modes. Private D-Bus tests use an isolated bus and mock PolicyKit authority. These tests do not write physical fan controls or exercise a desktop Polkit agent. `mbpfan` remains the physical controller during development; macfand is not started against real fan sysfs. See [ROADMAP.md](../ROADMAP.md) for current test results, issue review, and unresolved qualification work.
