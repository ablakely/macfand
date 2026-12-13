#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
root="$tmp/hwmon"
power="$tmp/power_supply"
mkdir -p "$root/hwmon0" "$root/hwmon1/device" "$root/hwmon2/device/power" "$power/BAT0"
echo Battery > "$power/BAT0/type"
echo 255 > "$power/BAT0/temp"

cat > "$root/hwmon0/name" <<'EOF'
coretemp
EOF
cat > "$root/hwmon0/temp1_label" <<'EOF'
Package id 0
EOF
cat > "$root/hwmon0/temp1_input" <<'EOF'
70000
EOF

cat > "$root/hwmon1/name" <<'EOF'
applesmc
EOF
cat > "$root/hwmon1/pwm1_enable" <<'EOF'
2
EOF
cat > "$root/hwmon1/pwm2_enable" <<'EOF'
2
EOF
for fan in 1 2; do
    echo 2000 > "$root/hwmon1/fan${fan}_min"
    echo 6000 > "$root/hwmon1/fan${fan}_max"
    echo 2000 > "$root/hwmon1/fan${fan}_target"
    echo 2000 > "$root/hwmon1/fan${fan}_input"
done
echo TCXC > "$root/hwmon1/temp1_label"
echo 65000 > "$root/hwmon1/temp1_input"

cat > "$root/hwmon2/name" <<'EOF'
amdgpu
EOF
cat > "$root/hwmon2/temp1_label" <<'EOF'
junction
EOF
cat > "$root/hwmon2/temp1_input" <<'EOF'
88000
EOF
cat > "$root/hwmon2/device/power/runtime_status" <<'EOF'
suspended
EOF

cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude \
    "-DHWMON_DIR=\"$root\"" \
    "-DPOWERSUPPLY_DIR=\"$power\"" \
    tests/external-hwmon.c src/applesmc.c src/control.c src/util.c -lm ${LDFLAGS:-} \
    -Wl,--wrap=read -o "$tmp/test"
"$tmp/test"
