#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
client_version=$(sed -n 's/^MACCTL_VERSION = //p' Makefile)

cc -std=gnu99 -Wall -Wextra -Werror ${CFLAGS:-} -DMACCTL_TEST_SESSION_BUS \
    "-DMACCTL_VERSION=\"$client_version\"" \
    $(pkg-config --cflags libsystemd) cli/macctl.c cli/power_profile.c $(pkg-config --libs libsystemd) \
    ${LDFLAGS:-} -o "$tmp/macctl"
cc -std=gnu99 -Wall -Wextra -Werror ${CFLAGS:-} \
    $(pkg-config --cflags libsystemd) tests/macctl-bus.c \
    $(pkg-config --libs libsystemd) ${LDFLAGS:-} -o "$tmp/macctl-bus"

dbus-run-session -- sh -eu -c '
    client=$1
    mock=$2
    temp=$3
    expected_version=$4
    [ "$("$client" --version)" = "macctl $expected_version" ]
    XDG_SESSION_ID=macctl-test MACCTL_MOCK_SESSION_DISPLAY=1 "$mock" &
    mock_pid=$!
    trap "kill \$mock_pid 2>/dev/null || true; wait \$mock_pid 2>/dev/null || true" EXIT HUP INT TERM

    run_invalid_fan_reply() {
        mode=$1
        filename=$2
        env "$mode=1" "$mock" &
        mock_pid=$!
        attempt=0
        while :; do
            "$client" fan status --json > "$temp/$filename.json"
            if grep -q "InvalidReply" "$temp/$filename.json" ||
               { [ "$filename" = "trailing-fan-field" ] && grep -q "ENOMSG" "$temp/$filename.json"; }; then break; fi
            attempt=$((attempt + 1))
            if [ "$attempt" -ge 50 ]; then
                echo "macctl did not reject $mode" >&2
                cat "$temp/$filename.json" >&2
                exit 1
            fi
            sleep 0.02
        done
python3 - "$temp/$filename.json" "$filename" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["fans"] is None
if sys.argv[2].startswith("trailing-"):
    assert result["error"]["name"]
else:
    assert result["error"]["name"].endswith("InvalidReply")
PY
    }

    attempt=0
    while :; do
        "$client" status --json > "$temp/available.json" || true
        if grep -q "\"availability\":\"available\"" "$temp/available.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not observe the private-bus mock" >&2
            cat "$temp/available.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    XDG_SESSION_ID=macctl-test "$client" display topology --json > "$temp/display-topology.json"
    python3 - "$temp/display-topology.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["schema_version"] == 1
session = result["session_display"]
assert session["available"] is True
assert session["api_major"] == 1
assert session["topology"]["outputs"] == [["eDP-1", {}]]
assert session["topology"]["gtk-window-scaling-factor"] == 2
assert session["topology"]["provider-state"] == "fresh"
assert session["topology"]["snapshot-age-usec"] == 1000
PY
    XDG_SESSION_ID=macctl-test "$client" display topology > "$temp/display-topology.txt"
    grep -q "Session display topology (API 1):" "$temp/display-topology.txt"
    if XDG_SESSION_ID=$(printf '%066d' 1) "$client" display topology --json > "$temp/display-long-session.json"; then
        echo "display topology unexpectedly accepted an overlong session ID" >&2
        exit 1
    fi
    python3 - "$temp/display-long-session.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["session_display"]["available"] is False
assert result["session_display"]["error"]["name"].endswith("InvalidSession")
PY
    if env -u XDG_SESSION_ID "$client" display topology --json > "$temp/display-no-session.json"; then
        echo "display topology unexpectedly succeeded without a session ID" >&2
        exit 1
    fi
    python3 - "$temp/display-no-session.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["session_display"]["available"] is False
