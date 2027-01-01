# macfand 
Fan control daemon for Apple computers running Linux through the applesmc kernel module.

**2.0.0 release preparation (not yet stable):** see the [changelog](CHANGELOG.md), [release audit and upgrade notes](docs/release-2.0.0.md), and [MacPro6,1 idle qualification](docs/macpro6-1-idle-qualification-2026-12-28.md). Sparse sensor discovery and logging corrections are staged and pass focused synthetic tests; release remains blocked pending passing full CI and qualification.

## Configuration
See the [Configuration](https://github.com/ablakely/macfand/wiki/Configuration) wiki page

`config.emergency_temp` optionally sets the all-sensor emergency threshold in Celsius (50–90). A machine profile may instead provide `presets.emergency_temp`; the global setting overrides the profile value. If neither is set, the historical 90 °C behavior remains for compatibility. Thresholds should be set only from validated platform guidance; emergency mode forces discovered maximum fan targets in software-managed profiles and does not disable firmware thermal protections. The `apple-automatic` profile keeps firmware fan control and reports the observed emergency state without taking manual ownership.

Fan sensor groups may explicitly name an external hwmon sensor as `<chip name>:<temperature label>`, for example `coretemp:Package id 0`. The current hwmon provider allowlist is `coretemp`, `k10temp`, `zenpower`, `amdgpu`, and `radeon`; the exact label must be present on the running system. A Linux power-supply temperature can be named `power_supply:<supply name>:temp`, for example `power_supply:BAT0:temp`; this uses the kernel ABI's tenths-of-a-degree-Celsius units. Unknown or ambiguous providers remain unavailable, so fans mapped to them use the fail-hot response. GPU temperature reads are skipped unless the associated device reports `power/runtime_status` as `active`. External sensor discovery is capability based and has synthetic test coverage only; it does not qualify a model's sensor meaning or thermal limits.

See the [safety and failure-mode behavior](docs/safety-failure-modes.md), [D-Bus interface](docs/dbus-interface.md), and [MacControl integration roadmap](docs/maccontrol-integration.md).

## Installing

### Arch / Manjaro / EndeavourOS
    yay -S macfand-git
    
### Building from source
    make
    sudo make install

Installation leaves the service inactive and preserves an existing `/etc/macfand.conf`. The current candidate has only limited historical physical evidence; it is not generally qualified for unattended use. Do not start macfand alongside another fan controller. Review the [physical qualification procedure](docs/physical-qualification.md) and obtain separate authorization before any physical fan-control run.

## Compatibility

See [Compatibility.md](https://github.com/ablakely/macfand/blob/master/Compatibility.md). Historical reports are not qualification of version 2.0.0.

## libconfig
macfand requires [libconfig](http://hyperrealm.github.io/libconfig/) which is available on many distrobutions.

## Optional D-Bus support

The default build also enables the `org.maccontrol.Macfand1` system-bus interface and requires the systemd development headers/library plus `pkg-config`. To build the standalone headless daemon without the D-Bus dependency, use:

```sh
make clean
make WITH_DBUS=0
```

When built with D-Bus, read-only status remains available without Polkit. The installed system-bus policy limits name ownership to root while allowing ordinary clients to call the service and receive its signals; macfand itself authorizes and validates all mutations through the installed Polkit action. Profile changes require an authorized request. macfand continues cooling if the system bus, Polkit, or a client is unavailable. A `WITH_DBUS=0` install omits both bus and Polkit policy files.

## macctl service client

`macctl` is an optional, unprivileged D-Bus client; it is not part of macfand's default build or runtime dependencies. With libsystemd development files installed, build and run its current read-only status command with:

```sh
make macctl
./macctl status
./macctl status --json
./macctl gpu status
./macctl power status
./macctl power profile balanced
./macctl battery status
./macctl display status
./macctl display topology --json
./macctl keyboard status
./macctl cpu status
./macctl diagnostics
./macctl sensors
./macctl sensors --json
./macctl fan status
./macctl fan profiles
./macctl fan profile balanced
./macctl fan reload
```

The JSON responses use schema version 1 and represent unavailable sensors and fan RPM observations as `null` with separate validity fields. `status` and `info` combine macfand with read-only calls to maccontrold API 1 when it is available. The `gpu`, `power`, `battery`, `display status`, `keyboard`, and `cpu` namespaces query only their corresponding maccontrold status methods; `display topology` separately queries the read-only per-session maccontrold API on the caller's user bus, routed by the caller's logind session ID. Unavailable service or unsupported subcommands return a nonzero result. maccontrold capabilities and typed observations are passed through as JSON. `make install-cli` installs the client separately; read-only status inspection does not require sudo. Fan profile selection and reload requests go through macfand, which authorizes and validates them. Power profile selection uses the active power-profiles-daemon provider's standard `Properties.Set` API as the logged-in caller, checks advertised values, and confirms the resulting active profile; provider authorization applies. The client does not write hardware controls directly. Reload output confirms only that macfand accepted and queued the request. The `overview` namespace remains an explicit not-implemented error while MacOverview has no CLI integration.

## Regression tests

Run the complete synthetic suite with:

```sh
sh tests/run-all.sh
```

Sanitizer builds can be requested by passing `CFLAGS` and `LDFLAGS`, for example `ASAN_OPTIONS=detect_leaks=0 CFLAGS='-g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer' LDFLAGS='-fsanitize=address,undefined' sh tests/run-all.sh`. The CLI test also uses Python 3 to validate its JSON. These tests use synthetic hwmon fixtures and isolated D-Bus sessions; they do not activate physical fan control.

### Debian / Ubuntu / Mint / Elementary OS / MX / Pop!_OS / Zorin

    sudo apt-get install libconfig-dev

### Arch / Manjaro / EndeavourOS 

    sudo pacman -S libconfig

### Fedora / CentOS / Rocky

    sudo yum install libconfig libconfig-devel

### Gentoo

    sudo emerge dev-libs/libconfig

### openSUSE

    sudo zypper install libconfig-devel

### Alpine

    sudo apk add libconfig



---
See the manual page `macfand(1)` for more information.

Copyright &copy; 2022 Aaron Blakely


Support for this software is available on [IRC](https://webchat.ephasic.org/?join=ephasic)
