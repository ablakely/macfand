# MacControl integration and repository bootstrap contracts

This document defines boundaries for future work. It does not claim the listed projects or capabilities are implemented. No additional repository is created by this plan.

## Shared rules

- `macfand` stays a standalone C daemon. It owns Apple fan control, thermal policy, and its sysfs writes. GUI, window manager, graphics daemon, and custom kernel are not runtime dependencies.
- Services expose read-only status to ordinary users and authorize mutations at the service that owns the hardware policy. Clients never write privileged sysfs or SMC interfaces.
- Every service publishes an API major version, capability list, typed values, freshness, stable error names, and an explicit unsupported result. Clients must not infer support from machine model or kernel version alone.
- Kernel drivers remain authoritative for device operations. Daemons coordinate standard interfaces and report their limitations.
- `linux-crackbook` remains a separate kernel project. Ordinary MacControl packages build and run on standard distributions.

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

**Boundary:** graphics adapter enumeration and switcheroo-control integration; CPU frequency/governor/RAPL discovery; UPower battery observations; logind suspend/wake diagnostics; brightness/backlight interfaces; Apple model identification. It must not reimplement kernel drivers, write undocumented SMC keys, force Radeon runtime PM, change GMUX, or power down the Radeon.

**Contracts:** capability-qualified typed APIs with daemon/API versions, freshness, stable error names, bounded mutation arguments, caller authorization, and change signals limited to meaningful state transitions. Graphics policy requests are accepted only where kernel and external-display dependencies prove they are safe. Conflicting power-policy ownership is reported rather than silently overridden. Battery charge thresholds are exposed only when a standard or qualified upstream interface exists. Read-only system inventory must not wake a runtime-suspended GPU to collect optional telemetry.

## macctl

**Repository bootstrap:** may share a repository/build system with maccontrold, but ship a distinct unprivileged executable. Use D-Bus clients and per-session services for session controls.

**CLI contract:** global `status`, `info`, `sensors`, and `diagnostics`; namespaced `fan`, `gpu`, `power`, `battery`, `display`, `keyboard`, and `overview` commands. Human output is default; `--json` has an explicit schema version. Unknown or unsupported operations return a stable nonzero code and an actionable capability error. Status never invokes sudo. Mutations call the owning service and never write hardware files directly. Aggregation is best-effort: return healthy service data alongside unavailable-service information, rather than failing the entire command because one optional component is absent.

## mac-applet

**Repository bootstrap:** separate GTK application; no Electron/browser shell. Begin with read-only overview and cooling pages consuming macfand's system D-Bus API. Run as the logged-in user, use native theme and tray protocol, and account for Xft/GTK/Qt Retina scaling. Session settings such as DPI, cursor size, gestures, and window-manager integration stay in the user session and must not be sent through a privileged hardware daemon.

Add controls only after the corresponding service advertises capability and validated mutation API. It has no direct sysfs access and does not supervise macfand. Optional applet exit or D-Bus loss cannot affect cooling.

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
