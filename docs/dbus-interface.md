# macfand D-Bus interface (API 1)

## Identity

- System bus name: `org.maccontrol.Macfand1`
- Object: `/org/maccontrol/Macfand1`
- Interface: `org.maccontrol.Macfand1`
- API version: string `1`, returned by `GetVersion` with daemon version.

The interface is additive within an API major version. A future incompatible method/signature change requires a new major interface name. Clients must discover capabilities and handle unknown methods/properties. Status calls are unprivileged and read cached daemon observations; they do not perform sysfs reads in the method callback.

## Methods currently implemented

| Method | Input | Output | Access |
|---|---|---|---|
| `GetVersion` | none | `ss`: daemon version, API version | unprivileged |
| `GetStatus` | none | `s`: JSON object containing fan count, sensor count, active sensor count, maximum temperature in Celsius or `null`, and current emergency state | unprivileged |
| `GetCapabilities` | none | `as`: supported capability identifiers | unprivileged |
| `GetFans` | none | `a(iiiiibb)`: fan ID, requested target, observed RPM, hardware minimum, hardware maximum, observed-RPM-valid, daemon-owns-manual-control | unprivileged |
| `GetSensors` | none | `a(isdbt)`: sparse hwmon sensor ID, sensor key, latest Celsius value, reading-valid, monotonic age in microseconds (`UINT64_MAX` when no valid sample exists) | unprivileged |

The JSON shape is preliminary and not yet declared stable. Clients should tolerate additional keys. Numeric temperatures are cached from the latest completed control-loop sensor read; absent observations are `null`, never zero.

## Not implemented yet

Health and fault events, profile listing/selection, configuration reload, automatic-control requests, Polkit authorization, rate limiting, and further compatibility tests are still pending. No client mutation method exists, and clients must not write sysfs directly. D-Bus is an optional integration path: losing the bus does not stop the daemon's cooling loop.

## Mutation authorization contract (design, not yet exposed)

Future mutating methods use one Polkit action, `org.maccontrol.macfand.manage`, checked against the caller's D-Bus unique name and Unix process credentials. The authorization check must be asynchronous or otherwise bounded so a policy agent cannot stall thermal polling. The method remains pending until authorization completes; cooling continues independently. A disconnected caller cancels the pending reply without changing state.

The daemon revalidates every requested value after authorization. No arbitrary RPM, sensor key, sysfs path, or SMC key is accepted. Profile selection is by a bounded identifier from a daemon-provided available-profile list. Profile data must pass local range, sensor availability, and hardware-bound validation. Automatic-control handoff is a separate explicit method. Successful changes emit a bounded, rate-limited state-change signal; failures use stable names under `org.maccontrol.Macfand1.Error.*`.

Proposed stable failures: `NotAuthorized`, `InvalidArgument`, `Unsupported`, `HardwareUnavailable`, `ConfigurationInvalid`, and `Busy`. Do not install a permissive Polkit default. A policy file and methods are deferred until mutation behavior has synthetic backend tests and does not block the safety loop.

## Runtime behavior

The implementation uses `sd-bus` in the control thread. Each dispatch batch is capped at 32 messages. The monotonic next-control deadline is independent of message arrival, so traffic does not trigger extra fan writes; D-Bus wait is limited to the remaining time until the next poll. Bus connection attempts are retried at bounded intervals. Private-bus tests cover responses, duplicate ownership, unknown method behavior, 500 serial calls, client disconnect/reconnect, four concurrent clients, and service-side connection close/reopen/name reacquisition. `tests/run-daemon-bus.sh` additionally runs macfand against temporary synthetic hwmon files, kills/restarts its private bus, verifies it re-registers, then checks automatic fan mode restoration on SIGTERM. Load-based deadline timing remains to be measured.

Build without the optional systemd development dependency using `make WITH_DBUS=0`. This omits bus registration while preserving the normal standalone control loop.
