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
| `GetStatus` | none | `s`: JSON object containing fan count, sensor count, active sensor count, and maximum temperature in Celsius or `null` | unprivileged |

The JSON shape is preliminary and not yet declared stable. Clients should tolerate additional keys. Numeric temperatures are cached from the latest completed control-loop sensor read; absent observations are `null`, never zero.

## Not implemented yet

Capabilities, individual fan/sensor detail, health and fault events, profile listing/selection, configuration reload, automatic-control requests, Polkit authorization, rate limiting, and compatibility tests are still pending. No client mutation method exists, and clients must not write sysfs directly. D-Bus is an optional integration path: losing the bus does not stop the daemon's cooling loop.

## Runtime behavior

The implementation uses `sd-bus` in the control thread. Each dispatch batch is capped at 32 messages. Bus connection attempts are retried at bounded intervals. Current daemon scheduling still needs deadline-based qualification under sustained traffic; private-bus tests cover responses, duplicate ownership, unknown method behavior and serial traffic, but not reconnection or true concurrent clients.
