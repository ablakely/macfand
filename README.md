# macfand

Fan control daemon for Apple computers running Linux using the `applesmc` kernel driver.

**[Latest release: 2.0.0](https://github.com/ablakely/macfand/releases/latest)**

## Features

- Automatic fan and temperature sensor discovery
- Machine-specific fan curves
- Emergency cooling and firmware handoff
- External temperature sensor support
- Optional D-Bus API and `macctl` client

## Installation

**Arch Linux (AUR):**

```sh
yay -S macfand-git
```

**From source:**

```sh
make
sudo make install
```

Requires libconfig, libsystemd and pkg-config. Build and install with `WITH_DBUS=0` to omit D-Bus support.

## macctl

```sh
make macctl
sudo make install-cli

macctl fan status
macctl sensors
```

## Documentation

- [Configuration](https://github.com/ablakely/macfand/wiki/Configuration)
- [Hardware compatibility](Compatibility.md)
- [D-Bus API](docs/dbus-interface.md)
- [Hardware qualification and safety](docs/physical-qualification.md)
- [Changelog](CHANGELOG.md)

Validate your machine profile before enabling the service. Ensure only one fan controller is running at a time to avoid conflicting fan speed adjustments.

## License

[GPL-3.0-or-later](LICENSE) — Aaron Blakely, based on macfanctld by Mikael Strom. [Attribution](NOTICE.md).
