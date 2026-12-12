#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

make clean
make -j2
make DESTDIR="$tmp/root" install
root="$tmp/root"
[ -x "$root/usr/bin/macfand" ]
[ -f "$root/etc/macfand.conf" ]
[ -f "$root/usr/share/macfand/machines/macpro5,1.conf" ]
[ -f "$root/usr/lib/systemd/system/macfand.service" ]
[ -f "$root/usr/share/polkit-1/actions/org.maccontrol.macfand.policy" ]
env -u PREFIX sh macfand.service.gen > "$tmp/default-prefix.service"
grep -q '^ExecStart=/usr/bin/macfand -n -d$' "$tmp/default-prefix.service"
if grep -q '/usr/local' "$tmp/default-prefix.service"; then
    echo 'service generator unexpectedly defaults to /usr/local' >&2
    exit 1
fi
grep -q '^ExecStart=/usr/bin/macfand -n -d$' "$root/usr/lib/systemd/system/macfand.service"
grep -q '^Type=simple$' "$root/usr/lib/systemd/system/macfand.service"
grep -q '^ExecReload=/usr/bin/kill -HUP \$MAINPID$' "$root/usr/lib/systemd/system/macfand.service"
grep -q '^Restart=on-failure$' "$root/usr/lib/systemd/system/macfand.service"
grep -q '^RestartPreventExitStatus=75$' "$root/usr/lib/systemd/system/macfand.service"
grep -q '^NoNewPrivileges=yes$' "$root/usr/lib/systemd/system/macfand.service"
grep -q '^ProtectSystem=full$' "$root/usr/lib/systemd/system/macfand.service"
grep -q '^ProtectHome=read-only$' "$root/usr/lib/systemd/system/macfand.service"
grep -q '^PrivateTmp=yes$' "$root/usr/lib/systemd/system/macfand.service"
grep -q '^RestrictSUIDSGID=yes$' "$root/usr/lib/systemd/system/macfand.service"
grep -q '^UMask=0077$' "$root/usr/lib/systemd/system/macfand.service"
if command -v systemd-analyze >/dev/null 2>&1; then
    install -Dm755 /usr/bin/kill "$root/usr/bin/kill"
    systemd-analyze verify --man=no --root="$root" \
        "$root/usr/lib/systemd/system/macfand.service"
fi

make DESTDIR="$tmp/root" uninstall
[ ! -e "$root/usr/bin/macfand" ]
[ ! -e "$root/usr/lib/systemd/system/macfand.service" ]
[ ! -e "$root/usr/share/polkit-1/actions/org.maccontrol.macfand.policy" ]
# Configuration and model profiles are deliberately preserved on uninstall.
[ -f "$root/etc/macfand.conf" ]
[ -f "$root/usr/share/macfand/machines/macpro5,1.conf" ]
echo 'staged install/uninstall tests PASS'
