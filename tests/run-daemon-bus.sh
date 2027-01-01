#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
for tool in dbus-daemon gdbus python3; do
    command -v "$tool" >/dev/null 2>&1 || { echo "Missing synthetic daemon test dependency: $tool" >&2; exit 1; }
done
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
mkdir -p "$hw/hwmon0" "$tmp/profiles" "$tmp/proc"
printf 'applesmc\n' > "$hw/hwmon0/name"
printf '2\n' > "$hw/hwmon0/pwm1_enable"
printf '1000\n' > "$hw/hwmon0/fan1_target"
printf '1000\n' > "$hw/hwmon0/fan1_input"
printf '1000\n' > "$hw/hwmon0/fan1_min"
printf '4000\n' > "$hw/hwmon0/fan1_max"
printf 'TCXC\n' > "$hw/hwmon0/temp1_label"
printf '50000\n' > "$hw/hwmon0/temp1_input"

cat > "$tmp/macfand.conf" <<EOF
config: { modelID = "test1,1"; profileDir = "$tmp/profiles"; polling_interval = 30; };
EOF
cat > "$tmp/profiles/test1,1.conf" <<'EOF'
profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; }); fan_desc = ({ num = 1; value = "Fan"; }); };
presets = { temp_avg_floor = 30; temp_avg_ceiling = 70; fan_ctrl = ({ use_avg = true; min_speed = 1000; max_speed = 3000; }); };
EOF

cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude -DWITH_DBUS \
    "-DHWMON_DIR=\"$hw\"" "-DCFG_FILE=\"$tmp/macfand.conf\"" \
    "-DPROC_DIR=\"$tmp/proc\"" \
    "-DPID_FILE=\"$tmp/macfand.pid\"" \
    src/applesmc.c src/config.c src/control.c src/dbus_api.c src/logger.c \
    src/macfan.c src/util.c tests/fail-calloc.c tests/fail-clock.c \
    -Wl,--wrap=calloc -Wl,--wrap=clock_gettime -lconfig -lm $(pkg-config --cflags --libs libsystemd) \
    ${LDFLAGS:-} -o "$tmp/macfand-test"
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} $(pkg-config --cflags libsystemd) tests/dbus-flood.c \
    $(pkg-config --libs libsystemd) ${LDFLAGS:-} -o "$tmp/dbus-flood"

# A failed process-table check must fail closed, and known fan-control daemons
# must prevent acquisition even on synthetic hardware. The temporary table
# keeps this check isolated from host state.
rm -rf "$tmp/proc"
if "$tmp/macfand-test" -n -d >"$tmp/proc-unavailable.log" 2>&1; then
    echo 'macfand unexpectedly started without a readable process table' >&2
    exit 1
else
    status=$?
fi
[ "$status" -eq 75 ]
grep -q 'Cannot inspect process table' "$tmp/proc-unavailable.log"
[ ! -e "$tmp/macfand.pid" ]
mkdir -p "$tmp/proc"
mkdir -p "$tmp/proc/4243/comm"
if "$tmp/macfand-test" -n -d >"$tmp/proc-unreadable.log" 2>&1; then
    echo 'macfand unexpectedly started with an unreadable process identity' >&2
    exit 1
else
    status=$?
fi
[ "$status" -eq 75 ]
grep -q 'Process table inspection failed' "$tmp/proc-unreadable.log"
[ ! -e "$tmp/macfand.pid" ]
[ "$(cat "$hw/hwmon0/pwm1_enable")" = 2 ]
rm -rf "$tmp/proc/4243"
mkdir -p "$tmp/proc/4242"
for controller in mbpfan macfanctld macfan fancontrol thinkfan; do
    printf '%s\n' "$controller" > "$tmp/proc/4242/comm"
    if "$tmp/macfand-test" -n -d >"$tmp/competing-$controller.log" 2>&1; then
        echo "macfand unexpectedly started with competing controller $controller" >&2
        exit 1
    else
        status=$?
    fi
    [ "$status" -eq 75 ]
    grep -q "competing fan controller '$controller'" "$tmp/competing-$controller.log"
    [ ! -e "$tmp/macfand.pid" ]
    [ "$(cat "$hw/hwmon0/pwm1_enable")" = 2 ]
    [ "$(cat "$hw/hwmon0/fan1_target")" = 1000 ]
