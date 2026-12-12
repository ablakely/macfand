# macfand D-Bus interface (API 1)

## Identity

- System bus name: `org.maccontrol.Macfand1`
- Object: `/org/maccontrol/Macfand1`
- Interface: `org.maccontrol.Macfand1`
- API version: string `1`, returned by `GetVersion` with daemon version.

The interface is additive within an API major version. A future incompatible method/signature change requires a new major interface name. Clients must discover capabilities and handle unknown methods/properties. Status calls are unprivileged and read cached daemon observations; they do not perform sysfs reads in the method callback. `sensor.observation-age` advertises `GetStatus.observation_age_usec`.

## Methods implemented

| Method | Input | Output | Access |
|---|---|---|---|
| `GetVersion` | none | `ss`: daemon version, API version | unprivileged |
| `GetStatus` | none | `s`: JSON object containing detected Apple `model_id` (or `null`), configured `profile_model_id`, fan/sensor counts, active sensor count, maximum temperature in Celsius or `null`, cached-observation age in monotonic microseconds or `null`, effective emergency threshold in Celsius, emergency state, fan-control fault state/reason/fan ID, and active profile identifier | unprivileged |
| `GetCapabilities` | none | `as`: supported capability identifiers | unprivileged |
| `GetFans` | none | `a(iiiiibb)`: fan ID, requested target, observed RPM, hardware minimum, hardware maximum, observed-RPM-valid, daemon-owns-manual-control | unprivileged |
| `GetFanTelemetry` | none | `a(iibt)`: fan ID, last observed RPM, latest-read-valid, monotonic age of the last timestamped valid RPM sample in microseconds (`UINT64_MAX` when no timestamped sample exists or age cannot be computed) | unprivileged |
| `GetFanSensors` | none | `a(isb)`: one row per configured fan/sensor mapping, containing fan ID, sensor key, and whether the latest cached sample is valid | unprivileged |
| `GetSensors` | none | `a(isdbt)`: hwmon sensor ID, sensor key (applesmc label or configured `<chip>:<label>`), latest Celsius value, reading-valid, monotonic age in microseconds (`UINT64_MAX` when no timestamped sample exists or age cannot be computed) | unprivileged |
| `GetHistory` | none | `a(tdbb)`: monotonic sample time in microseconds, maximum temperature in Celsius (NaN when unavailable), sample-valid, emergency state; oldest retained sample first | unprivileged |
| `GetProfiles` | none | `as`: `configured`, `apple-automatic`, `quiet`, `balanced`, `performance`, `maximum-cooling` | unprivileged |
| `SetProfile` | `s`: one identifier returned by `GetProfiles` | `s`: selected identifier | asynchronously authorized by Polkit; applies for this daemon lifetime |
| `RequestReload` | none | `b`: reload request accepted and HUP reload queued | asynchronously authorized by Polkit |

## Signals

| Signal | Arguments | Emission |
|---|---|---|
| `ThermalStateChanged` | `bss`: emergency active, health (`healthy`, `emergency`, `sensor-unavailable`, or `fan-control-fault`), active profile ID | only when one of those values changes; initial state is read through `GetStatus` |
| `ThermalFaultChanged` | `bis`: fault active, affected fan ID (`0` when inactive), stable fault reason | only when fault state, fan ID, or reason changes |

The JSON shape is preliminary and not yet declared stable. Clients should tolerate additional keys. `model_id` is populated only when read-only DMI vendor and product strings identify an Apple model; `profile_model_id` identifies the configured profile used for control and may differ. Numeric temperatures are cached from the latest completed control-loop sensor read; absent observations are `null`, never zero. `observation_age_usec` measures the monotonic age of the latest sensor-poll attempt, including a poll where every sensor was unavailable; it is `null` before a timestamped observation or if monotonic age cannot be calculated. Clients can use it to distinguish an unavailable sensor from a control-loop observation that has stopped advancing. `control_fault_reason` is one of `none`, `mode-read`, `mode-unexpected`, `mode-write`, `target-write`, `firmware-restore`, `device-identity`, or `unknown`; fan ID is zero when no fault is active. `device-identity` means the cached hwmon path no longer resolves to the driver and device directory captured at startup; the daemon stops writes and does not transparently rebind. `ThermalFaultChanged` sends only transitions, not each failed poll. `GetFanTelemetry` is additive and leaves the established `GetFans` signature unchanged. Ages use `CLOCK_MONOTONIC`; `UINT64_MAX` means no timestamped valid observation is available or its age cannot be computed, and does not override the separate `valid` boolean. A current sysfs read can be valid when its timestamp is unavailable. Invalid tach reads retain the age anchored to the previous timestamped valid observation.

