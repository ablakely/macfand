#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
root="$tmp/hwmon"
mkdir -p "$root"
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude "-DHWMON_DIR=\"$root\"" \
    tests/discovery.c tests/fail-calloc.c src/applesmc.c src/util.c -Wl,--wrap=calloc -lm ${LDFLAGS:-} -o "$tmp/discovery-test"
put() { printf '%s\n' "$3" > "$2/$1"; }
expect_reject() {
    set +e
    "$tmp/discovery-test"
    status=$?
    set -e
    if [ "$status" -eq 0 ]; then
        echo "discovery unexpectedly accepted fixture: $1" >&2
        exit 1
    fi
    if [ "$status" -ge 128 ]; then
        echo "discovery crashed for fixture $1 (status $status)" >&2
        exit 1
    fi
    rm -rf "$root"/*
}

for alloc in 1 2; do
    set +e
    MACFAND_FAIL_CALLOC_AT="$alloc" "$tmp/discovery-test"
    status=$?
    set -e
    if [ "$status" -eq 0 ]; then
        echo "discovery unexpectedly survived allocation failure $alloc" >&2
        exit 1
    fi
    if [ "$status" -ge 128 ]; then
        echo "discovery crashed for allocation failure $alloc (status $status)" >&2
        exit 1
    fi
done

mkdir -p "$root/hwmon0"
put name "$root/hwmon0" applesmc
put fan1_min "$root/hwmon0" -1
put fan1_max "$root/hwmon0" 5000
expect_reject contradictory-rpm-bounds

mkdir -p "$root/hwmon0"
put name "$root/hwmon0" applesmc
put fan2_min "$root/hwmon0" 1000
put fan2_max "$root/hwmon0" 5000
expect_reject sparse-fan-numbering

mkdir -p "$root/hwmon0"
put name "$root/hwmon0" applesmc
put fan1_min "$root/hwmon0" 1000
put fan1_max "$root/hwmon0" 5000
expect_reject missing-control-attributes

mkdir -p "$root/hwmon0"
put name "$root/hwmon0" applesmc
put fan1_min "$root/hwmon0" 1000
put fan1_max "$root/hwmon0" 5000
put fan1_target "$root/hwmon0" 1000
put pwm1_enable "$root/hwmon0" 2
chmod 444 "$root/hwmon0/fan1_target" "$root/hwmon0/pwm1_enable"
expect_reject read-only-controls

mkdir -p "$root/hwmon0"
put name "$root/hwmon0" applesmc
put fan1_min "$root/hwmon0" 1000
put fan1_max "$root/hwmon0" 5000
put fan1_target "$root/hwmon0" 1000
put pwm1_enable "$root/hwmon0" 1
expect_reject already-manual-fan

mkdir -p "$root/hwmon0"
put name "$root/hwmon0" applesmc
put fan1_min "$root/hwmon0" 1000
put fan1_max "$root/hwmon0" 5000
put fan1_target "$root/hwmon0" 1000
put pwm1_enable "$root/hwmon0" 2
put temp1_label "$root/hwmon0" TCXC
put temp1_input "$root/hwmon0" 50000
chmod 000 "$root/hwmon0/temp1_input"
expect_reject unreadable-sensor

mkdir -p "$root/hwmon0"
put name "$root/hwmon0" applesmc
put fan1_min "$root/hwmon0" 1000
put fan1_max "$root/hwmon0" 5000
put fan1_target "$root/hwmon0" 1000
put pwm1_enable "$root/hwmon0" 2
expect_reject sensorless-device

echo 'discovery rejection tests PASS'
