#!/bin/sh
set -eu
cd "$(dirname "$0")/.."

sh tests/run-profile.sh
sh tests/run-logger.sh
sh tests/run-model-detect.sh
sh tests/run-hwmon.sh
sh tests/run-external-hwmon.sh
sh tests/run-discovery-fail.sh
sh tests/run-dbus.sh
sh tests/run-daemon-bus.sh
if command -v makepkg >/dev/null 2>&1; then
    sh tests/run-aur-package.sh
else
    echo 'SKIP AUR package staging tests (makepkg unavailable)'
fi
sh tests/run-install.sh
echo 'all macfand regression tests PASS'
