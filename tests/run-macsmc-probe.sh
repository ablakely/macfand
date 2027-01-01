#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
d="$tmp/hwmon/hwmon0"
mkdir -p "$d"
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude "-DHWMON_DIR=\"$tmp/hwmon\"" \
    tests/macsmc-probe.c src/applesmc.c src/control.c src/util.c -lm ${LDFLAGS:-} -o "$tmp/test"
printf 'macsmc_hwmon\n' > "$d/name"
printf '500\n' > "$d/fan1_min"
printf '3000\n' > "$d/fan1_max"
printf '1400\n' > "$d/fan1_input"
printf '1400\n' > "$d/fan1_target"
printf 'GPU 0 Die Cooked Temperature (TG0D)\n' > "$d/temp1_label"
printf '55000\n' > "$d/temp1_input"
printf 'CPU proximity\n' > "$d/temp105_label"
printf '50000\n' > "$d/temp105_input"
"$tmp/test" good
test "$(cat "$d/fan1_target")" = 1400
printf '0\n' > "$d/fan1_min"
"$tmp/test" reject
printf '500\n' > "$d/fan1_min"
mkdir "$tmp/hwmon/hwmon1"
printf 'macsmc_hwmon\n' > "$tmp/hwmon/hwmon1/name"
"$tmp/test" reject
rm -r "$tmp/hwmon/hwmon1"
printf '500\n' > "$d/fan100_min"
"$tmp/test" reject
rm "$d/fan100_min"
printf '1400 junk\n' > "$d/fan1_target"
"$tmp/test" reject
echo 'macsmc read-only integration fixtures PASS'
