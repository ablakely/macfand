# PR #20 integration checkpoint

This branch ports the read-only discovery and parenthesized sensor-label concept
from [DrFedarov's PR #20](https://github.com/ablakely/macfand/pull/20)
(head `12ee9a54651a6cb6f7ebb117c79d3f0bd90797f2`) to macfand 2.0.0.
Existing profile safety, sparse sensor inventory, external providers, and thermal
policy remain in place. This is not a T2-support release.

## Compilation and read-only hardware evidence

Build from this branch without installing:

```sh
make clean
make -j"$(nproc)"
make macsmc-probe
sh tests/run-macsmc-probe.sh
```

The probe is separate from the daemon, does not link control.c, and only reads
hwmon attributes. It does not enable fan_control, write a target, change a
mode, start a service, or replace a cooling controller. Report the exact kernel
release and source revision, plus the output of:

```sh
uname -r
cat /sys/module/macsmc_hwmon/parameters/fan_control
./macsmc-probe
```

If the module parameter is unavailable, report that; do not enable it.
Do not run the daemon on the T2 machine. This does not qualify cooling or fan
control. Existing control functions reject the experimental backend.

## Remaining gates

The upstream [driver](https://github.com/torvalds/linux/blob/master/drivers/hwmon/macsmc-hwmon.c)
reads fanN_target from the SMC setpoint key, not the mode key. Its write callback
checks fan_control and live bounds; a nonzero in-range target enters manual
mode, while zero requests automatic only when zero is outside the valid bounds.
A readable target does not prove firmware ownership. The PR's downstream T2
kernel must be reviewed at its exact source revision before implementing
acquisition and target-zero restoration. Require a reliable automatic/manual
state contract, pre-existing opt-in, live bounds, identity and readback checks,
synthetic partial-write/rollback tests, and separately approved physical
qualification. Keep firmware thermal protection intact. No hardware mutation
is authorized by this branch.

## Local checkpoint results

Probe compilation with GCC `-Wall -Wextra -Werror`, normal and ASan/UBSan
read-only integration fixtures (leak detection disabled), existing legacy/modern
applesmc tests, and sparse sensor inventory tests passed in an isolated fixture
workspace. The probe binary contains no set_fan, restore_fans or adjust symbols.
Full daemon build and complete regression suite are pending on a host with
libconfig and libsystemd development dependencies. No real hardware was accessed.
