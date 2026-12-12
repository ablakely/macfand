#!/usr/bin/env python3
import pathlib
import sys
import time

path = pathlib.Path(sys.argv[1])
expected = int(sys.argv[2])
deadline = time.monotonic() + 10.0
previous = path.stat().st_mtime_ns
updates = []
target_seen = None

while time.monotonic() < deadline and len(updates) < 6:
    now = time.monotonic()
    st = path.stat()
    if st.st_mtime_ns != previous:
        previous = st.st_mtime_ns
        updates.append(now)
        try:
            value = int(path.read_text().strip())
        except ValueError:
            value = -1
        if value == expected and target_seen is None:
            target_seen = now
    time.sleep(0.01)

if target_seen is None:
    raise SystemExit("thermal target did not reach the requested fixture value")
if len(updates) < 6:
    raise SystemExit(f"only observed {len(updates)} control writes under sustained bus load")
intervals = [b - a for a, b in zip(updates, updates[1:])]
maximum = max(intervals)
print(f"control updates={len(updates)} max_interval_s={maximum:.3f}")
if maximum > 2.0:
    raise SystemExit("control deadline exceeded the 2-second fixture bound")
