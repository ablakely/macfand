#!/bin/sh
set -eu
cd "$(dirname "$0")/.."

sh tests/run-profile.sh
sh tests/run-logger.sh
sh tests/run-model-detect.sh
sh tests/run-hwmon.sh
sh tests/run-macsmc-probe.sh
sh tests/run-sensor-inventory.sh
sh tests/run-external-hwmon.sh
sh tests/run-discovery-fail.sh
sh tests/run-macctl.sh
sh tests/run-dbus.sh
sh tests/run-daemon-bus.sh
sh tests/run-aur-package.sh
sh tests/run-install.sh
echo 'all macfand regression tests PASS'