Current capability identifiers returned by `GetCapabilities` are: `fan.control`, `fan.actual-rpm`, `fan.actual-rpm-freshness`, `fan.sensor-groups`, `sensor.temperature`, `sensor.observation-age`, `sensor.external-hwmon`, `thermal.emergency-override`, `thermal.history`, `fan.profile-selection`, `config.reload`, and `fan.diagnostic-events`. This list describes implemented API operations; clients must still inspect per-fan/sensor results because machine hardware can lack a particular observation or control. External hwmon sensors must be explicitly listed in configured/profile fan sensor groups; they are read from the daemon's cache and never from a D-Bus callback.

## Current API gaps

Per-fan detailed fault events are now exposed with stable reason identifiers; direct configuration field mutation remains pending. The profile identifier is bounded to fewer than 32 bytes; no more than four authorization requests from one unique bus sender or eight requests daemon-wide can be pending. Excess requests receive `Busy`; dispatch handles at most 32 messages per pass. These are concurrency quotas, not a time-based mutation quota. A fault's reason/fan ID persists while the diagnostic flag remains set, including when rollback to firmware succeeds; a later successful controlled write clears it. `ThermalStateChanged` remains limited to emergency, coarse health, or profile transitions; both signal methods read cached state and perform no hardware I/O. `GetHistory` provides an in-memory ring retaining up to 60 samples; `config.history_samples` selects retention from 0 (disabled) to 60 (default). Samples are recorded by the control loop, unavailable observations remain invalid and are never encoded as zero, and D-Bus reads only this cache. History is lost on daemon restart. Named profiles are transformations of the existing validated per-model curve: `configured` and `balanced` use it unchanged; `quiet` moves the interpolated request 25% toward the discovered hardware minimum; `performance` moves it 25% toward the curve's validated upper target; and `maximum-cooling` requests the discovered hardware maximum on the next control tick. `apple-automatic` hands control back to firmware. Emergency cooling and unavailable observations still request the discovered maximum regardless of profile, and quiet mode does not override emergency policy. No RPM limits are inferred. Clients must not write sysfs directly. D-Bus is an optional integration path: losing the bus does not stop the daemon's cooling loop.

## Mutation authorization and validation

Profile mutation uses the Polkit action `org.maccontrol.macfand.manage`, checked against the caller's D-Bus unique name. Authorization is asynchronous with a 30-second request timeout, at most four in-flight requests per sender, and eight daemon-wide. Excess requests fail with `Busy`. After authorization, the daemon performs an asynchronous, five-second-bounded `GetNameOwner` check and drains pending owner-change signals before applying the request; caller disconnect cancels its pending authorization and prevents a later profile change. The daemon applies only advertised identifiers; the configured curve remains validated and hardware-clamped, and automatic mode restores firmware control before publishing success.

The daemon validates the bounded profile identifier before authorization, enforces both per-sender and daemon-wide pending-request limits, and applies only that copied identifier after authorization; no arbitrary RPM, sensor key, sysfs path, or SMC key is accepted. `SetProfile` is volatile: a daemon restart or accepted `RequestReload` returns to the profile selected from local configuration (currently `configured` at startup). It does not edit or persist configuration. `RequestReload` is advertised as `config.reload`, uses the same Polkit action and caller-ownership checks, then queues the existing HUP lifecycle path; its boolean means the reload request was accepted, not that a replacement process completed startup. The HUP path restores firmware control first and refuses to exec if restoration fails. The installed action description covers both thermal profile changes and configuration reload. Profile data remains loaded from local configuration and fan targets remain clamped to discovered hardware limits. `GetFanSensors` exposes the configured fan-to-sensor mapping and latest validity from the same cached observations used by the thermal loop; it performs no additional hardware reads. Selecting `apple-automatic` is the explicit firmware-control handoff. `ThermalStateChanged` reports discrete state changes; failures use stable names under `org.maccontrol.Macfand1.Error.*`.

Stable errors currently include `NotAuthorized`, `InvalidArgument`, `Unsupported`, `HardwareUnavailable`, `AuthorizationUnavailable`, `Internal`, and `Busy`. The installed PolicyKit action defaults to requiring administrator authentication for active and inactive sessions; it does not grant unrestricted profile changes.

## Runtime behavior

The implementation uses `sd-bus` in the control thread. Each dispatch batch is capped at 32 messages. The monotonic next-control deadline is independent of message arrival, so traffic does not trigger extra fan writes; D-Bus wait is limited to the remaining time until the next poll. Bus connection attempts are retried at bounded intervals. Private-bus tests cover response signatures, duplicate ownership, malformed/unknown methods, profile authorization allow/deny, client disconnect/reconnect, four concurrent clients and 2,000 serial calls. A fake PolicyKit authority validates the authorization method shape. The synthetic daemon test runs 8,000 status calls concurrently with a required fan-target increase, restarts its private bus, and confirms automatic-mode restoration on SIGTERM. Deadline response is bounded to three seconds by the fixture; this is not a worst-case guarantee.

Build without the optional systemd development dependency using `make WITH_DBUS=0`. This omits bus registration while preserving the normal standalone control loop.
