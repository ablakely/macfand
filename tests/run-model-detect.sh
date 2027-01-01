#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
vendor="$tmp/vendor"
product="$tmp/product"
cc -std=gnu99 -Wall -Wextra ${CFLAGS:-} -Iinclude \
    "-DDMI_SYS_VENDOR_FILE=\"$vendor\"" "-DDMI_PRODUCT_NAME_FILE=\"$product\"" \
    tests/model-detect.c src/applesmc.c src/util.c -lm ${LDFLAGS:-} -o "$tmp/model-detect"

printf 'Apple Inc.\n' > "$vendor"
printf 'MacBookPro11,5\n' > "$product"
"$tmp/model-detect" apple

printf 'Dell Inc.\n' > "$vendor"
"$tmp/model-detect" absent

printf 'Apple Inc.\n' > "$vendor"
printf 'MacBookPro11,5/../../x\n' > "$product"
"$tmp/model-detect" absent

printf 'MacBookPro11,5-%070d\n' 0 > "$product"
"$tmp/model-detect" absent
echo 'synthetic DMI model tests PASS'