done
rm -rf "$tmp/proc/4242"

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

# SIGHUP re-execs in place; PID and instance ownership must remain continuous.
# Restore a short interval for the deadline/flood test after proving startup bus
# reconnection is not delayed by this daemon's 30-second cooling interval.
cat > "$tmp/macfand.conf" <<EOF
config: { modelID = "test1,1"; profileDir = "$tmp/profiles"; polling_interval = 1; };
EOF
kill -HUP "$daemonpid"
i=0
until call_version 2>/dev/null; do
    kill -0 "$daemonpid"
    [ "$i" -lt 100 ] || { cat "$tmp/macfand.log" >&2; exit 1; }
    sleep 0.05; i=$((i+1))
done
[ "$(cat "$tmp/macfand.pid")" = "$daemonpid" ]
if DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/macfand-test" -n -d >"$tmp/duplicate-reload.log" 2>&1; then
    echo 'duplicate daemon acquired ownership during/after reload' >&2
    exit 1
fi

# Sustain request traffic while measuring repeated control deadlines.
python3 tests/measure-deadline.py "$hw/hwmon0/fan1_target" 3000 >"$tmp/deadline.log" & monitorpid=$!
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/dbus-flood" 0 & flood1=$!
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/dbus-flood" 0 & flood2=$!
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/dbus-flood" 0 & flood3=$!
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/dbus-flood" 0 & flood4=$!
printf '70000\n' > "$hw/hwmon0/temp1_input"
wait "$monitorpid"
cat "$tmp/deadline.log"
kill "$flood1" "$flood2" "$flood3" "$flood4"
wait "$flood1" 2>/dev/null || true
wait "$flood2" 2>/dev/null || true
wait "$flood3" 2>/dev/null || true
wait "$flood4" 2>/dev/null || true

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

# Failed firmware-mode restoration on reload must stop rather than exec a new
# controller. The fixture directory makes the control-mode write fail.
mv "$hw/hwmon0/pwm1_enable" "$tmp/pwm1_enable.saved"
mkdir "$hw/hwmon0/pwm1_enable"
kill -HUP "$daemonpid"
if wait "$daemonpid"; then
    echo 'daemon unexpectedly reloaded after firmware-mode restoration failed' >&2
    exit 1
fi
daemonpid=
grep -q 'Cannot reload while firmware fan control restoration has failed' "$tmp/macfand.log"
[ ! -e "$tmp/macfand.pid" ]
rmdir "$hw/hwmon0/pwm1_enable"
mv "$tmp/pwm1_enable.saved" "$hw/hwmon0/pwm1_enable"
[ "$(cat "$hw/hwmon0/pwm1_enable")" = 1 ]
# Simulate firmware resuming control after process exit.
printf '2\n' > "$hw/hwmon0/pwm1_enable"

# Invalid HUP reload must relinquish hardware back to firmware and release the
# lock before exiting; it must not leave the old configuration running.
DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/macfand-test" -n -d >"$tmp/macfand.log" 2>&1 &
daemonpid=$!
i=0
until call_version 2>/dev/null; do
    kill -0 "$daemonpid"
    [ "$i" -lt 100 ] || { cat "$tmp/macfand.log" >&2; exit 1; }
    sleep 0.05; i=$((i+1))
done
printf 'not a valid config {' > "$tmp/macfand.conf"
kill -HUP "$daemonpid"
wait "$daemonpid" || true
daemonpid=
[ "$(cat "$hw/hwmon0/pwm1_enable")" = 2 ]
[ ! -e "$tmp/macfand.pid" ]

