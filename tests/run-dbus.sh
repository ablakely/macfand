#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
version=$(sed -n 's/^VERSION = //p' Makefile | head -n 1)
[ -n "$version" ]
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude -DMACFAND_VERSION="\"$version\"" $(pkg-config --cflags libsystemd) \
    tests/dbus.c src/dbus_api.c src/control.c src/applesmc.c src/util.c \
    -lm $(pkg-config --libs libsystemd) ${LDFLAGS:-} -o "$tmp/dbus-test"
dbus-run-session -- sh -c 'export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"; exec "$1"' sh "$tmp/dbus-test"

# System buses deny method calls by default. Exercise the packaged destination
# rule with that default policy; map root ownership to this test account so the
# unprivileged fixture can own the service without running as root.
test_user=$(id -un)
sed "s/user=\"root\"/user=\"$test_user\"/" data/org.maccontrol.Macfand1.conf > "$tmp/macfand-policy.conf"
mkdir "$tmp/socket-dir"
cat > "$tmp/strict-bus.conf" <<EOF
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-BUS Bus Configuration 1.0//EN"
 "https://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:dir=$tmp/socket-dir</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow user="*"/>
    <deny own="*"/>
    <deny send_type="method_call"/>
    <allow send_type="signal"/>
    <allow send_requested_reply="true" send_type="method_return"/>
    <allow send_requested_reply="true" send_type="error"/>
    <allow send_destination="org.freedesktop.DBus"/>
    <allow send_destination="org.freedesktop.PolicyKit1" send_type="method_call"/>
    <allow receive_type="method_call"/>
    <allow receive_type="method_return"/>
    <allow receive_type="error"/>
    <allow receive_type="signal"/>
  </policy>
  <include>$tmp/macfand-policy.conf</include>
  <policy user="$test_user">
    <allow own="org.freedesktop.PolicyKit1"/>
    <allow send_destination="org.freedesktop.PolicyKit1" send_type="method_call"/>
  </policy>
</busconfig>
EOF
if command -v xmllint >/dev/null 2>&1; then
    xmllint --noout --nonet "$tmp/strict-bus.conf"
fi
dbus-daemon --config-file="$tmp/strict-bus.conf" --fork \
    --print-address=1 --print-pid=1 > "$tmp/bus-start"
bus_address=$(sed -n '1p' "$tmp/bus-start")
bus_pid=$(sed -n '2p' "$tmp/bus-start")
trap 'kill "$bus_pid" 2>/dev/null || true; rm -rf "$tmp"' EXIT HUP INT TERM
DBUS_SYSTEM_BUS_ADDRESS="$bus_address" "$tmp/dbus-test"

cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude -DMACFAND_VERSION="\"$version\"" -DMACFAND_TEST_AUTH_TIMEOUT \
    -DMACFAND_POLKIT_TIMEOUT_USEC=200000ULL $(pkg-config --cflags libsystemd) \
    tests/dbus.c src/dbus_api.c src/control.c src/applesmc.c src/util.c \
    -lm $(pkg-config --libs libsystemd) ${LDFLAGS:-} -o "$tmp/dbus-timeout-test"
dbus-run-session -- sh -c 'export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"; exec "$1"' sh "$tmp/dbus-timeout-test"
echo 'private D-Bus tests PASS'