assert result["session_display"]["error"]["name"].endswith("InvalidSession")
PY
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    if XDG_SESSION_ID=macctl-test "$client" display topology --json > "$temp/display-unavailable.json"; then
        echo "display topology unexpectedly succeeded without the session service" >&2
        exit 1
    fi
    python3 - "$temp/display-unavailable.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
session = result["session_display"]
assert session["available"] is False
assert session["error"]["name"]
assert session["error"]["message"]
PY
    MACCTL_AGE_IN_STRING=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        "$client" status --json > "$temp/age-in-string.json"
        if grep -q "\"availability\":\"available\"" "$temp/age-in-string.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not collect the synthetic age-in-string status" >&2
            cat "$temp/age-in-string.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    python3 - "$temp/age-in-string.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
component = result["components"]["macfand"]
generated = result["generated_monotonic_usec"]
observed = component["observed_monotonic_usec"]
assert observed is not None
assert 0 <= generated - observed < 250000
PY
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        "$client" status --json > "$temp/reconnected.json"
        if grep -q "\"availability\":\"available\"" "$temp/reconnected.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not reconnect to the default mock" >&2
            cat "$temp/reconnected.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    "$client" info > "$temp/human.txt"
    grep -q "macfand: available (version test-version, API 1)" "$temp/human.txt"
    grep -q "fan.control" "$temp/human.txt"
    "$client" diagnostics > "$temp/diagnostics.txt"
    grep -q "Thermal history samples: 2" "$temp/diagnostics.txt"
    grep -q "monotonic 123456: 61.2 C" "$temp/diagnostics.txt"
    grep -q "monotonic 124456: unavailable (emergency)" "$temp/diagnostics.txt"
    "$client" diagnostics --json > "$temp/diagnostics.json"
    python3 - "$temp/diagnostics.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["schema_version"] == 1
assert result["macfand"]["status"]["model_id"] == "MacBookProTest"
assert result["macfand"]["history"] == [
    {"monotonic_usec": 123456, "maximum_celsius": 61.25,
     "valid": True, "emergency": False},
    {"monotonic_usec": 124456, "maximum_celsius": None,
     "valid": False, "emergency": True}
]
PY
    "$client" sensors > "$temp/sensors.txt"
    grep -q "TC0P (channel 1): 55.5 C" "$temp/sensors.txt"
    grep -q "power_supply:BAT0:temp (channel 0): unavailable (age unavailable)" "$temp/sensors.txt"
    "$client" sensors --json > "$temp/sensors.json"
    python3 - "$temp/sensors.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["schema_version"] == 1
assert result["sensors"][0] == {
    "channel": 1, "key": "TC0P", "celsius": 55.5, "valid": True, "age_usec": 1000
}
assert result["sensors"][1] == {
    "channel": 0, "key": "power_supply:BAT0:temp", "celsius": None,
    "valid": False, "age_usec": None
}
PY
    "$client" fan status > "$temp/fans.txt"
    grep -q "Fan 1: requested 3200 RPM, actual 3180 RPM (limits 2000-6000 RPM, manual control owned, age 2000 usec)" "$temp/fans.txt"
    grep -q "Fan 2: requested 2800 RPM, actual RPM unavailable (limits 1800-5500 RPM, manual control owned, age unavailable)" "$temp/fans.txt"
    "$client" fan status --json > "$temp/fans.json"
    python3 - "$temp/fans.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["schema_version"] == 1
