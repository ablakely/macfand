# Fan daemon maintenance

This branch is a candidate, not a hardware-qualified release. Do not run alongside mbpfan. Test on a cool machine first, verify actual RPM and automatic mode after stopping, and retain firmware thermal protection. Kernel 7.3+ moved applesmc attributes to hwmon and renamed fan controls; discover by attributes, not kernel version. The 2015 profile targets CPU and Radeon SMC temperatures; missing targets force maximum RPM. Verify sensor availability on real hardware.

## D-Bus and desktop integration

The initial API 1 read-only service is described in [dbus-interface.md](dbus-interface.md). macfand remains headless and owns all fan writes. Future mutations require daemon-side validation and Polkit authorization. GUI clients must not write sysfs directly. mac-applet and mac-overview remain separate projects; see `ROADMAP.md`.
