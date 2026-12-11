# Fan daemon maintenance

This branch is a candidate, not a hardware-qualified release. Do not run alongside mbpfan. Test on a cool machine first, verify actual RPM and automatic mode after stopping, and retain firmware thermal protection. Kernel 7.3+ moved applesmc attributes to hwmon and renamed fan controls; discover by attributes, not kernel version. The 2015 profile targets CPU and Radeon SMC temperatures; missing targets force maximum RPM. Verify sensor availability on real hardware.

## Future desktop integration

The daemon should remain headless and own all fan writes. A future versioned system D-Bus API should expose read-only temperatures, actual and requested RPM, hardware bounds, active profile, health/failsafe state, and change signals. Profile changes should use explicit Polkit authorization and validated named profiles. The GUI belongs in a separate repository (working name macfand-applet), using a NetworkManager-style tray menu. No GUI dependency in the daemon; no direct sysfs writes from the applet. D-Bus implementation is not part of this branch.