assert result["fans"][0] == {
    "id": 1, "requested_rpm": 3200, "actual_rpm": 3180,
    "minimum_rpm": 2000, "maximum_rpm": 6000, "rpm_valid": True,
    "manual_control": True, "rpm_age_usec": 2000
}
assert result["fans"][1] == {
    "id": 2, "requested_rpm": 2800, "actual_rpm": None,
    "minimum_rpm": 1800, "maximum_rpm": 5500, "rpm_valid": False,
    "manual_control": True, "rpm_age_usec": None
}
PY
    "$client" fan profiles > "$temp/profiles.txt"
    grep -qx "configured" "$temp/profiles.txt"
    grep -qx "apple-automatic" "$temp/profiles.txt"
    grep -qx "quiet" "$temp/profiles.txt"
    grep -qx "balanced" "$temp/profiles.txt"
    grep -qx "performance" "$temp/profiles.txt"
    grep -qx "maximum-cooling" "$temp/profiles.txt"
    "$client" fan profiles --json > "$temp/profiles.json"
    python3 - "$temp/profiles.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result == {
    "schema_version": 1,
    "profiles": ["configured", "apple-automatic", "quiet", "balanced",
                 "performance", "maximum-cooling"]
}
PY
    "$client" fan profile balanced > "$temp/profile-selected.txt"
    grep -qx "Active fan profile: balanced" "$temp/profile-selected.txt"
    if "$client" fan profile maximum-cooling > "$temp/profile-denied.out" 2> "$temp/profile-denied.err"; then
        echo "denied profile unexpectedly succeeded" >&2
        exit 1
    fi
    grep -q "NotAuthorized" "$temp/profile-denied.err"
    if "$client" fan profile unsupported > "$temp/profile-invalid.out" 2> "$temp/profile-invalid.err"; then
        echo "unsupported profile unexpectedly succeeded" >&2
        exit 1
    fi
    grep -q "unsupported profile" "$temp/profile-invalid.err"
    "$client" fan reload > "$temp/reload-accepted.txt"
    grep -qx "Configuration reload request accepted by macfand." "$temp/reload-accepted.txt"
    if "$client" fan reload > "$temp/reload-denied.out" 2> "$temp/reload-denied.err"; then
        echo "denied reload unexpectedly succeeded" >&2
        exit 1
    fi
    grep -q "NotAuthorized" "$temp/reload-denied.err"
    if "$client" gpu status > "$temp/gpu.out" 2> "$temp/gpu.err"; then
        echo "unimplemented GPU namespace unexpectedly succeeded" >&2
        exit 1
    fi
    grep -q "maccontrold: unavailable" "$temp/gpu.out"
    if "$client" overview show > "$temp/overview.out" 2> "$temp/overview.err"; then
        echo "unimplemented overview namespace unexpectedly succeeded" >&2
        exit 1
    fi
    grep -q "mac-overview is not implemented" "$temp/overview.err"
    python3 - "$temp/available.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
component = result["components"]["macfand"]
assert result["schema_version"] == 1, result
assert component["availability"] == "available", component
assert component["daemon_version"] == "test-version", component
assert component["api_major"] == 1, component
assert component["observed_monotonic_usec"] <= result["generated_monotonic_usec"], result
assert component["capabilities"] == ["fan.control", "sensor.temperature"], component
assert component["status"]["model_id"] == "MacBookProTest", component
platform = result["components"]["maccontrold"]
assert platform["availability"] == "unavailable", platform
assert platform["api_major"] is None, platform
assert platform["error"]["name"], platform
assert platform["error"]["message"], platform
PY

    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_DUPLICATE_FAN_TELEMETRY=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        "$client" fan status --json > "$temp/duplicate-fan-telemetry.json"
        if grep -q "InvalidReply" "$temp/duplicate-fan-telemetry.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not reject duplicate fan telemetry" >&2
            cat "$temp/duplicate-fan-telemetry.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    python3 - "$temp/duplicate-fan-telemetry.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["fans"] is None
assert result["error"]["name"].endswith("InvalidReply")
PY
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_MISSING_FAN_TELEMETRY=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        "$client" fan status --json > "$temp/missing-fan-telemetry.json"
        if grep -q "InvalidReply" "$temp/missing-fan-telemetry.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not reject missing fan telemetry" >&2
            cat "$temp/missing-fan-telemetry.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    python3 - "$temp/missing-fan-telemetry.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["fans"] is None
