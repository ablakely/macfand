#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

make clean
make -j2
make DESTDIR="$tmp/root" install > "$tmp/install.log"
root="$tmp/root"
grep -q 'service was installed but not enabled or started' "$tmp/install.log"
if grep -q 'enable --now macfand' "$tmp/install.log"; then
    echo 'installer must not recommend immediate service activation' >&2
    exit 1
fi
[ -x "$root/usr/bin/macfand" ]
[ -f "$root/etc/macfand.conf" ]
printf '\n# owner-maintained upgrade sentinel\n' >> "$root/etc/macfand.conf"
make DESTDIR="$root" install > "$tmp/upgrade.log"
grep -q 'Preserving existing /etc/macfand.conf' "$tmp/upgrade.log"
grep -q 'owner-maintained upgrade sentinel' "$root/etc/macfand.conf"
[ -f "$root/usr/share/macfand/machines/macpro5,1.conf" ]
[ -f "$root/usr/lib/systemd/system/macfand.service" ]
[ -f "$root/usr/share/doc/macfand/CHANGELOG.md" ]
[ -f "$root/usr/share/doc/macfand/docs/release-2.0.0.md" ]
[ -f "$root/usr/share/doc/macfand/docs/physical-qualification.md" ]
[ -f "$root/usr/share/doc/macfand/docs/safety-failure-modes.md" ]
cmp LICENSE "$root/usr/share/licenses/macfand/LICENSE"
cmp LICENSE-MIT "$root/usr/share/licenses/macfand/LICENSE-MIT"
cmp NOTICE.md "$root/usr/share/licenses/macfand/NOTICE.md"
[ -f "$root/usr/share/polkit-1/actions/org.maccontrol.macfand.policy" ]
[ -f "$root/usr/share/dbus-1/system.d/org.maccontrol.Macfand1.conf" ]
bus_policy="$root/usr/share/dbus-1/system.d/org.maccontrol.Macfand1.conf"
grep -Fq '<allow own="org.maccontrol.Macfand1"/>' "$bus_policy"
grep -Fq '<allow send_destination="org.maccontrol.Macfand1" send_type="method_call"/>' "$bus_policy"
grep -Fq '<allow receive_sender="org.maccontrol.Macfand1"/>' "$bus_policy"
policy="$root/usr/share/polkit-1/actions/org.maccontrol.macfand.policy"
grep -Fq '<action id="org.maccontrol.macfand.manage">' "$policy"
grep -Fq '<allow_any>no</allow_any>' "$policy"
grep -Fq '<allow_inactive>auth_admin</allow_inactive>' "$policy"
grep -Fq '<allow_active>auth_admin_keep</allow_active>' "$policy"
if command -v xmllint >/dev/null 2>&1; then
    xmllint --noout --nonet "$policy"
    xmllint --noout --nonet "$bus_policy"
fi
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
    # An empty staged root has no systemd base units. Supply inert targets
    # for the service's normal ordering and implicit dependencies; this
    # checks the real generated unit without reading or activating host units.
    for target in sysinit basic shutdown multi-user syslog; do
        printf '[Unit]\nDescription=Test %s target\nDefaultDependencies=no\n' "$target" \
            > "$root/usr/lib/systemd/system/$target.target"
    done
    systemd-analyze verify --man=no --root="$root" \
        "$root/usr/lib/systemd/system/macfand.service"
fi

make DESTDIR="$tmp/root" uninstall
[ ! -e "$root/usr/bin/macfand" ]
[ ! -e "$root/usr/lib/systemd/system/macfand.service" ]
[ ! -e "$root/usr/share/polkit-1/actions/org.maccontrol.macfand.policy" ]
[ ! -e "$root/usr/share/dbus-1/system.d/org.maccontrol.Macfand1.conf" ]
[ ! -e "$root/usr/share/doc/macfand/CHANGELOG.md" ]
[ ! -e "$root/usr/share/doc/macfand/docs/release-2.0.0.md" ]
[ ! -e "$root/usr/share/doc/macfand/docs/physical-qualification.md" ]
[ ! -e "$root/usr/share/licenses/macfand/LICENSE" ]
[ ! -e "$root/usr/share/licenses/macfand/LICENSE-MIT" ]
[ ! -e "$root/usr/share/licenses/macfand/NOTICE.md" ]
# Configuration and model profiles are deliberately preserved on uninstall.
[ -f "$root/etc/macfand.conf" ]
[ -f "$root/usr/share/macfand/machines/macpro5,1.conf" ]

# The headless no-D-Bus build remains installable without shipping a Polkit
# action for an interface that was not compiled into the daemon.
make clean
make WITH_DBUS=0
mkdir -p "$tmp/no-dbus/etc"
printf 'owner-managed symlink target\n' > "$tmp/no-dbus/custom-config"
ln -s "$tmp/no-dbus/custom-config" "$tmp/no-dbus/etc/macfand.conf"
make WITH_DBUS=0 DESTDIR="$tmp/no-dbus" install
[ -x "$tmp/no-dbus/usr/bin/macfand" ]
[ -L "$tmp/no-dbus/etc/macfand.conf" ]
grep -q 'owner-managed symlink target' "$tmp/no-dbus/custom-config"
[ -f "$tmp/no-dbus/usr/lib/systemd/system/macfand.service" ]
[ ! -e "$tmp/no-dbus/usr/share/polkit-1/actions/org.maccontrol.macfand.policy" ]
[ ! -e "$tmp/no-dbus/usr/share/dbus-1/system.d/org.maccontrol.Macfand1.conf" ]
make WITH_DBUS=0 macctl
make WITH_DBUS=0 DESTDIR="$tmp/no-dbus" install-cli
[ -x "$tmp/no-dbus/usr/bin/macctl" ]
[ -f "$tmp/no-dbus/usr/share/man/man1/macctl.1" ]
make WITH_DBUS=0 DESTDIR="$tmp/no-dbus" uninstall-cli
[ ! -e "$tmp/no-dbus/usr/bin/macctl" ]
[ ! -e "$tmp/no-dbus/usr/share/man/man1/macctl.1" ]
make WITH_DBUS=0 DESTDIR="$tmp/no-dbus" uninstall
[ -L "$tmp/no-dbus/etc/macfand.conf" ]
[ -f "$tmp/no-dbus/custom-config" ]
echo 'staged install/uninstall tests PASS'
