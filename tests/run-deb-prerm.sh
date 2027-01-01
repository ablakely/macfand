#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

# Exercise the maintainer script against a temporary root and mock systemctl.
# Never query or change the host manager or PID file, even on Apple hardware.
mkdir -p "$tmp/bin" "$tmp/run/systemd/system" "$tmp/var/run"
sed -e "s!/run/systemd/system!$tmp/run/systemd/system!g" \
    -e "s!/var/run/macfand.pid!$tmp/var/run/macfand.pid!g" debian/prerm > "$tmp/prerm"
cat > "$tmp/bin/systemctl" <<'EOF'
#!/bin/sh
[ "$*" = 'show --property=ActiveState --value macfand.service' ] || exit 99
[ "${MOCK_STATE:-}" != error ] || exit 1
printf '%s\n' "${MOCK_STATE:-inactive}"
EOF
chmod +x "$tmp/bin/systemctl"
PATH="$tmp/bin:$PATH"
export PATH

reject_remove() {
    if MOCK_STATE="$1" sh "$tmp/prerm" remove >"$tmp/out" 2>&1; then
        echo "Removal unexpectedly allowed (state $1)" >&2
        exit 1
    fi
}

MOCK_STATE=inactive sh "$tmp/prerm" remove
MOCK_STATE=failed sh "$tmp/prerm" remove
for state in active activating deactivating reloading unknown error; do
    reject_remove "$state"
done
MOCK_STATE=active sh "$tmp/prerm" upgrade 2.0.0-2
touch "$tmp/var/run/macfand.pid"
reject_remove inactive
grep -q 'PID file exists' "$tmp/out"
rm "$tmp/var/run/macfand.pid"
rmdir "$tmp/run/systemd/system"
MOCK_STATE=error sh "$tmp/prerm" remove
ln -s missing "$tmp/var/run/macfand.pid"
reject_remove inactive
grep -q 'PID file exists' "$tmp/out"

echo 'Debian removal guard fixture PASS'