assert result["error"]["name"].endswith("InvalidReply")
PY
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    run_invalid_fan_reply MACCTL_BAD_FAN_ID bad-fan-id
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    run_invalid_fan_reply MACCTL_BAD_FAN_BOUNDS bad-fan-bounds
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    run_invalid_fan_reply MACCTL_TRAILING_FAN_FIELD trailing-fan-field
    "$client" --bad >/dev/null 2>&1 && exit 1 || code=$?
    [ "${code:-0}" -eq 2 ]
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_MALFORMED_STATUS=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        "$client" status --json > "$temp/malformed.json"
        if grep -q "InvalidReply" "$temp/malformed.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not reject malformed status JSON" >&2
            cat "$temp/malformed.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    python3 - "$temp/malformed.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
component = result["components"]["macfand"]
assert component["availability"] == "unavailable"
assert component["error"]["name"].endswith("InvalidReply")
PY
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_TRAILING_STATUS_FIELD=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        "$client" status --json > "$temp/trailing-status-field.json"
        if grep -Eq "InvalidReply|ENOMSG" "$temp/trailing-status-field.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not reject trailing GetStatus fields" >&2
            cat "$temp/trailing-status-field.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    python3 - "$temp/trailing-status-field.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
component = result["components"]["macfand"]
assert component["availability"] == "unavailable"
assert component["error"]["name"]
PY
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_EMPTY_VERSION=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        "$client" status --json > "$temp/empty-version.json"
        if grep -q "InvalidReply" "$temp/empty-version.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not reject an empty daemon version" >&2
            cat "$temp/empty-version.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    python3 - "$temp/empty-version.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
component = result["components"]["macfand"]
assert component["availability"] == "unavailable"
assert component["error"]["name"].endswith("InvalidReply")
PY
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_BAD_API_VERSION=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        "$client" status --json > "$temp/bad-api-version.json"
        if grep -q "InvalidReply" "$temp/bad-api-version.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not reject a malformed API major" >&2
            cat "$temp/bad-api-version.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    python3 - "$temp/bad-api-version.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
component = result["components"]["macfand"]
assert result["schema_version"] == 1
assert component["availability"] == "unavailable"
assert component["error"]["name"].endswith("InvalidReply")
PY
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    mock_pid=
    "$client" status --json > "$temp/unavailable.json"
    python3 - "$temp/unavailable.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
component = result["components"]["macfand"]
assert result["schema_version"] == 1
assert component["availability"] == "unavailable"
assert component["api_major"] is None
assert component["error"]["name"]
assert component["error"]["message"]
assert result["components"]["maccontrold"]["availability"] == "unavailable"
PY
    "$client" sensors --json > "$temp/sensors-unavailable.json"
    python3 - "$temp/sensors-unavailable.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["schema_version"] == 1
assert result["sensors"] is None
assert result["error"]["name"]
PY
    if "$client" power profile balanced > "$temp/profile-no-provider.out" 2> "$temp/profile-no-provider.err"; then
        echo "power profile unexpectedly succeeded without a provider" >&2
        exit 1
    fi
    grep -q "power profile provider unavailable" "$temp/profile-no-provider.err"
' sh "$tmp/macctl" "$tmp/macctl-bus" "$tmp" "$client_version"

