#!/bin/sh
set -eu

# This test intentionally modifies a disposable VM's package database.
# It must not be run on a real Mac, on a host or in a container.
if [ "$#" -ne 2 ] || [ "$1" != --disposable-vm ]; then
    echo "Usage: sudo $0 --disposable-vm /path/to/macfand.deb" >&2
    exit 2
fi
[ "$(id -u)" = 0 ] || { echo 'Run as root inside the disposable VM.' >&2; exit 2; }
systemd-detect-virt --vm --quiet || { echo 'Not a virtual machine; refusing.' >&2; exit 2; }
[ -d /run/systemd/system ] || { echo 'A running systemd VM is required.' >&2; exit 2; }
[ "$(dpkg --print-architecture)" = amd64 ] || { echo 'Expected amd64 VM.' >&2; exit 2; }
[ ! -d /sys/module/applesmc ] || { echo 'applesmc module present; refusing.' >&2; exit 2; }
for entry in /sys/devices/platform/applesmc*; do
    [ ! -e "$entry" ] || { echo 'Apple SMC device visible; refusing.' >&2; exit 2; }
done
pkg=$(realpath "$2")
[ "$(dpkg-deb -f "$pkg" Package)" = macfand ]
[ "$(dpkg-deb -f "$pkg" Architecture)" = amd64 ]
version=$(dpkg-deb -f "$pkg" Version)
if dpkg-query -W macfand >/dev/null 2>&1 || [ -e /etc/macfand.conf ] ||
   [ -e /var/run/macfand.pid ] || [ -L /var/run/macfand.pid ] ||
   [ -e /usr/bin/macfand ]; then
    echo 'macfand state already exists; use a clean disposable VM.' >&2
    exit 2
fi
override_dir=/run/systemd/system/macfand.service.d
[ ! -e "$override_dir" ] || { echo 'Existing unit override; refusing.' >&2; exit 2; }
tmp=$(mktemp -d)
dummy_started=0
override_created=0
stage=initialization
cleanup() {
    result=$?
    if [ "$result" -ne 0 ]; then
        printf 'Lifecycle test failed during %s (exit %s)\n' "$stage" "$result" >&2
        systemctl show -p ActiveState -p SubState -p MainPID -p ExecMainStatus macfand.service >&2 || true
    fi
    # Only stop the inert dummy that this test started, never a real daemon.
    if [ "$dummy_started" = 1 ]; then
        systemctl stop macfand.service || true
    fi
    if [ "$override_created" = 1 ]; then
        rm -f "$override_dir/90-vm-test.conf"
        rmdir "$override_dir" 2>/dev/null || true
        systemctl daemon-reload || true
    fi
    rm -rf "$tmp"
}
trap cleanup EXIT
trap 'exit 130' HUP INT TERM
active_state() { systemctl show --property=ActiveState --value macfand.service; }
main_pid() { systemctl show --property=MainPID --value macfand.service; }
disabled() { [ "$(systemctl is-enabled macfand.service 2>/dev/null || true)" = disabled ]; }

stage=fresh-install
sha256sum "$pkg"
# Install the candidate and its dependencies, never starting macfand.
apt-get -y install "$pkg"
[ "$(active_state)" = inactive ]
disabled
[ -f /etc/macfand.conf ]
printf '\n# local lifecycle qualification sentinel\n' >> /etc/macfand.conf
echo 'Fresh install remained disabled and inactive: PASS'
stage=upgrade-fixture

# Repack the same payload with a higher version only for upgrade testing.
# This is an ephemeral fixture, not a release or redistributable artifact.
dpkg-deb -R "$pkg" "$tmp/upgrade"
next="$version+vmtest1"
dpkg --compare-versions "$next" gt "$version"
sed -i "s/^Version:.*/Version: $next/" "$tmp/upgrade/DEBIAN/control"
dpkg-deb --root-owner-group --build "$tmp/upgrade" "$tmp/upgrade.deb"

# Replace the daemon with an inert sleep process before testing active-unit
# behavior. Never start the real macfand binary, even in the VM.
stage=dummy-start
mkdir "$override_dir"
override_created=1
cat > "$override_dir/90-vm-test.conf" <<'EOF'
[Service]
ExecStart=
ExecStart=/usr/bin/sleep infinity
ExecReload=
Restart=no
EOF
systemctl daemon-reload
exec_start=$(systemctl show --property=ExecStart --value macfand.service)
case "$exec_start" in
    *path=/usr/bin/sleep*) ;;
    *) echo 'Dummy ExecStart not loaded; refusing to start.' >&2; exit 1 ;;
esac
case "$exec_start" in
    */usr/bin/macfand*) echo 'Real daemon still configured; refusing.' >&2; exit 1 ;;
esac
dummy_started=1
systemctl start macfand.service
# Type=simple can report success before the process has executed sleep.
# Wait for both the active state and the actual inert executable.
expected_exe=$(readlink -f /usr/bin/sleep)
i=0
while :; do
    pid=$(main_pid)
    if [ "$(active_state)" = active ] && [ "$pid" -gt 0 ] &&
       [ "$(readlink -f "/proc/$pid/exe" 2>/dev/null || true)" = "$expected_exe" ]; then
        break
    fi
    i=$((i+1))
    if [ "$i" -ge 100 ]; then
        echo 'Inert dummy did not reach active sleep state in five seconds.' >&2
        exit 1
    fi
    sleep 0.05
done
echo 'Inert service active: PASS'
stage=upgrade

# Upgrade must preserve configuration and not restart the active dummy.
dpkg -i "$tmp/upgrade.deb"
[ "$(dpkg-query -W -f='${Version}' macfand)" = "$next" ]
grep -Fq 'local lifecycle qualification sentinel' /etc/macfand.conf
[ "$(main_pid)" = "$pid" ]
[ "$(active_state)" = active ]
disabled
echo 'Upgrade preserved configuration and dummy PID: PASS'
stage=active-removal

# Removing an active controller is prohibited by the candidate prerm.
if dpkg -r macfand >"$tmp/removal.log" 2>&1; then
    echo 'Unexpected package removal while dummy was active.' >&2
    exit 1
fi
grep -Fq 'macfand is not stopped' "$tmp/removal.log"
[ "$(main_pid)" = "$pid" ]
echo 'Active removal refused: PASS'
stage=inactive-removal

# Stop only the known dummy, then verify remove preserves config and purge
# removes it. The override is cleaned up by the trap.
systemctl stop macfand.service
dummy_started=0
[ "$(active_state)" = inactive ]
dpkg -r macfand
[ -f /etc/macfand.conf ]
[ ! -e /usr/bin/macfand ]
dpkg --purge macfand
[ ! -e /etc/macfand.conf ]
echo 'Debian disposable-VM lifecycle tests PASS (inert service only)'
