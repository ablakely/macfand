#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude $(pkg-config --cflags libsystemd) \
    tests/dbus.c src/dbus_api.c src/control.c src/applesmc.c src/util.c \
    -lm $(pkg-config --libs libsystemd) ${LDFLAGS:-} -o "$tmp/dbus-test"
dbus-run-session -- sh -c 'export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"; exec "$1"' sh "$tmp/dbus-test"
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude -DMACFAND_TEST_AUTH_TIMEOUT \
    -DMACFAND_POLKIT_TIMEOUT_USEC=200000ULL $(pkg-config --cflags libsystemd) \
    tests/dbus.c src/dbus_api.c src/control.c src/applesmc.c src/util.c \
    -lm $(pkg-config --libs libsystemd) ${LDFLAGS:-} -o "$tmp/dbus-timeout-test"
dbus-run-session -- sh -c 'export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"; exec "$1"' sh "$tmp/dbus-timeout-test"
echo 'private D-Bus tests PASS'
