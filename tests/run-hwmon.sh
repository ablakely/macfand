#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
mkdir -p "$tmp/hwmon"
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude \
    "-DHWMON_DIR=\"$tmp/hwmon\"" \
    tests/hwmon.c src/applesmc.c src/control.c src/util.c -lm ${LDFLAGS:-} \
    -Wl,--wrap=write -Wl,--wrap=read -Wl,--wrap=clock_gettime -o "$tmp/test"

for abi in legacy modern modern5; do
    mkdir -p "$tmp/hwmon/hwmon0" "$tmp/hwmon/hwmon1/device"
    echo other-hwmon > "$tmp/hwmon/hwmon0/name"
    echo 18000 > "$tmp/hwmon/hwmon0/fan1_min"
    echo 22000 > "$tmp/hwmon/hwmon0/fan1_max"
    if [ "$abi" = legacy ]; then
        d="$tmp/hwmon/hwmon1/device"
        echo 0 > "$d/fan1_manual"
        echo 2000 > "$d/fan1_output"
    else
        d="$tmp/hwmon/hwmon1"
        if [ "$abi" = modern5 ]; then
            echo 5 > "$d/pwm1_enable"
        else
            echo 2 > "$d/pwm1_enable"
        fi
        echo 2000 > "$d/fan1_target"
    fi
    echo applesmc > "$d/name"
    echo 2000 > "$d/fan1_min"
    echo 6000 > "$d/fan1_max"
    echo 2000 > "$d/fan1_input"
    echo TCXC > "$d/temp1_label"
    echo 65000 > "$d/temp1_input"
    echo TG0D > "$d/temp3_label"
    echo 55000 > "$d/temp3_input"
    echo BAD > "$d/temp4_label"
    echo -127000 > "$d/temp4_input"
    "$tmp/test" "$d" "$abi"
    rm -rf "$tmp/hwmon/hwmon0" "$tmp/hwmon/hwmon1" "$tmp/hwmon/hwmon1-old"
done
