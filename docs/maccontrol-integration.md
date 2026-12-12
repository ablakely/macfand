# MacControl integration and repository bootstrap contracts

This document defines boundaries for future work. It does not claim the listed projects or capabilities are implemented. No additional repository is created by this plan.

## Shared rules

- `macfand` stays a standalone C daemon. It owns Apple fan control, thermal policy, and its sysfs writes. GUI, window manager, graphics daemon, and custom kernel are not runtime dependencies.
- Services expose read-only status to ordinary users and authorize mutations at the service that owns the hardware policy. Clients never write privileged sysfs or SMC interfaces.
- Every service publishes an API major version, capability list, typed values, freshness, stable error names, and an explicit unsupported result. Clients must not infer support from machine model or kernel version alone.
- Kernel drivers remain authoritative for device operations. Daemons coordinate standard interfaces and report their limitations.
- `linux-crackbook` remains a separate kernel project. Ordinary MacControl packages build and run on standard distributions.

## maccontrold

**Repository bootstrap:** separate C project with Meson or CMake after owner authorization; system-bus service and Polkit integration. Start with read-only inventory/capability providers and no policy ownership changes.

**Boundary:** graphics adapter enumeration and switcheroo-control integration; CPU frequency/governor/RAPL discovery; UPower battery observations; logind suspend/wake diagnostics; brightness/backlight interfaces; Apple model identification. It must not reimplement kernel drivers, write undocumented SMC keys, force Radeon runtime PM, change GMUX, or power down the Radeon.

**Contracts:** capability-qualified typed APIs. Graphics policy requests are accepted only where kernel and external-display dependencies prove they are safe. Conflicting power-policy ownership is reported rather than silently overridden. Battery charge thresholds are exposed only when a standard or qualified upstream interface exists.

## macctl

**Repository bootstrap:** may share a repository/build system with maccontrold, but ship a distinct unprivileged executable. Use D-Bus clients and per-session services for session controls.

**CLI contract:** global `status`, `info`, `sensors`, and `diagnostics`; namespaced `fan`, `gpu`, `power`, `battery`, `display`, `keyboard`, and `overview` commands. Human output is default; `--json` has an explicit schema version. Unknown or unsupported operations return a stable nonzero code and an actionable capability error. Status never invokes sudo. Mutations call the owning service and never write hardware files directly.

## mac-applet

**Repository bootstrap:** separate GTK application; no Electron/browser shell. Begin with read-only overview and cooling pages consuming macfand's system D-Bus API. Run as the logged-in user, use native theme and tray protocol, and account for Xft/GTK/Qt Retina scaling.

Add controls only after the corresponding service advertises capability and validated mutation API. It has no direct sysfs access and does not supervise macfand. Optional applet exit or D-Bus loss cannot affect cooling.

## mac-overview

**Repository bootstrap:** separate unprivileged X11 application, initially i3-specific with optional support for other WMs later. Integrate through i3 IPC and documented Touchégg actions; do not replace i3 or Picom.

Investigate XComposite/XDamage and compositor-provided thumbnails before selecting a rendering backend. Hidden-workspace clients may be unmapped, so only cached previews can be promised there. Preserve the i3 tree exactly during previews and moves. Measure frame pacing at Retina resolution on Iris Pro before claiming 60 Hz; honor reduced-motion, cancellation, and low idle resource use. Never require or wake Radeon for rendering.

## Package and release boundaries

Initial Arch packages: `macfand`, `maccontrold`, `macctl`, `mac-applet`, and `mac-overview`; kernel packages remain under linux-crackbook ownership. macfand must retain independent AUR compatibility. Future signed stable/candidate repositories are distribution infrastructure, not application runtime dependencies. Debian packaging follows once filesystem paths, service ownership, and D-Bus policies are stable.

No component should publish or create a remote repository until the owner authorizes repository creation. Bootstrap work remains documentation and local code within the authorized project until then.
