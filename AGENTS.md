# Development instructions

## Continuous execution

Treat the MacControl roadmap in `ROADMAP.md` as active authorization. After a task, test, phase, or checkpoint, immediately select and work on the next unfinished independent task. Do not stop solely to report progress. Persist findings and next steps in `ROADMAP.md` and commit meaningful groups of changes on `dev-applesmc-hwmon-safety`.

A passing build, passing tests, a completed feature, a checkpoint, a roadmap update, or identifying the next task is never by itself a reason to stop. Continue execution after progress reports. If one work package is blocked, continue independent authorized work. Stop only when authorized work is complete, all remaining work is genuinely blocked, the owner requests a stop, or an enforced execution/resource limit prevents further work.

After publishing a checkpoint or sending a progress update, immediately resume the next unfinished roadmap task. Never end a development turn with a status-only response while authorized implementation work remains. Keep `mbpfan` active and use synthetic fixtures for all fan-control mutation tests.

Inspect `git status` before edits and preserve owner changes. Do not merge into `master`. Request escalation for necessary Git metadata operations when the workspace blocks them.

## Hardware safety

Never run macfand against real fan controls during development. Never activate competing fan controllers, modify the running kernel, disable thermal protections, force Radeon power transitions, write unqualified SMC keys, or change boot/firmware/partition state. Use synthetic hwmon fixtures for control writes and failure injection. Read-only hardware discovery is allowed. Physical fan qualification needs its own documented procedure and authorization.

## Engineering

Keep macfand independently usable without a GUI, D-Bus, custom kernel, or maccontrold. Preserve supported profiles, license, attribution, and AUR compatibility. Detect hardware interfaces by capabilities, not kernel version. Do not infer hardware limits. Run focused synthetic tests for behavior changes and report physical qualification as outstanding until performed.

When a task is blocked, document the exact blocker and continue independent work. Avoid modifying THICCpad or unrelated projects.
