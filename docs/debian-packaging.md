# Debian package preparation

The draft Debian packaging targets Debian 13 amd64 and builds the current
macfand 2.0.0 daemon with D-Bus enabled. It does not change the upstream
standalone build, AUR package, release tag, or optional macctl client.

## Build and inspect (no installation)

In a clean Debian 13 amd64 environment with the build tools installed:

```sh
sudo apt-get install build-essential debhelper dpkg-dev libconfig-dev libsystemd-dev pkg-config dbus-daemon libglib2.0-bin python3
dpkg-buildpackage -b -us -uc
sh tests/run-deb-package.sh ../macfand_2.0.0-1_amd64.deb
```

The build runs the existing synthetic regression suite, then rebuilds the
D-Bus daemon before installation staging. It uses normal Debian dependency
calculation and the upstream Makefile. No physical fan controls are touched.

## Preparation status

The draft changelog parses as version 2.0.0-1 (UNRELEASED); shell syntax and rule dry-runs were checked. The preparation environment lacked `/var/lib/dpkg/status` and the required development packages, so `dpkg-buildpackage` stopped at dependency checks. No Debian binary build or lifecycle test is claimed. The first operator build on Debian reached the daemon/private-bus test and stopped. That test invokes `gdbus`, supplied by `libglib2.0-bin`; the dependency and an explicit prerequisite diagnostic were added. The next operator build passed the daemon tests and failed unit verification because the empty staging root lacked `sysinit.target`. This was reproduced with systemd 257; inert base targets in that root allow the original verification command to succeed. The fixture was corrected without relaxing checks or accessing the host service manager. The operator subsequently built version 2.0.0-1 at `b3875b3`, passed the full regression and package-contents checks, and inspected the generated postinst/postrm. Neither starts the daemon, but the generated scripts had no prerm. A removal guard now refuses removal while the systemd service may be running or the packaged PID file exists, leaving firmware handoff to the administrator. The guard has an isolated mock fixture; rebuild and VM lifecycle qualification remain required.

## Disposable VM lifecycle test

On a fresh Debian 13 amd64 VM with systemd and no Apple SMC exposed, copy the candidate `.deb` and a checkout of the packaging branch, then run:

```sh
sudo sh tests/run-deb-lifecycle.sh --disposable-vm /path/to/macfand_2.0.0-1_amd64.deb
```

The runner refuses non-VM environments and preexisting macfand installations. It installs the candidate, verifies the disabled/inactive service, upgrades to a temporary higher-version fixture with an inert `sleep` override, checks configuration preservation and that the dummy PID is unchanged, verifies active removal is rejected, then removes and purges the fixture. It never starts the real daemon. Use only a disposable VM, not the physical Macs or cluster host. The operator completed the full lifecycle test with inert service only at runner commit `2225e34` against candidate SHA-256 `d2bfccd36d8dca9cfa47b685c6a2e84f2c5626a9c9678fc41349b01ad1520551`. This qualifies that candidate; rebuild and repeat inspection/lifecycle checks on the final license-corrected artifact.

Version 2.0.0 has not been installed on the operator's Mac Pro or 2008 Mac; the Debian build on the Mac Pro is synthetic/software evidence only.

See also [the approved licensing correction and provenance review](debian-license-provenance.md).

## Qualification before publishing

- [ ] Build on Debian 13 amd64 with tests enabled; capture the complete result.
- [ ] Inspect binary package contents, conffile, resolved dependencies,
  hardening and generated maintainer scripts. Run lintian if available.
- [ ] In a disposable Debian VM with no physical fan controls, verify fresh
  installation, configuration preservation, upgrade and removal; confirm
  install/upgrade do not enable a previously disabled service, start, stop or restart it; removal must refuse an active service and succeed after the administrator stops it in the disposable environment.
- [x] Maintainer approved the combined GPL-3.0-or-later correction, with historical MIT notice and original attribution retained.
- [ ] Verify final package notices and corresponding source before distributing any Debian binary.
- [ ] Record remaining limitations, sign or checksum the qualified binary,
  and obtain maintainer approval before publishing.

This is a packaging draft, not a published Debian binary or a claim of
Debian archive compliance. Retain the existing physical qualification
requirements. Do not install on a running hardware control system for testing.
