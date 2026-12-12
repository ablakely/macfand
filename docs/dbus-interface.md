# macfand D-Bus interface (API 1)

## Identity

- System bus name: `org.maccontrol.Macfand1`
- Object: `/org/maccontrol/Macfand1`
- Interface: `org.maccontrol.Macfand1`
- API version: string `1`, returned by `GetVersion` with daemon version.

The interface is additive within an API major version. A future incompatible method/signature change requires a new major interface name. Clients must discover capabilities and handle unknown methods/properties. Status calls are unprivileged and read cached daemon observations; they do not perform sysfs reads in the method callback.

## Methods implemented

| Method | Input | Output | Access |
|---|---|---|---|
| `GetVersion` | none | `ss`: daemon version, API version | unprivileged |
| `GetStatus` | none | `s`: JSON object containing fan count, sensor count, active sensor count, maximum temperature in Celsius or `null`, emergency state, and active profile identifier | unprivileged |
| `GetCapabilities` | none | `as`: supported capability identifiers | unprivileged |
| `GetFans` | none | `a(iiiiibb)`: fan ID, requested target, observed RPM, hardware minimum, hardware maximum, observed-RPM-valid, daemon-owns-manual-control | unprivileged |
| `GetSensors` | none | `a(isdbt)`: sparse hwmon sensor ID, sensor key, latest Celsius value, reading-valid, monotonic age in microseconds (`UINT64_MAX` when no valid sample exists) | unprivileged |
| `GetProfiles` | none | `as`: currently supported identifiers, `configured` and `apple-automatic` | unprivileged |
| `SetProfile` | `s`: one identifier returned by `GetProfiles` | `s`: selected identifier | asynchronously authorized by Polkit |

The JSON shape is preliminary and not yet declared stable. Clients should tolerate additional keys. Numeric temperatures are cached from the latest completed control-loop sensor read; absent observations are `null`, never zero.

## Not implemented yet

Health and fault events, configuration reload, separate automatic-control request, and rate limiting remain pending. Profile selection changes only between the active configured fan curve and firmware automatic mode; named quiet/balanced/performance curves are not yet implemented. Clients must not write sysfs directly. D-Bus is an optional integration path: losing the bus does not stop the daemon's cooling loop.

## Mutation authorization and validation

Profile mutation uses the Polkit action `org.maccontrol.macfand.manage`, checked against the caller's D-Bus unique name. Authorization is asynchronous with a 30-second request timeout and at most eight in-flight profile requests. After authorization, the daemon performs an asynchronous, five-second-bounded `GetNameOwner` check and drains pending owner-change signals before applying the request; caller disconnect cancels its pending authorization and prevents a later profile change. The daemon applies only the two advertised identifiers; the configured curve remains validated and hardware-clamped, and automatic mode restores firmware control before publishing success.

The daemon validates the bounded profile identifier before authorization and applies only that copied identifier after authorization; no arbitrary RPM, sensor key, sysfs path, or SMC key is accepted. Profile data remains loaded from local configuration and fan targets remain clamped to discovered hardware limits. Selecting `apple-automatic` is the explicit firmware-control handoff. State-change signals are not implemented yet; failures use stable names under `org.maccontrol.Macfand1.Error.*`.

Stable errors currently include `NotAuthorized`, `InvalidArgument`, `Unsupported`, `HardwareUnavailable`, `AuthorizationUnavailable`, `Internal`, and `Busy`. The installed PolicyKit action defaults to requiring administrator authentication for active and inactive sessions; it does not grant unrestricted profile changes.

## Runtime behavior

The implementation uses `sd-bus` in the control thread. Each dispatch batch is capped at 32 messages. The monotonic next-control deadline is independent of message arrival, so traffic does not trigger extra fan writes; D-Bus wait is limited to the remaining time until the next poll. Bus connection attempts are retried at bounded intervals. Private-bus tests cover response signatures, duplicate ownership, malformed/unknown methods, profile authorization allow/deny, client disconnect/reconnect, four concurrent clients and 2,000 serial calls. A fake PolicyKit authority validates the authorization method shape. The synthetic daemon test runs 8,000 status calls concurrently with a required fan-target increase, restarts its private bus, and confirms automatic-mode restoration on SIGTERM. Deadline response is bounded to three seconds by the fixture; this is not a worst-case guarantee.

Build without the optional systemd development dependency using `make WITH_DBUS=0`. This omits bus registration while preserving the normal standalone control loop.
