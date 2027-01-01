#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
root="$tmp/hwmon"
mkdir -p "$root"
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude "-DHWMON_DIR=\"$root\"" \
    tests/sensor-inventory.c src/applesmc.c src/control.c src/util.c -lm ${LDFLAGS:-} -o "$tmp/test"
for abi in legacy modern; do
    rm -rf "$root"/*
    mkdir -p "$root/hwmon0/device" "$root/hwmon1"
    if [ "$abi" = legacy ]; then d="$root/hwmon0/device"; else d="$root/hwmon0"; fi
    printf 'applesmc\n' > "$d/name"
    for fan in 1 2; do
        printf '2000\n' > "$d/fan${fan}_min"
        printf '6000\n' > "$d/fan${fan}_max"
        printf '2000\n' > "$d/fan${fan}_input"
        if [ "$abi" = legacy ]; then
            printf '0\n' > "$d/fan${fan}_manual"
            printf '2000\n' > "$d/fan${fan}_output"
        else
            printf '2\n' > "$d/pwm${fan}_enable"
            printf '2000\n' > "$d/fan${fan}_target"
        fi
    done
    i=103
    while [ "$i" -gt 0 ]; do
        printf 'S%s\n' "$i" > "$d/temp${i}_label"
        printf '50000\n' > "$d/temp${i}_input"
        i=$((i - 1))
    done
    printf 'HIGH\n' > "$d/temp4096_label"
    printf '95000\n' > "$d/temp4096_input"
    printf 'coretemp\n' > "$root/hwmon1/name"
    printf 'Package id 0\n' > "$root/hwmon1/temp8192_label"
    printf '60000\n' > "$root/hwmon1/temp8192_input"
    "$tmp/test" "$d" accept
    # Restore high channel for independent rejection cases.
    printf '95000\n' > "$d/temp4096_input"
    printf 'X\n' > "$d/temp0_label"
    "$tmp/test" "$d" reject
    rm "$d/temp0_label"
    printf 'X\n' > "$d/temp01_label"
    "$tmp/test" "$d" reject
    rm "$d/temp01_label"
    printf 'X\n' > "$d/temp2147483648_label"
    "$tmp/test" "$d" reject
    rm "$d/temp2147483648_label"
    printf 'bad\000label\n' > "$d/temp4096_label"
    "$tmp/test" "$d" reject
    printf 'HIGH\n' > "$d/temp4096_label"
    # A label-less input is not silently omitted.
    rm "$d/temp4096_label"
    "$tmp/test" "$d" reject
    printf 'HIGH\n' > "$d/temp4096_label"
    # 513 unique channels exceed the explicit inventory bound.
    i=104
    while [ "$i" -le 512 ]; do
        printf 'S%s\n' "$i" > "$d/temp${i}_label"
        printf '50000\n' > "$d/temp${i}_input"
        i=$((i + 1))
    done
    "$tmp/test" "$d" reject
    if [ "$abi" = legacy ]; then
        [ "$(cat "$d/fan1_manual")" = 0 ] && [ "$(cat "$d/fan1_output")" = 2000 ]
    else
        [ "$(cat "$d/pwm1_enable")" = 2 ] && [ "$(cat "$d/fan1_target")" = 2000 ]
    fi
done
echo 'sparse sensor inventory tests PASS'
