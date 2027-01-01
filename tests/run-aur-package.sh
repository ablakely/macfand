#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

bash -n PKGBUILD
make -j2
pkgdir="$tmp/pkg"
srcdir=$(dirname "$PWD")
export pkgdir srcdir
bash -c 'source ./PKGBUILD; package'

[ -x "$pkgdir/usr/bin/macfand" ]
[ -f "$pkgdir/etc/macfand.conf" ]
cmp LICENSE "$pkgdir/usr/share/licenses/macfand-git/LICENSE"
cmp LICENSE-MIT "$pkgdir/usr/share/licenses/macfand-git/LICENSE-MIT"
cmp NOTICE.md "$pkgdir/usr/share/licenses/macfand-git/NOTICE.md"
[ -f "$pkgdir/usr/share/doc/macfand-git/README.md" ]
[ -f "$pkgdir/usr/share/doc/macfand-git/ROADMAP.md" ]
[ -f "$pkgdir/usr/share/doc/macfand-git/CHANGELOG.md" ]
[ -f "$pkgdir/usr/share/doc/macfand-git/docs/release-2.0.0.md" ]
[ -f "$pkgdir/usr/share/doc/macfand-git/docs/macpro6-1-idle-qualification-2026-12-28.md" ]
[ -f "$pkgdir/usr/share/doc/macfand-git/docs/safety-failure-modes.md" ]
[ -f "$pkgdir/usr/share/doc/macfand-git/docs/dbus-interface.md" ]
[ -f "$pkgdir/usr/share/doc/macfand-git/docs/physical-qualification.md" ]
[ -f "$pkgdir/usr/share/doc/macfand-git/docs/maccontrol-integration.md" ]
[ -f "$pkgdir/usr/share/doc/macfand-git/docs/package-repository-plan.md" ]
[ -f "$pkgdir/usr/share/doc/macfand-git/docs/maintenance.md" ]
[ -f "$pkgdir/usr/share/man/man1/macfand.1" ]
[ -f "$pkgdir/usr/share/polkit-1/actions/org.maccontrol.macfand.policy" ]
[ -f "$pkgdir/usr/share/dbus-1/system.d/org.maccontrol.Macfand1.conf" ]
grep -Fq '<allow own="org.maccontrol.Macfand1"/>' \
    "$pkgdir/usr/share/dbus-1/system.d/org.maccontrol.Macfand1.conf"
[ -f "$pkgdir/usr/lib/systemd/system/macfand.service" ]
grep -q '^ExecStart=/usr/bin/macfand -n -d$' \
    "$pkgdir/usr/lib/systemd/system/macfand.service"
diff -qr machines "$pkgdir/usr/share/macfand/machines"
cmp macfand.conf "$pkgdir/etc/macfand.conf"
if command -v makepkg >/dev/null 2>&1; then
    makepkg --printsrcinfo > "$tmp/.SRCINFO"
    grep -q '^\s*backup = etc/macfand.conf$' "$tmp/.SRCINFO"
    grep -q '^\s*depends = libsystemd$' "$tmp/.SRCINFO"
    grep -q '^\s*license = GPL-3\.0-or-later$' "$tmp/.SRCINFO"
    grep -q '^\s*optdepends = polkit: authorize thermal profile changes over D-Bus$' "$tmp/.SRCINFO"
else
    echo 'SKIP .SRCINFO generation check (makepkg unavailable)'
fi
echo 'AUR package staging tests PASS'
