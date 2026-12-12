#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
mkdir -p "$tmp/profiles"
cp machines/macpro5,1.conf "$tmp/profiles/"
printf 'not a valid config {' > "$tmp/profiles/malformed.conf"
: > "$tmp/profiles/empty.conf"
printf 'not a valid config {' > "$tmp/profiles/macfand-bad.conf"
printf 'config: { temp_hysteresis = 99; };\n' > "$tmp/profiles/macfand-hysteresis.conf"
printf 'config: { history_samples = 99; };\n' > "$tmp/profiles/macfand-historybad.conf"
printf 'config: { history_samples = 0; };\n' > "$tmp/profiles/macfand-historyzero.conf"
printf 'config: { rampup_step = -1; };\n' > "$tmp/profiles/macfand-rampupbad.conf"
cat > "$tmp/profiles/macfand.conf" <<'EOF'
    config: { polling_interval = 0; rampdown_deadband = 100; rampdown_step = 250; rampup_step = 100; temp_hysteresis = 1; history_samples = 12; fan_ctrl = ({ fan_sensors = (
"ABCDEFGHIJKLMNOPQRSTUVWX", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K"); }); };
EOF
python3 - "$tmp/profiles/limits.conf" <<'PY'
import sys
p=sys.argv[1]
with open(p,'w') as f:
    f.write('profile = { sensor_desc = ( { sensor = "' + 'S'*40 + '"; value = "' + 'D'*700 + '"; } ); fan_desc = (')
    f.write(','.join('{ num = %d; value = "Fan %d"; }'%(i+1,i+1) for i in range(24)))
    f.write('); }; presets = { fan_ctrl = (')
    f.write(','.join('{ floor = 40; ceiling = 80; min_speed = 500; max_speed = 5000; }' for _ in range(24)))
    f.write('); };')
PY
cc -std=gnu99 -Wall -Wextra -Iinclude ${CFLAGS:-} tests/profile.c tests/fail-calloc.c src/config.c src/util.c -Wl,--wrap=calloc -lconfig -lm ${LDFLAGS:-} -o "$tmp/profile-test"
for model in missing malformed empty unsupported traversal; do "$tmp/profile-test" "$tmp/profiles" "$model"; done
"$tmp/profile-test" "$tmp/profiles" pathlong
"$tmp/profile-test" "$tmp/profiles/macfand.conf" config
"$tmp/profile-test" "$tmp/profiles/macfand-bad.conf" configbad
"$tmp/profile-test" "$tmp/profiles/macfand-hysteresis.conf" confighyst
"$tmp/profile-test" "$tmp/profiles/macfand-historybad.conf" historybad
"$tmp/profile-test" "$tmp/profiles/macfand-historyzero.conf" historyzero
"$tmp/profile-test" "$tmp/profiles/macfand-rampupbad.conf" rampupbad
"$tmp/profile-test" "$PWD/macfand.conf" configdefaults
"$tmp/profile-test" "$tmp/profiles" limits
"$tmp/profile-test" "$tmp/profiles" macpro5,1
"$tmp/profile-test" "$tmp/profiles" alloc-profile
"$tmp/profile-test" "$tmp/profiles" alloc-default
echo 'profile tests PASS'