dbus-run-session -- sh -eu -c '
    client=$1
    mock=$2
    temp=$3
    MACCTL_MOCK_POWER_PROFILES=1 "$mock" &
    mock_pid=$!
    trap "kill \\$mock_pid 2>/dev/null || true; wait \\$mock_pid 2>/dev/null || true" EXIT HUP INT TERM
    attempt=0
    while ! "$client" power profile balanced > /dev/null 2>&1; do
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not discover the synthetic power-profile provider" >&2
            exit 1
        fi
        sleep 0.02
    done
    "$client" power profile performance > "$temp/profile-set.txt"
    grep -qx "Active power profile: performance" "$temp/profile-set.txt"
    if "$client" power profile unsupported > "$temp/profile-unsupported.out" 2> "$temp/profile-unsupported.err"; then
        echo "unadvertised power profile unexpectedly succeeded" >&2
        exit 1
    fi
    grep -q "not advertised" "$temp/profile-unsupported.err"
    if "$client" power profile invalid/name > /dev/null 2>&1; then
        echo "invalid power profile name unexpectedly succeeded" >&2
        exit 1
    else
        result=$?
        [ "$result" -eq 2 ]
    fi
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_MOCK_POWER_PROFILES=1 MACCTL_PROFILE_DENY=1 "$mock" &
    mock_pid=$!
    attempt=0
    while ! "$client" power profile balanced > /dev/null 2>&1; do
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then exit 1; fi
        sleep 0.02
    done
    if "$client" power profile performance > "$temp/profile-denied.out" 2> "$temp/profile-denied.err"; then
        echo "denied power-profile mutation unexpectedly succeeded" >&2
        exit 1
    fi
    grep -q "Permission denied" "$temp/profile-denied.err"
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_MOCK_POWER_PROFILES=1 MACCTL_PROFILE_MISMATCH=1 "$mock" &
    mock_pid=$!
    attempt=0
    while ! "$client" power profile balanced > /dev/null 2>&1; do
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then exit 1; fi
        sleep 0.02
    done
    if "$client" power profile performance > "$temp/profile-mismatch.out" 2> "$temp/profile-mismatch.err"; then
        echo "unconfirmed power-profile mutation unexpectedly succeeded" >&2
        exit 1
    fi
    grep -q "Remote I/O error" "$temp/profile-mismatch.err"
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_MOCK_POWER_PROFILES=1 MACCTL_MOCK_LEGACY_PROFILE=1 "$mock" &
    mock_pid=$!
    attempt=0
    while ! "$client" power profile performance > /dev/null 2>&1; do
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then exit 1; fi
        sleep 0.02
    done
    "$client" power profile power-saver > "$temp/legacy-profile.txt"
    grep -qx "Active power profile: power-saver" "$temp/legacy-profile.txt"
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_MOCK_POWER_PROFILES=1 MACCTL_PROFILE_DUPLICATE=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        if "$client" power profile performance > "$temp/profile-duplicate.out" 2> "$temp/profile-duplicate.err"; then
            echo "duplicate advertised profile unexpectedly succeeded" >&2
            exit 1
        fi
        if grep -q "validation failed" "$temp/profile-duplicate.err"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then exit 1; fi
        sleep 0.02
    done
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_MOCK_POWER_PROFILES=1 MACCTL_PROFILE_MALFORMED=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        if "$client" power profile performance > "$temp/profile-malformed.out" 2> "$temp/profile-malformed.err"; then
            echo "malformed advertised profile unexpectedly succeeded" >&2
            exit 1
        fi
        if grep -q "validation failed" "$temp/profile-malformed.err"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then exit 1; fi
        sleep 0.02
    done
' sh "$tmp/macctl" "$tmp/macctl-bus" "$tmp"

dbus-run-session -- sh -eu -c '
    client=$1
    mock=$2
    temp=$3
    MACCTL_MOCK_MACCONTROLD=1 "$mock" &
    mock_pid=$!
    trap "kill \\$mock_pid 2>/dev/null || true; wait \\$mock_pid 2>/dev/null || true" EXIT HUP INT TERM
    attempt=0
    while :; do
        "$client" gpu --json > "$temp/platform-gpu.json" || true
        if grep -q "platform-test" "$temp/platform-gpu.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not observe the private maccontrold mock" >&2
            cat "$temp/platform-gpu.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    python3 - "$temp/platform-gpu.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["schema_version"] == 1
component = result["components"]["maccontrold"]
assert component["availability"] == "available"
assert component["daemon_version"] == "platform-test"
assert component["api_major"] == 1
assert component["capabilities"] == ["platform.dmi", "cpu.rapl-read"]
assert component["results"] == {"GetGraphicsDevices": []}
PY
    "$client" status --json > "$temp/platform-status.json"
    python3 - "$temp/platform-status.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["components"]["macfand"]["availability"] == "available"
