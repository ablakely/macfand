#!/bin/sh
set -eu
if [ "$#" -ne 1 ]; then
    echo "Usage: $0 /path/to/macfand.deb" >&2
    exit 2
fi
pkg=$(realpath "$1")
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

expected_version=$(sed -n 's/^VERSION = //p' Makefile)
[ "$(dpkg-deb -f "$pkg" Package)" = macfand ]
case "$(dpkg-deb -f "$pkg" Version)" in
    "$expected_version"-*) ;;
    *) echo "Package version does not match Makefile" >&2; exit 1 ;;
esac
[ "$(dpkg-deb -f "$pkg" Architecture)" = amd64 ]
depends=$(dpkg-deb -f "$pkg" Depends)
printf '%s\n' "$depends" | grep -Eq 'libconfig[[:alnum:]-]*'
printf '%s\n' "$depends" | grep -Eq 'libsystemd[[:alnum:]-]*'

dpkg-deb -x "$pkg" "$tmp/root"
dpkg-deb -e "$pkg" "$tmp/control"
root=$tmp/root
[ -x "$root/usr/bin/macfand" ]
readelf -d "$root/usr/bin/macfand" | grep -q 'libsystemd.so'
[ ! -e "$root/usr/bin/macctl" ]
cmp macfand.conf "$root/etc/macfand.conf"
grep -Fxq /etc/macfand.conf "$tmp/control/conffiles"
[ -x "$tmp/control/prerm" ]
grep -Fq 'PID file exists' "$tmp/control/prerm"
diff -qr machines "$root/usr/share/macfand/machines"
grep -Fxq 'ExecStart=/usr/bin/macfand -n -d' "$root/usr/lib/systemd/system/macfand.service"
[ -f "$root/usr/share/dbus-1/system.d/org.maccontrol.Macfand1.conf" ]
[ -f "$root/usr/share/polkit-1/actions/org.maccontrol.macfand.policy" ]
grep -Fxq "License: GPL-3+" "$root/usr/share/doc/macfand/copyright"
cmp LICENSE-MIT "$root/usr/share/doc/macfand/LICENSE-MIT"
cmp NOTICE.md "$root/usr/share/doc/macfand/NOTICE.md"
[ -f "$root/usr/share/man/man1/macfand.1.gz" ] || [ -f "$root/usr/share/man/man1/macfand.1" ]

printf '%s\n' 'Debian package contents PASS; maintainer scripts and lifecycle still require VM qualification.'
