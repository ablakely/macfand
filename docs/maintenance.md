# Fan daemon maintenance

This development branch is not physically qualified. Keep the existing controller active; never run macfand alongside `mbpfan` or another fan controller. Startup scans `/proc/*/comm` for known competing controllers and fails closed if `/proc` cannot be inspected. This reduces accidental overlap but cannot prevent a competing process from starting after the scan. Physical fan-control activation requires separate owner authorization and the complete [physical qualification procedure](physical-qualification.md). Preserve firmware thermal protections and use synthetic fixtures for all development fan-control mutations.

The daemon discovers legacy and modern applesmc hwmon interfaces from their actual attributes, not the kernel version. A shipped machine profile is a configuration starting point, not proof of sensor meaning, RPM limits, or thermal behavior on a particular computer. Unavailable required sensors force the affected fan to its discovered maximum; physical sensor availability still requires per-model qualification.

## D-Bus and desktop integration

The versioned API 1 service is described in [dbus-interface.md](dbus-interface.md). Read-only status is unprivileged; currently supported profile selection and reload requests are validated by the daemon and authorized with Polkit. Clients cannot issue arbitrary fan writes or change persistent configuration. macfand remains headless and owns all fan writes. GUI clients must not write sysfs directly. mac-applet and mac-overview remain separate projects; see `../ROADMAP.md` and [the integration contracts](maccontrol-integration.md).
