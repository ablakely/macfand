#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude tests/logger.c src/logger.c src/util.c -lm ${LDFLAGS:-} -o "$tmp/logger-test"
"$tmp/logger-test"
