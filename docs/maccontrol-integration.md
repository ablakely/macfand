# MacControl integration and repository bootstrap contracts

This document defines boundaries for future work. It does not claim the listed projects or capabilities are implemented. No additional repository is created by this plan.

## Shared rules

- `macfand` stays a standalone C daemon. It owns Apple fan control, thermal policy, and its sysfs writes. GUI, window manager, graphics daemon, and custom kernel are not runtime dependencies.
- Services expose read-only status to ordinary users and authorize mutations at the service that owns the hardware policy. Clients never write privileged sysfs or SMC interfaces.
- Every service publishes an API major version, capability list, typed values, freshness, stable error names, and an explicit unsupported result. Clients must not infer support from machine model or kernel version alone.
- Kernel drivers remain authoritative for device operations. Daemons coordinate standard interfaces and report their limitations.
- `linux-crackbook` remains a separate kernel project. Ordinary MacControl packages build and run on standard distributions.

## Future macfand sensor-provider boundary

The current macfand backend consumes sensors discovered through its selected applesmc hwmon device and configured sensor labels. It also supports explicitly configured external hwmon IDs of the form `<chip name>:<temperature label>` for `coretemp`, `k10temp`, `zenpower`, `amdgpu`, and `radeon`, plus power-supply temperatures as `power_supply:<supply name>:temp`. It does not accept arbitrary filesystem paths. These sources resolve a configured stable logical ID to a discovered device/attribute pair and capture device identity; a recycled class path must never be trusted for subsequent reads.

Each provider reports source type, stable sensor ID, human label, units, raw-range/plausibility policy, observation-validity, and monotonic last-good age. Unknown sources and missing attributes remain unavailable; they are never represented as zero. A fan curve binds to logical sensor IDs or explicit sensor groups, not an unchecked sysfs path. Required group failure keeps the existing fail-hot policy for that fan, while unrelated fan groups remain independently evaluated.

Providers must declare whether reads can wake or resume hardware. The current CPU provider whitelist is limited to `coretemp`, `k10temp`, and `zenpower`; `amdgpu` and `radeon` providers check `device/power/runtime_status` without reading temperature first. If a GPU is runtime-suspended, its status is unavailable and macfand does not read its temperature. If runtime state cannot be read, the GPU observation is unavailable. When active, the provider captures path/device identity and re-resolves only a unique chip+label match after renumbering or replacement. Ambiguous matches remain unavailable. Unknown providers are rejected rather than presumed safe. D-Bus reads consume the daemon's cache only and never perform provider I/O.

External CPU/GPU hwmon and Linux power-supply temperature paths are implemented and synthetically tested for independent fan groups, renumbering/replacement, ambiguity, malformed/missing input, runtime-suspended GPU no-read behavior, and power-supply unit conversion. The power-supply `temp` attribute follows the kernel ABI unit of tenths of a degree Celsius. This does not validate `macsmc_hwmon`, T2 behavior, battery sensor meaning, SMC key meaning, or any model's hardware limits. Physical sensor identity and thermal behavior still require per-model qualification.

## Future `macsmc_hwmon` fan backend boundary

The current control backend requires applesmc and does not support `macsmc_hwmon` fans or claim T2/MacPro7,1 support. PR #20 reports that driver-specific fan targets use `fanN_target`, that a valid nonzero target enters manual control, and that target zero returns control to the SMC; it also reports an opt-in `fan_control=1` module parameter. Treat these as PR-reported semantics until checked against the exact upstream driver version and hardware. They differ from applesmc's separate `pwmN_enable` mode attribute and must not be routed through the existing legacy/modern applesmc mode handling.

A future adapter must first identify `macsmc_hwmon` from the actual hwmon name and expose only attributes present on that device. Before ownership, it must require the control opt-in to already be active, validate every fan's actual min/max and current state, and confirm a real target write/readback contract. It must never enable the module option, infer limits, or treat a successful write as proof of actual fan RPM. Ownership and restore should use device identity and target-zero only if authoritative driver source confirms that zero safely returns that specific fan to firmware. Partial acquisition/write rollback must attempt only still-owned fans and retain faults when identity changes. No other backend may use target zero as a generic restore operation.