# A monotonic-clock failure must take the ordinary restoration and cleanup path
# rather than continuing with an undefined deadline or sleeping past it.
cat > "$tmp/macfand.conf" <<EOF
config: { modelID = "test1,1"; profileDir = "$tmp/profiles"; polling_interval = 1; };
EOF
clock_failure="$tmp/fail-clock.now"
rm -f "$clock_failure"
MACFAND_FAIL_CLOCK_FILE="$clock_failure" DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" \
    "$tmp/macfand-test" -n -d >"$tmp/clock-failure.log" 2>&1 &
daemonpid=$!
i=0
until call_version 2>/dev/null; do
    kill -0 "$daemonpid"
    [ "$i" -lt 100 ] || { cat "$tmp/clock-failure.log" >&2; exit 1; }
    sleep 0.05; i=$((i+1))
done
touch "$clock_failure"
if wait "$daemonpid"; then
    echo 'daemon unexpectedly continued after monotonic clock failure' >&2
    exit 1
fi
daemonpid=
grep -q 'macfand CLOCK_MONOTONIC' "$tmp/clock-failure.log"
[ "$(cat "$hw/hwmon0/pwm1_enable")" = 2 ]
[ ! -e "$tmp/macfand.pid" ]

# SIGTERM must interrupt the bus wait, run orderly fan restoration, and release
# the lock rather than relying on syscall restart behavior.
MACFAND_FAIL_CLOCK_FILE="$tmp/no-clock-failure" DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" \
    "$tmp/macfand-test" -n -d >"$tmp/sigterm.log" 2>&1 &
daemonpid=$!
i=0
until call_version 2>/dev/null && [ "$(cat "$hw/hwmon0/pwm1_enable")" = 1 ]; do
    kill -0 "$daemonpid"
    [ "$i" -lt 100 ] || { cat "$tmp/sigterm.log" >&2; exit 1; }
    sleep 0.05; i=$((i+1))
done
kill -TERM "$daemonpid"
wait "$daemonpid"
daemonpid=
[ "$(cat "$hw/hwmon0/pwm1_enable")" = 2 ]
[ ! -e "$tmp/macfand.pid" ]

# The standalone no-D-Bus build uses the monotonic control deadline and must
# restore firmware control when a signal interrupts that absolute wait.
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude \
    "-DHWMON_DIR=\"$hw\"" "-DCFG_FILE=\"$tmp/macfand.conf\"" \
    "-DPROC_DIR=\"$tmp/proc\"" "-DPID_FILE=\"$tmp/macfand-no-dbus.pid\"" \
    src/applesmc.c src/config.c src/control.c src/dbus_stub.c src/logger.c \
    src/macfan.c src/util.c -lconfig -lm ${LDFLAGS:-} -o "$tmp/macfand-no-dbus-test"
cat > "$tmp/macfand.conf" <<EOF
config: { modelID = "test1,1"; profileDir = "$tmp/profiles"; polling_interval = 1; };
EOF
"$tmp/macfand-no-dbus-test" -n -d >"$tmp/no-dbus.log" 2>&1 &
daemonpid=$!
i=0
until [ "$(cat "$hw/hwmon0/pwm1_enable")" = 1 ]; do
    kill -0 "$daemonpid"
    [ "$i" -lt 100 ] || { cat "$tmp/no-dbus.log" >&2; exit 1; }
    sleep 0.02; i=$((i+1))
done
printf '70000\n' > "$hw/hwmon0/temp1_input"
i=0
until [ "$(cat "$hw/hwmon0/fan1_target")" = 3000 ]; do
    kill -0 "$daemonpid"
    [ "$i" -lt 100 ] || { cat "$tmp/no-dbus.log" >&2; exit 1; }
    sleep 0.02; i=$((i+1))
done
kill -TERM "$daemonpid"
wait "$daemonpid"
daemonpid=
[ "$(cat "$hw/hwmon0/pwm1_enable")" = 2 ]
[ ! -e "$tmp/macfand-no-dbus.pid" ]

