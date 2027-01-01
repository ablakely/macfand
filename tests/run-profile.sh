#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
mkdir -p "$tmp/profiles"
cp machines/*.conf "$tmp/profiles/"
cat > "$tmp/profiles/macfand-macpro7,1.conf" <<'EOF'
config: {
    modelID = "MacPro7,1";
    fan_ctrl = (
        { fan_sensors = ("TI0d", "TI1d"); },
        { fan_sensors = ("TI0d", "TI1d"); },
        { fan_sensors = ("TI0d", "TI1d"); },
        { fan_sensors = ("TI0d", "TI1d"); }
    );
};
EOF
cat > "$tmp/profiles/macpro7,1.conf" <<'EOF'
profile = {
    sensor_desc = (
        { sensor = "TI0d"; value = "GPU sensor 1"; },
        { sensor = "TI1d"; value = "GPU sensor 2"; }
    );
    fan_desc = (
        { num = 1; value = "Fan 1"; },
        { num = 2; value = "Fan 2"; },
        { num = 3; value = "Fan 3"; },
        { num = 4; value = "Fan 4"; }
    );
};
presets = {
    fan_ctrl = (
        { use_avg = false; fan_sensors = ("TI0d", "TI1d"); },
        { use_avg = false; fan_sensors = ("TI0d", "TI1d"); },
        { use_avg = false; fan_sensors = ("TI0d", "TI1d"); },
        { use_avg = false; fan_sensors = ("TI0d", "TI1d"); }
    );
};
EOF
printf 'not a valid config {' > "$tmp/profiles/malformed.conf"
: > "$tmp/profiles/empty.conf"
printf 'not a valid config {' > "$tmp/profiles/macfand-bad.conf"
printf 'config: { modelID = "MacBookPro11,5-abcdefghijklmnopqrstuvwxyz"; };\n' > "$tmp/profiles/macfand-modeltoolong.conf"
printf 'config: { profileDir = ""; };\n' > "$tmp/profiles/macfand-profileempty.conf"
python3 - "$tmp/profiles/macfand-fancount.conf" <<'PY'
import sys
with open(sys.argv[1], 'w') as f:
    f.write('config: { fan_ctrl = (')
    f.write(','.join('{ use_avg = true; fan_sensors = (); }' for _ in range(19)))
    f.write('); };\n')
PY
python3 - "$tmp/profiles/macfand-pathtoolong.conf" <<'PY'
import sys
with open(sys.argv[1], 'w') as f:
    f.write('config: { profileDir = "' + 'p' * 5000 + '"; };\n')
PY
printf 'config: { temp_hysteresis = 99; };\n' > "$tmp/profiles/macfand-hysteresis.conf"
printf 'config: { history_samples = 99; };\n' > "$tmp/profiles/macfand-historybad.conf"
printf 'config: { history_samples = 0; };\n' > "$tmp/profiles/macfand-historyzero.conf"
printf 'config: { rampup_step = -1; };\n' > "$tmp/profiles/macfand-rampupbad.conf"
printf 'config: { emergency_temp = 80; };\n' > "$tmp/profiles/macfand-emergency.conf"
printf 'config: { emergency_temp = 91; };\n' > "$tmp/profiles/macfand-emergencybad.conf"
printf 'config: { log_level = 99; };\n' > "$tmp/profiles/macfand-loglevelbad.conf"
printf 'config: { polling_interval = 2147483647; };\n' > "$tmp/profiles/macfand-intervalbad.conf"
printf 'config: { polling_interval = 60; };\n' > "$tmp/profiles/macfand-intervalmax.conf"
cat > "$tmp/profiles/macfand.conf" <<'EOF'
    config: { polling_interval = 0; rampdown_deadband = 100; rampdown_step = 250; rampup_step = 100; temp_hysteresis = 1; history_samples = 12; log_level = 2; fan_ctrl = ({ fan_sensors = ("TCXC", "TG0D"); }); };
EOF
printf 'config: { fan_ctrl = ({ fan_sensors = ("TCXC", "TCXC"); }); };\n' > "$tmp/profiles/macfand-duplicate.conf"
printf 'config: { fan_ctrl = (7); };\n' > "$tmp/profiles/macfand-fanscalarelem.conf"
printf 'config: { fan_ctrl = ({ fan_sensors = ("TCXC", "TG0D", "TC0P", "TM0P", "TM8P", "TM8S", "TC0C", "TS0C", "TH0P", "TH1P", "TH2P"); }); };\n' > "$tmp/profiles/macfand-manykeys.conf"
printf 'config: { fan_ctrl = ({ fan_sensors = (); }); };\n' > "$tmp/profiles/macfand-emptygroup.conf"
printf 'config: { fan_ctrl = ({ use_avg = true; fan_sensors = (); }); };\n' > "$tmp/profiles/macfand-empty-average.conf"
printf 'config: { fan_ctrl = ({ fan_sensors = ("TCXC", 7); }); };\n' > "$tmp/profiles/macfand-nonstring.conf"
printf 'config: { fan_ctrl = ({ use_avg = true; fan_sensors = 3; }); };\n' > "$tmp/profiles/macfand-scalar.conf"
printf 'config: { blacklist = (7); };\n' > "$tmp/profiles/macfand-nonstringblacklist.conf"
python3 - "$tmp/profiles/macfand-blacklistcount.conf" <<'PY'
import sys
with open(sys.argv[1], 'w') as f:
    f.write('config: { blacklist = (' + ','.join('"T%03d"' % n for n in range(21)) + '); };\n')
PY
python3 - "$tmp/profiles" <<'PY'
import pathlib, sys
root = pathlib.Path(sys.argv[1])
long_identifier = "A" * 64
(root / "macfand-longkey.conf").write_text('config: { fan_ctrl = ({ fan_sensors = ("%s"); }); };\n' % long_identifier)
(root / "macfand-longblacklistkey.conf").write_text('config: { blacklist = ("%s"); };\n' % long_identifier)
groups = {
    "duplicategroup": '"TCXC", "TCXC"',
    "longgroupkey": '"%s"' % long_identifier,
    "manygroupkeys": ', '.join('"T%03d"' % n for n in range(11)),
    "emptygroup": '',
    "nonstringgroup": '"TCXC", 7',
}
for name, members in groups.items():
    text = '''profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; });
fan_desc = ({ num = 1; value = "Fan"; }); };
presets = { fan_ctrl = ({ use_avg = false; fan_sensors = (%s); }); };
''' % members
    (root / (name + '.conf')).write_text(text)
(root / "missinggroup.conf").write_text('''profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; });
fan_desc = ({ num = 1; value = "Fan"; }); };
presets = { fan_ctrl = ({ use_avg = false; }); };
''')
(root / "scalargroup.conf").write_text('''profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; });
fan_desc = ({ num = 1; value = "Fan"; }); };
presets = { fan_ctrl = ({ use_avg = true; fan_sensors = 3; }); };
''')
(root / "longsensordesc.conf").write_text('''profile = { sensor_desc = ({ sensor = "%s"; value = "CPU"; });
fan_desc = ({ num = 1; value = "Fan"; }); }; presets = { fan_ctrl = ({ use_avg = true; }); };
''' % long_identifier)
(root / "duplicatedesc.conf").write_text('''profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU package"; },
{ sensor = "TCXC"; value = "CPU diode"; }); fan_desc = ({ num = 1; value = "Fan"; }); };
presets = { fan_ctrl = ({ use_avg = true; }); };
''')
blacklist = ','.join('"T%03d"' % n for n in range(21))
(root / "blacklistcount.conf").write_text('''profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; });
fan_desc = ({ num = 1; value = "Fan"; }); }; presets = { blacklist = (%s); fan_ctrl = ({ use_avg = true; }); };
''' % blacklist)
(root / "blacklistbad.conf").write_text('''profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; });
fan_desc = ({ num = 1; value = "Fan"; }); }; presets = { blacklist = (7); fan_ctrl = ({ use_avg = true; }); };
''')
PY
python3 - "$tmp/profiles/limits.conf" <<'PY'
import pathlib, sys
p=sys.argv[1]
root=pathlib.Path(p).parent
with open(p,'w') as f:
    f.write('profile = { sensor_desc = ( { sensor = "' + 'S'*63 + '"; value = "' + 'D'*700 + '"; } ); fan_desc = (')
    f.write(','.join('{ num = %d; value = "Fan %d"; }'%(i+1,i+1) for i in range(18)))
    f.write('); }; presets = { fan_ctrl = (')
    f.write(','.join('{ use_avg = true; floor = 40; ceiling = 80; min_speed = 500; max_speed = 5000; }' for _ in range(18)))
    f.write('); };')
for name, sensor_count, fan_count in [('toomanyfans', 1, 19), ('toomanysensors', 101, 1)]:
    with open(root / (name + '.conf'), 'w') as f:
        sensors = ','.join('{ sensor = "T%03d"; value = "Sensor"; }' % i
                           for i in range(sensor_count))
        fans = ','.join('{ num = %d; value = "Fan"; }' % i for i in range(fan_count))
        controls = ','.join('{ use_avg = true; }' for _ in range(min(fan_count, 18)))
        f.write('profile = { sensor_desc = (' + sensors + '); fan_desc = (' + fans + '); };\n')
        f.write('presets = { fan_ctrl = (' + controls + '); };\n')
(root / 'scalarfancontrol.conf').write_text('''profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; });
fan_desc = ({ num = 1; value = "Fan"; }); }; presets = { fan_ctrl = (7); };\n''')
(root / 'scalarsensordesc.conf').write_text('''profile = { sensor_desc = (7);
fan_desc = ({ num = 1; value = "Fan"; }); }; presets = { fan_ctrl = ({ use_avg = true; }); };\n''')
(root / 'scalarfandesc.conf').write_text('''profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; });
fan_desc = (7); }; presets = { fan_ctrl = ({ use_avg = true; }); };\n''')
PY
cat > "$tmp/profiles/emergencyprofile.conf" <<'EOF'
profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; }); fan_desc = ({ num = 1; value = "Fan"; }); };
presets = { emergency_temp = 82; fan_ctrl = ({ use_avg = true; }); };
EOF
cat > "$tmp/profiles/emergencybadprofile.conf" <<'EOF'
profile = { sensor_desc = ({ sensor = "TCXC"; value = "CPU"; }); fan_desc = ({ num = 1; value = "Fan"; }); };
presets = { emergency_temp = 91; fan_ctrl = ({ use_avg = true; }); };
EOF
cc -std=gnu99 -Wall -Wextra -Iinclude ${CFLAGS:-} tests/profile.c tests/fail-calloc.c src/config.c src/util.c -Wl,--wrap=calloc -lconfig -lm ${LDFLAGS:-} -o "$tmp/profile-test"
for model in missing malformed empty unsupported traversal; do "$tmp/profile-test" "$tmp/profiles" "$model"; done
"$tmp/profile-test" "$tmp/profiles" pathlong
"$tmp/profile-test" "$tmp/profiles/macfand.conf" config
"$tmp/profile-test" "$tmp/profiles/macfand-macpro7,1.conf" configfourfan
"$tmp/profile-test" "$tmp/profiles" macpro71-custom
"$tmp/profile-test" "$tmp/profiles/macfand-bad.conf" configbad
"$tmp/profile-test" "$tmp/profiles/macfand-fanscalarelem.conf" configbad
"$tmp/profile-test" "$tmp/profiles/macfand-modeltoolong.conf" configmodelbad
"$tmp/profile-test" "$tmp/profiles/macfand-profileempty.conf" configpathbad
"$tmp/profile-test" "$tmp/profiles/macfand-pathtoolong.conf" configpathbad
"$tmp/profile-test" "$tmp/profiles/macfand-fancount.conf" configcountbad
for bad in duplicate longkey manykeys emptygroup longblacklistkey nonstringblacklist; do
    "$tmp/profile-test" "$tmp/profiles/macfand-$bad.conf" configbadgroup
done
"$tmp/profile-test" "$tmp/profiles/macfand-blacklistcount.conf" configbad
"$tmp/profile-test" "$tmp/profiles/macfand-empty-average.conf" configemptyavg
"$tmp/profile-test" "$tmp/profiles/macfand-nonstring.conf" configbadgroup
"$tmp/profile-test" "$tmp/profiles/macfand-scalar.conf" configbadgroup
for bad in duplicategroup longgroupkey manygroupkeys emptygroup missinggroup longsensordesc blacklistcount blacklistbad; do
    "$tmp/profile-test" "$tmp/profiles" "badgroup-$bad"
done
for bad in toomanyfans toomanysensors scalarfancontrol scalarsensordesc scalarfandesc; do
    "$tmp/profile-test" "$tmp/profiles" "profilebad-$bad"
done
"$tmp/profile-test" "$tmp/profiles" badgroup-nonstringgroup
"$tmp/profile-test" "$tmp/profiles" badgroup-scalargroup
"$tmp/profile-test" "$tmp/profiles/macfand-hysteresis.conf" confighyst
"$tmp/profile-test" "$tmp/profiles/macfand-historybad.conf" historybad
"$tmp/profile-test" "$tmp/profiles/macfand-historyzero.conf" historyzero
"$tmp/profile-test" "$tmp/profiles/macfand-rampupbad.conf" rampupbad
"$tmp/profile-test" "$tmp/profiles/macfand-emergency.conf" emergencyconfig
"$tmp/profile-test" "$tmp/profiles/macfand-emergencybad.conf" emergencyconfigbad
"$tmp/profile-test" "$tmp/profiles/macfand-loglevelbad.conf" loglevelbad
"$tmp/profile-test" "$tmp/profiles/macfand-intervalbad.conf" intervalbad
"$tmp/profile-test" "$tmp/profiles/macfand-intervalmax.conf" intervalmax
"$tmp/profile-test" "$tmp/profiles" emergencyprofile
"$tmp/profile-test" "$tmp/profiles" emergencybadprofile
"$tmp/profile-test" "$PWD/macfand.conf" configdefaults
"$tmp/profile-test" "$tmp/profiles" limits
"$tmp/profile-test" "$tmp/profiles" macpro5,1
"$tmp/profile-test" "$tmp/profiles" duplicatedesc
for profile in machines/*.conf; do
    model=${profile##*/}
    model=${model%.conf}
    "$tmp/profile-test" "$tmp/profiles" "$model"
done
python3 - <<'PY'
from pathlib import Path
import re

profiles = {path.stem.lower() for path in Path("machines").glob("*.conf")}
matrix = set(re.findall(r"^\|\s*([a-z]+[0-9,]+)\s*\|", Path("Compatibility.md").read_text(), re.M))
if profiles != matrix:
    raise SystemExit(f"compatibility matrix mismatch: missing={sorted(profiles - matrix)}, extra={sorted(matrix - profiles)}")
PY
"$tmp/profile-test" "$tmp/profiles" alloc-profile
"$tmp/profile-test" "$tmp/profiles" alloc-default
echo 'profile tests PASS'