platform = result["components"]["maccontrold"]
assert platform["availability"] == "available"
assert set(platform["results"]) == {
    "GetPlatform", "GetGraphicsDevices", "GetPowerStatus",
    "GetDisplayStatus", "GetPowerProfileStatus", "GetCpuPowerStatus",
    "GetPolicyOwnershipStatus"
}
assert platform["results"]["GetPlatform"] == {
    "model_id": "MacBookPro11,5", "memory_bytes": 17179869184
}
assert all(value == {} for key, value in platform["results"].items()
           if key not in {"GetGraphicsDevices", "GetPlatform"})
PY
    "$client" battery --json > "$temp/platform-battery.json"
    python3 - "$temp/platform-battery.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["components"]["maccontrold"]["results"] == {
    "GetPowerStatus": {}
}
PY
    "$client" gpu list --json > "$temp/platform-gpu-list.json"
    python3 - "$temp/platform-gpu-list.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["schema_version"] == 1
assert result["components"]["maccontrold"]["results"] == {
    "GetGraphicsDevices": []
}
PY
    "$client" power profiles --json > "$temp/platform-power-profiles.json"
    python3 - "$temp/platform-power-profiles.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
assert result["schema_version"] == 1
assert result["components"]["maccontrold"]["results"] == {
    "GetPowerProfileStatus": {}
}
PY
    "$client" gpu list > "$temp/platform-gpu-list.txt"
    grep -q "gpu list observations:" "$temp/platform-gpu-list.txt"
    "$client" power profiles > "$temp/platform-power-profiles.txt"
    grep -q "power profiles observations:" "$temp/platform-power-profiles.txt"
    if "$client" gpu profiles > /dev/null 2>&1; then
        echo "unsupported gpu profiles command unexpectedly succeeded" >&2
        exit 1
    else
        result=$?
        [ "$result" -eq 2 ]
    fi
    "$client" info > "$temp/platform-info.txt"
    grep -q "maccontrold: available (version platform-test, API 1)" "$temp/platform-info.txt"
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_MOCK_MACCONTROLD=1 MACCTL_PLATFORM_OVERSIZED=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        "$client" gpu status --json > "$temp/platform-oversized.json" || true
        if grep -q "platform-test" "$temp/platform-oversized.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not observe the oversized-response fixture" >&2
            cat "$temp/platform-oversized.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    python3 - "$temp/platform-oversized.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
graphics = result["components"]["maccontrold"]["results"]["GetGraphicsDevices"]
assert graphics["error"]["name"].endswith("InvalidReply")
PY
    kill "$mock_pid"
    wait "$mock_pid" 2>/dev/null || true
    MACCTL_MOCK_MACCONTROLD=1 MACCTL_POLICY_UNSUPPORTED=1 "$mock" &
    mock_pid=$!
    attempt=0
    while :; do
        "$client" cpu status --json > "$temp/platform-partial.json" || true
        if grep -q "platform-test" "$temp/platform-partial.json"; then break; fi
        attempt=$((attempt + 1))
        if [ "$attempt" -ge 50 ]; then
            echo "macctl did not observe the partial-provider fixture" >&2
            cat "$temp/platform-partial.json" >&2
            exit 1
        fi
        sleep 0.02
    done
    python3 - "$temp/platform-partial.json" <<PY
import json, sys
with open(sys.argv[1], encoding="utf-8") as stream:
    result = json.load(stream)
results = result["components"]["maccontrold"]["results"]
assert results["GetCpuPowerStatus"] == {}
assert results["GetPolicyOwnershipStatus"]["error"]["name"].endswith("Unsupported")
PY
' sh "$tmp/macctl" "$tmp/macctl-bus" "$tmp"

echo 'macctl private-bus tests PASS'
