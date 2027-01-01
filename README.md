# macfand

Fan control daemon for Apple computers running Linux with the `applesmc` kernel driver. Designed to run independently of a desktop environment or GUI.

**Latest stable release:** [2.0.0](https://github.com/ablakely/macfand/releases/tag/v2.0.0) · [Changelog](CHANGELOG.md)

## Features

- Model-specific fan curves and configurable temperature sensor groups.
- Automatic discovery of legacy and modern `applesmc` hwmon interfaces, with validated fan limits and sparse sensor discovery.
- Emergency cooling, fail-hot handling of unavailable required sensors, and firmware fan-control handoff.
- Configurable polling, hysteresis and fan-speed ramping; optional external hwmon and battery temperature sensors.
- Optional D-Bus API (v1) for fan and sensor telemetry, thermal history, diagnostics, and authorized profile changes.
- Optional `macctl` command-line client.

## Installation

### Arch Linux and derivatives

The AUR VCS package tracks upstream Git rather than a fixed release tag:

```sh
yay -S macfand-git
```

### Build from source

Install a C compiler, make, and libconfig development files. The default D-Bus build also requires libsystemd development files and pkg-config.

Download the [stable release](https://github.com/ablakely/macfand/releases/latest), extract it, then run:

```sh
make
sudo make install
```

For a standalone build without D-Bus:

```sh
make clean
make WITH_DBUS=0
sudo make WITH_DBUS=0 install
```

Installation preserves an existing `/etc/macfand.conf` and does not start or enable the service. Back up any customized machine profiles before upgrading.

## Configuration and compatibility

- Configuration: `/etc/macfand.conf`
- Shipped machine profiles: `/usr/share/macfand/machines/`
- [Configuration guide](https://github.com/ablakely/macfand/wiki/Configuration)
- [Hardware compatibility](Compatibility.md)

**Before enabling fan control:** validate the profile, sensor mappings, fan limits and thermal thresholds for your exact hardware. Never run competing fan controllers. Follow the [physical qualification procedure](docs/physical-qualification.md) and [safety guidance](docs/safety-failure-modes.md).

The full 2.0.0 local regression suite passed, and initial operation was verified on MacBookPro11,5. Historical compatibility reports are not 2.0.0 qualification; MacPro6,1 physical follow-up is deferred, and macsmc_hwmon/T2 is not supported by this release. See the [release audit and upgrade notes](docs/release-2.0.0.md) for evidence and limitations.

## Optional command-line client

With D-Bus support enabled in macfand and libsystemd development files installed:

```sh
make macctl
sudo make install-cli

macctl fan status
macctl sensors
macctl diagnostics
macctl fan profiles
```

Read-only commands do not require root. Profile changes and configuration reloads require authorization through Polkit. macfand continues cooling independently of the bus or client.

See `man macctl`, `man macfand` and the [D-Bus API reference](docs/dbus-interface.md).

## Development

Run the synthetic regression suite (no physical fan control):

```sh
sh tests/run-all.sh
```

[Roadmap](ROADMAP.md) · [Maintenance](docs/maintenance.md) · [License](LICENSE) · [IRC support](https://webchat.ephasic.org/?join=ephasic)

Copyright © 2022 Aaron Blakely.