The implementation gate is authoritative upstream source for the target kernel, a synthetic fixture covering bounds, opt-in-disabled rejection, partial writes, ownership changes and restore semantics, then a separate model-specific physical procedure and explicit authorization. The author-reported MacPro7,1 tests in [PR #20](https://github.com/ablakely/macfand/pull/20) are useful investigation evidence, not independent qualification of this host or other T2 systems. Do not add a selectable `macsmc_hwmon` backend until those gates are met.

## Service ownership and client contracts

| Operation | Owner | Client path | Failure representation |
|---|---|---|---|
| Fan mode, requested target, cooling policy, temperature validity/history | `macfand` | `org.maccontrol.Macfand1` system D-Bus API | cached health/fault status; clients must not retry by writing sysfs |
| Graphics adapter discovery, supported GPU policy, CPU/power policy coordination, battery and platform inventory | `maccontrold` | versioned system D-Bus API after that service exists | capability absent or explicit stable service error |
| Brightness, keyboard backlight and other logged-in-session controls | session service/client under the active user session | per-session API or standard desktop interface | session-scoped unsupported/error result; never elevate the whole GUI |
| i3 workspace overview, selection and movement | `mac-overview` | i3 IPC plus X11 preview providers | unavailable preview or unsupported WM capability |
| Cross-service presentation | `macctl` / `mac-applet` | read-only calls to each owner | partial result with per-component availability; one missing service must not hide healthy services |

`macctl status` should compose independent service snapshots and label their freshness and availability. It must not make a successful `maccontrold` response imply that macfand or a hardware capability exists. JSON output carries a schema version separately from each service API version. A D-Bus disconnect is a transport failure for that snapshot; clients may retry with backoff, but must not take over policy.

Macfand's current API contract is documented in [dbus-interface.md](dbus-interface.md). Initial clients use `GetVersion`, `GetStatus`, `GetCapabilities`, `GetFans`, `GetFanTelemetry`, `GetFanSensors`, `GetSensors`, `GetHistory`, and `GetProfiles`; `SetProfile` and `RequestReload` are Polkit-authorized requests. Profile selection is in-memory and lasts only until daemon restart or reload; clients must not imply that a selection was saved. Persisted profile preferences require a future validated configuration API and are not currently exposed. `GetFanTelemetry` provides tach validity and age of the last valid sample while preserving the original `GetFans` signature. `ThermalFaultChanged` provides a bounded stable fault reason and affected fan ID; consumers should refresh cached status after the event. `RequestReload` queues the daemon's existing firmware-restoring HUP reload path. Clients tolerate additive methods, fields, and unknown capabilities. Loss of the bus or caller process has no effect on cooling.

## maccontrold

**Repository bootstrap:** separate C project with Meson or CMake after owner authorization; system-bus service and Polkit integration. Start with read-only inventory/capability providers and no policy ownership changes. Keep the daemon independent from macfand and Linux CrackBook; macctl may share this repository and build system, but installs as an unprivileged executable.

**Proposed identity:** bus name and interface `org.maccontrol.Maccontrold1`, object `/org/maccontrol/Maccontrold1`, API major `1`. Version 1 begins read-only. The initial methods are `GetVersion` (`ss`: daemon version, API major), `GetCapabilities` (`as`: stable capability IDs), `GetPlatform` (`a{sv}`: model and inventory fields, each omitted or separately marked unavailable when unknown), `GetGraphicsDevices` (`a(sa{sv})`: stable-per-boot device ID and typed observed properties), and `GetPowerStatus` (`a{sv}`: provider, freshness, AC/battery, CPU-policy and thermal observations). Use standard D-Bus Properties and `PropertiesChanged` only for truly stable singleton properties; use bounded signals for device/policy transitions. Status must not block on optional providers: every provider has its own availability, error and monotonic observation time, and one missing service cannot erase other providers' data. Unknown fields and capability IDs are ignored by clients.

**Capability IDs:** examples include `platform.dmi`, `graphics.enumerate`, `graphics.switcheroo`, `graphics.runtime-status`, `cpu.cpufreq`, `cpu.energy-preference`, `cpu.rapl.read`, `power.profile-provider`, `battery.upower`, `battery.charge-threshold`, `display.backlight`, and `keyboard.backlight`. Publish an ID only when its provider and semantics are available on this boot. Device IDs are opaque and scoped to a boot; never derive support from model strings or kernel release. Missing optional metrics use an explicit validity/availability field and monotonic age, never a numeric zero sentinel.

**Ownership and providers:** enumerate DRM/PCI devices read-only and report connector ownership, PRIME provider data and runtime status from kernel interfaces. Integrate with `net.hadess.SwitcherooControl` for supported desktop GPU launch preferences rather than maintaining a second launch policy. Treat UPower as the source for battery state, energy, rate, percentage, temperature, cycles and charge-threshold capabilities when its typed properties are present. Treat logind as the source for session and prepare-for-sleep/shutdown diagnostics. Discover CPU governors, energy preferences and RAPL files without changing them in the initial phase. Detect power-profiles-daemon, TLP, tuned and other policy owners; report a conflict and do not silently overwrite their state. Brightness and keyboard backlight are first read-only capability discovery; user-session changes stay in the session and use the owning desktop service or a separately authorized interface.

**Mutation phase (after read-only qualification):** add only typed, bounded methods whose owner/provider is understood: `SetPowerProfile(s)->s`, `SetGraphicsPolicy(s)->s`, and `SetChargeThresholds(uu)->(uu)` are candidates, not promises. Each method is advertised only with a matching capability; validates supported values before authorization; authorizes the caller using Polkit or the provider's existing authorization; then delegates to that provider and returns its observed effective result. Do not accept arbitrary sysfs paths, PCI IDs as power commands, SMC keys, or raw CPU limits. GPU policy values are limited to `integrated-only`, `hybrid-auto`, and `hybrid-discrete-available` only if measured capabilities and external-display dependencies establish that each is safe. Never force runtime PM, write GMUX registers, or power off Radeon. Battery threshold mutation requires a standard UPower/kernel capability or a separately qualified upstream API; do not synthesize SMC writes.

**Errors and compatibility:** use stable names below `org.maccontrol.Maccontrold1.Error.*`: `Unsupported`, `InvalidArgument`, `NotAuthorized`, `ProviderUnavailable`, `Conflict`, `StaleData`, and `Internal`. Client input strings and arrays have fixed documented length/count bounds. Read-only calls require no sudo. If a provider restarts, retain last-known data only with its old timestamp and stale marker; do not present it as fresh. API major changes require a new interface/bus name; minor evolution is additive. The service never owns thermal policy; macfand remains independent and controls cooling regardless of maccontrold or system-bus health.

**Safety gates:** no graphics, CPU, charge or backlight mutation until provider discovery, ownership conflict handling, authorization, rollback and synthetic-provider tests exist. Radeon wake/suspend and external-display transitions need a separately qualified kernel/hardware procedure. Read-only inventory must never wake a runtime-suspended GPU solely for optional telemetry.

**Provider references checked 2026-12-12:** UPower's D-Bus `Device` API exposes typed energy, rate, percentage, temperature, cycle and threshold properties, with charge-threshold capability fields that must be checked before use ([UPower D-Bus reference](https://upower.freedesktop.org/docs/Device.html)). `switcheroo-control` publishes a system-bus API for dual-GPU availability and desktop launch preference ([project README and introspection hint](https://github.com/pop-os/switcheroo-control/blob/master_noble/README.md); [GNOME developer documentation](https://developer.gnome.org/switcheroo-control/)). systemd-logind publishes sleep/shutdown lifecycle signals and protects power actions through its own authorization policy ([logind D-Bus reference](https://wiki.freedesktop.org/Software/systemd/logind/)). maccontrold should consume these contracts instead of duplicating battery, session, or desktop GPU policy.

## macctl

**Repository/bootstrap status:** unprivileged `macctl status`/`info`, `sensors`, `diagnostics`, `fan status`, `fan profiles`, and `fan profile NAME` prototypes live in `cli/macctl.c` in this repository and build only through the explicit `make macctl` target; they are not part of macfand's default build or package. Read-only methods use bounded two-second calls. Sensor output preserves validity, nullable values, and monotonic age. Diagnostics combines cached status with `GetHistory`; invalid temperatures remain null. Fan status combines `GetFans` with `GetFanTelemetry`, validating fan identities and exposing requested targets separately from actual RPM, limits, ownership, validity, and sample age. Profile listing reports only identifiers returned by `GetProfiles`. Profile selection validates the requested identifier against the advertised list, then sends only that identifier to `SetProfile`; the daemon performs Polkit authorization and safety validation. The client waits up to 40 seconds for the authorized reply and reports denial or unavailable service as a failure. It does not write hardware controls. A separate `make install-cli` target installs it and its manual page. maccontrold and macctl may later share a repository/build while remaining distinct executables and packages. Use per-session services for session controls.

**CLI contract:** global `status`, `info`, `sensors`, and `diagnostics`; namespaced `fan`, `gpu`, `power`, `battery`, `display`, `keyboard`, and `overview` commands. Human output is default; `--json` has an explicit schema version. Unknown or unsupported operations return a stable nonzero code and an actionable capability error. Status never invokes sudo. Mutations call the owning service and never write hardware files directly. Aggregation is best-effort: return healthy service data alongside unavailable-service information, rather than failing the entire command because one optional component is absent.

`macctl` is a D-Bus client and formatter, not a policy broker. Its `status` response identifies each service API version, component availability, monotonic snapshot age and stable transport/service error independently. A GPU application launch preference is session-scoped and belongs to the logged-in user; it must not become a privileged system D-Bus operation. Profile, GPU, power and battery mutations call only a capability-advertising owner, and expose the owner's effective result rather than claiming a requested state became active.

**JSON envelope, schema version 1 (prototype):**

```json
{
  "schema_version": 1,
  "generated_monotonic_usec": 48213948000,
  "components": {
    "macfand": {
      "availability": "available",
      "daemon_version": "1.1.0b",
      "api_major": 1,
      "observed_monotonic_usec": 48213947000,
      "capabilities": ["fan.actual-rpm-freshness"],
      "status": {"emergency": false, "temperature_max_c": 61.5}
    },
    "maccontrold": {
      "availability": "unavailable",
      "daemon_version": null,
      "api_major": null,
      "observed_monotonic_usec": null,
      "capabilities": [],
      "error": {"name": "org.freedesktop.DBus.Error.ServiceUnknown", "message": "service not installed"}
    }
  }
}
```

The current status prototype emits the macfand component and an explicit unavailable maccontrold component; its private-bus tests validate the schema with an isolated mock service and with macfand absent. The sensors command reads `GetSensors` and has a separate schema-versioned response with channel, key, Celsius value, validity, and age. `UINT64_MAX` age becomes JSON `null`; an invalid sensor value is `null`, never zero. `generated_monotonic_usec` and each successful provider sample use `CLOCK_MONOTONIC` and are meaningful only within the current boot. For macfand status, the client derives `observed_monotonic_usec` from the current monotonic time minus `GetStatus.observation_age_usec`; a `null` age remains null. Mark a snapshot stale when its age exceeds the provider-specific freshness limit; this limit is a client policy and must not change macfand's fail-hot cooling behavior. A provider error never fabricates a successful snapshot. Unknown component keys, capabilities and future additive fields are ignored. Schema major changes increment `schema_version`; each service's API major remains separately reported.

**Exit behavior:** ordinary read-only commands return 0 when the request was parsed and its output was produced, even if an optional component is unavailable; component failures remain visible in output. Invalid syntax/arguments return 2. A mutation rejected as unsupported, unauthorized, conflicting, or hardware-unavailable returns nonzero and prints the responsible service's stable error. JSON mode preserves the same component/error data and never writes diagnostics or progress text to standard output.

## mac-applet

**Repository bootstrap:** separate GTK application; no Electron/browser shell. Use GTK 4 with libadwaita only where it improves the desktop UI without making the app GNOME-shell-specific. Begin with read-only overview and cooling pages consuming macfand's system D-Bus API. Run as the logged-in user. `GtkApplication` owns the preferences window and user-session actions; a small service/client layer exposes immutable snapshots to widgets so bus reconnect, stale data and loading state do not block rendering.

**Tray contract:** implement a StatusNotifierItem using a small maintained GTK-compatible provider (evaluate Ayatana AppIndicator against the target distributions); prefer theme icon names over transmitting raster images. The freedesktop StatusNotifierItem specification defines session-bus registration and fallback to the desktop system-tray protocol when no StatusNotifierHost exists ([specification](https://specifications.freedesktop.org/status-notifier-item/latest-single/)). If neither tray host is available, keep the control panel usable and report tray status in preferences. The tray menu is limited to current fan/profile health, battery state, supported quick profile choices, open monitor/preferences and quit; it is never a fan-control owner. Avoid polling: subscribe to owner/property/signal changes and use a modest bounded refresh only for fields with no change signal.

**Initial implementation boundary:** ship Overview, Cooling and Temperatures, Hardware, and Diagnostics first. Overview composes per-service state and labels missing providers. Cooling shows fan requested target separately from observed RPM, sensor validity/age, emergency state, active profile and faults; controls appear only when macfand advertises them. Thermal graphs consume macfand history and preserve gaps instead of connecting unavailable samples. Later pages (Graphics, CPU/Power, Battery, Display, Keyboard/Trackpad, Gestures) appear only as their owner service reports capabilities. No disabled-looking control implies unsupported actions are available.

**Retina/session settings:** GTK draws in logical coordinates and obtains X11 monitor scale from GDK; test at CrackBook's 2880x1800 mode and at an external monitor scale rather than hard-coding `GDK_SCALE`. GTK documents X11 HiDPI scaling and the `GDK_SCALE` override ([GTK 4 X11 backend](https://docs.gtk.org/gtk4/x11.html)). Xft DPI, GTK/Qt scale and cursor size are user-session settings; preview changes and offer rollback if the session becomes hard to use. Never edit system-wide configuration or pass these settings through a privileged daemon.

Add controls only after the corresponding service advertises capability and validated mutation API. The app has no direct sysfs/SMC access and does not supervise macfand. Optional applet exit, session-bus loss or system-bus loss cannot affect cooling. Accessibility, keyboard navigation, screen-reader labels, light/dark theme support, and reduced-motion preferences are part of the initial widget design. Idle rendering should be event-driven and remain near zero CPU when no page is active.

## mac-overview

**Repository bootstrap:** separate unprivileged X11 application, initially i3-specific with optional support for other WMs later. Integrate through i3 IPC and documented Touchégg actions; do not replace i3 or Picom. Proposed defaults are three fingers left/right for workspace navigation, three fingers up for all-workspace overview, three fingers down for the current workspace, four fingers left/right to move the focused window, optional pinch for a launcher, and Escape to dismiss. Gesture bindings must be user-configurable and conflict-checked against existing Touchégg settings.

### i3 IPC contract

Use `GET_TREE` as the source for workspace, container, layout, and window geometry, and subscribe to workspace, window, output, and shutdown events. The tree exposes separate `nodes` and `floating_nodes`, layout values including `splith`, `splitv`, `tabbed`, and `stacked`, and workspace/output rectangles. Preserve that hierarchy in the overview model so previews do not flatten away tab/stack membership or rewrite i3's layout. Container IDs are opaque runtime identities: use them to address the current i3 instance, but discard and rebuild the model after i3 restart or shutdown. Use a separate IPC connection for event subscriptions and request/reply operations because subscribed events may arrive before a corresponding query reply; keep draining the event socket to avoid i3 closing a client whose output queue is blocked. Focus, move, create, and rename actions go through validated `RUN_COMMAND` requests, and the app must surface i3 command failures instead of optimistically changing its model. See the [i3 IPC specification](https://i3wm.org/docs/ipc.html).

### X11 preview providers

Treat i3's tree as authoritative for layout and `XComposite` as an optional source of client-window pixels. `XCompositeNameWindowPixmap` requires the client window to be redirected and visible; it may return `BadMatch` otherwise. A named pixmap can remain allocated after unmap, but a remap or resize can replace it, so previews for non-visible workspaces are last-captured cache entries and must be labeled/treated as stale until refreshed. Never promise live updates for hidden-workspace clients. `XDamage` reports changed drawable regions and can drive incremental texture uploads; it does not provide pixels by itself. Picom commonly owns the Composite redirection path, and only one client may request manual redirection for a given window. MacOverview must detect and cooperate with the active compositor/provider, avoid taking over root/subwindow redirection, and fall back to cached previews, app icons, or neutral placeholders when pixels are unavailable. See the [XComposite API](https://manpages.debian.org/unstable/libxcomposite-dev/XCompositeNameWindowPixmap.3.en.html) and [XDamage overview](https://wiki.freedesktop.org/Software/XDamage/).

### Rendering, animation, and gestures

Keep layout-thumbnail composition separate from the i3 controller. Prototype cached pixmap textures with GPU composition when the active X/GL stack supports it; provide a CPU-rendered/fallback path and never require or open the Radeon for overview rendering. Record the GL renderer in diagnostics and test on the Xorg display GPU actually driving the desktop. At 2880x1800, measure frame-time percentiles, missed 16.67 ms frame deadlines, input-to-present latency, startup cost, and idle CPU/memory with representative workspace counts. 60 Hz is a target, not a qualification claim; compare Picom enabled and disabled, and support cancellation, reduced motion, and low-idle behavior.

Touchégg supports configurable swipe/pinch gestures, a completion threshold, `RUN_COMMAND`, and its own configured animation. It dispatches actions at a configured gesture phase/threshold rather than exposing a compositor-grade per-frame touch position stream to MacOverview. Therefore it can trigger overview entry/exit, but smooth finger-follow workspace transitions require a separate qualified input provider or compositor/window-manager support. Preserve the user's existing XML configuration: offer opt-in bindings, detect conflicting finger/direction pairs, and never silently replace Touchégg bindings. See the [Touchégg configuration and gesture reference](https://github.com/JoseExposito/touchegg).

## Package and release boundaries

Initial Arch packages: `macfand`, `maccontrold`, `macctl`, `mac-applet`, and `mac-overview`; kernel packages remain under linux-crackbook ownership. macfand must retain independent AUR compatibility. Future Linux CrackBook stable and candidate repositories should publish signed Arch packages with separately managed signing keys and promotion metadata; application packages remain independently buildable and must not require those repositories. Repository availability is not a runtime dependency. Debian packaging follows once filesystem paths, service ownership, and D-Bus policies are stable.

The channel trust model, package/database signature policy, candidate-to-stable promotion flow, rollback, and package boundaries are specified in [package-repository-plan.md](package-repository-plan.md). It is a plan only; no repository or signing key has been created.

No component should publish or create a remote repository until the owner authorizes repository creation. Bootstrap work remains documentation and local code within the authorized project until then.
