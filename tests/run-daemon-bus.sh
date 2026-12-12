#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
buspid=
daemonpid=
cleanup() {
    [ -z "$daemonpid" ] || kill "$daemonpid" 2>/dev/null || true
    [ -z "$buspid" ] || kill "$buspid" 2>/dev/null || true
    wait 2>/dev/null || true
    rm -rf "$tmp"
}
trap cleanup EXIT HUP INT TERM

hw="$tmp/hwmon"
mkdir -p "$hw/hwmon0" "$tmp/profiles"
printf 'applesmc\n' > "$hw/hwmon0/name"
printf '2\n' > "$hw/hwmon0/pwm1_enable"
printf '1000\n' > "$hw/hwmon0/fan1_target"
printf '1000\n' > "$hw/hwmon0/fan1_input"
printf '1000\n' > "$hw/hwmon0/fan1_min"
printf '4000\n' > "$hw/hwmon0/fan1_max"
printf 'TCXC\n' > "$hw/hwmon0/temp1_label"
printf '50000\n' > "$hw/hwmon0/temp1_input"

cat > "$tmp/macfand.conf" <<EOF
config: { modelID = "test1,1"; profileDir = "$tmp/profiles"; polling_interval = 1; };
EOF
cat > "$tmp/profiles/test1,1.conf" <<'EOF'
profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; }); fan_desc = ({ num = 1; value = "Fan"; }); };
presets = { temp_avg_floor = 30; temp_avg_ceiling = 70; fan_ctrl = ({ use_avg = true; min_speed = 1000; max_speed = 3000; }); };
EOF

cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude -DWITH_DBUS \
    "-DHWMON_DIR=\"$hw\"" "-DCFG_FILE=\"$tmp/macfand.conf\"" \
    "-DPID_FILE=\"$tmp/macfand.pid\"" \
    src/applesmc.c src/config.c src/control.c src/dbus_api.c src/logger.c \
    src/macfan.c src/util.c -lconfig -lm $(pkg-config --cflags --libs libsystemd) \
    ${LDFLAGS:-} -o "$tmp/macfand-test"
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} $(pkg-config --cflags libsystemd) tests/dbus-flood.c \
    $(pkg-config --libs libsystemd) ${LDFLAGS:-} -o "$tmp/dbus-flood"

start_bus() {
    dbus-daemon --session --address="unix:path=$tmp/bus" --nofork >"$tmp/bus.log" 2>&1 &
    buspid=$!
    i=0
    while [ ! -S "$tmp/bus" ] && [ "$i" -lt 50 ]; do sleep 0.02; i=$((i+1)); done
    [ -S "$tmp/bus" ]
}
call_version() {
    DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" gdbus call --system \
        --dest org.maccontrol.Macfand1 --object-path /org/maccontrol/Macfand1 \
        --method org.maccontrol.Macfand1.GetVersion >/dev/null
}

DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/macfand-test" -n -d >"$tmp/macfand.log" 2>&1 &
daemonpid=$!
sleep 0.2 # daemon must tolerate an unavailable bus during initial startup
start_bus
i=0
until call_version 2>/dev/null; do
    kill -0 "$daemonpid"
    [ "$i" -lt 100 ] || { cat "$tmp/macfand.log" >&2; exit 1; }
    sleep 0.05; i=$((i+1))
done

if DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/macfand-test" -n -d >"$tmp/duplicate.log" 2>&1; then
    echo 'duplicate foreground daemon unexpectedly acquired ownership' >&2
    exit 1
fi

# Saturate service dispatch while verifying that thermal deadlines still run.
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/dbus-flood" 2000 & flood1=$!
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/dbus-flood" 2000 & flood2=$!
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/dbus-flood" 2000 & flood3=$!
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/dbus-flood" 2000 & flood4=$!
printf '70000\n' > "$hw/hwmon0/temp1_input"
i=0
while [ "$(cat "$hw/hwmon0/fan1_target")" -ne 3000 ]; do
    kill -0 "$daemonpid"
    [ "$i" -lt 60 ] || { echo 'thermal control deadline starved under D-Bus traffic' >&2; exit 1; }
    sleep 0.05; i=$((i+1))
done
wait "$flood1"; wait "$flood2"; wait "$flood3"; wait "$flood4"

kill "$buspid"
wait "$buspid" 2>/dev/null || true
buspid=
rm -f "$tmp/bus"
sleep 2.2
start_bus
i=0
until call_version 2>/dev/null; do
    kill -0 "$daemonpid"
    [ "$i" -lt 100 ] || { cat "$tmp/macfand.log" >&2; exit 1; }
    sleep 0.05; i=$((i+1))
done

kill -TERM "$daemonpid"
wait "$daemonpid"
daemonpid=
[ "$(cat "$hw/hwmon0/pwm1_enable")" = 2 ]
echo 'synthetic daemon D-Bus restart test PASS'
