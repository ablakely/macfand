#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cc -std=gnu99 -Wall -Wextra -Iinclude $(pkg-config --cflags libsystemd) tests/dbus.c src/dbus_api.c $(pkg-config --libs libsystemd) -o "$tmp/dbus-test"
dbus-run-session -- sh -c 'export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"; exec "$1"' sh "$tmp/dbus-test"
echo 'private D-Bus tests PASS'