# A known controller that appears after startup must cause a controlled exit
# and firmware-mode restoration on the next standalone control iteration.
"$tmp/macfand-no-dbus-test" -n -d >"$tmp/runtime-conflict.log" 2>&1 &
daemonpid=$!
i=0
until [ "$(cat "$hw/hwmon0/pwm1_enable")" = 1 ]; do
    kill -0 "$daemonpid"
    [ "$i" -lt 100 ] || { cat "$tmp/runtime-conflict.log" >&2; exit 1; }
    sleep 0.02; i=$((i+1))
done
mkdir -p "$tmp/proc/4242"
printf 'mbpfan\n' > "$tmp/proc/4242/comm"
if wait "$daemonpid"; then
    echo 'daemon unexpectedly continued after a competing controller appeared' >&2
    exit 1
else
    status=$?
fi
daemonpid=
[ "$status" -eq 75 ]
grep -q 'Competing fan controller detected' "$tmp/runtime-conflict.log"
[ "$(cat "$hw/hwmon0/pwm1_enable")" = 2 ]
[ ! -e "$tmp/macfand-no-dbus.pid" ]

# Losing process-table visibility during operation also fails closed and
# returns the synthetic fan to firmware control.
rm -rf "$tmp/proc/4242"
"$tmp/macfand-no-dbus-test" -n -d >"$tmp/runtime-proc-loss.log" 2>&1 &
daemonpid=$!
i=0
until [ "$(cat "$hw/hwmon0/pwm1_enable")" = 1 ]; do
    kill -0 "$daemonpid"
    [ "$i" -lt 100 ] || { cat "$tmp/runtime-proc-loss.log" >&2; exit 1; }
    sleep 0.02; i=$((i+1))
done
mv "$tmp/proc" "$tmp/proc-unavailable"
if wait "$daemonpid"; then
    echo 'daemon unexpectedly continued after process-table loss' >&2
    exit 1
else
    status=$?
fi
daemonpid=
mv "$tmp/proc-unavailable" "$tmp/proc"
[ "$status" -eq 75 ]
grep -q 'Cannot inspect process table' "$tmp/runtime-proc-loss.log"
[ "$(cat "$hw/hwmon0/pwm1_enable")" = 2 ]
[ ! -e "$tmp/macfand-no-dbus.pid" ]

echo 'standalone no-D-Bus signal restoration test PASS'

# Startup rejection after lock acquisition removes the owned PID file.
printf 'not a valid config {' > "$tmp/macfand.conf"
if DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/macfand-test" -n -d >"$tmp/bad-config.log" 2>&1; then
    echo 'malformed config unexpectedly started macfand' >&2
    exit 1
fi
[ ! -e "$tmp/macfand.pid" ]
cat > "$tmp/macfand.conf" <<EOF
config: { modelID = "missing1,1"; profileDir = "$tmp/profiles"; polling_interval = 1; };
EOF

# Fail each allocation in daemon init. Both attempts must exit cleanly before
# taking the instance lock or touching hardware fixtures.
for alloc in 1 2; do
    if MACFAND_FAIL_CALLOC_AT="$alloc" DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/not-running" \
        "$tmp/macfand-test" -n -d >"$tmp/alloc-$alloc.log" 2>&1; then
        echo "daemon unexpectedly survived injected allocation failure $alloc" >&2
        exit 1
    fi
    [ ! -e "$tmp/macfand.pid" ]
done
if DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/macfand-test" -n -d >"$tmp/missing-profile.log" 2>&1; then
    echo 'missing machine profile unexpectedly started macfand' >&2
    exit 1
fi
[ ! -e "$tmp/macfand.pid" ]
cat > "$tmp/macfand.conf" <<EOF
config: { modelID = "test1,1"; profileDir = "$tmp/profiles"; polling_interval = 1; };
EOF
rm "$hw/hwmon0/temp1_label" "$hw/hwmon0/temp1_input"
if DBUS_SYSTEM_BUS_ADDRESS="unix:path=$tmp/bus" "$tmp/macfand-test" -n -d >"$tmp/no-sensors.log" 2>&1; then
    echo 'daemon without sensors unexpectedly started macfand' >&2
    exit 1
fi
[ ! -e "$tmp/macfand.pid" ]
echo 'synthetic daemon D-Bus restart test PASS'
