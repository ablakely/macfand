# Physical fan-control qualification procedure

This procedure is a precondition for any future physical fan-control run. It is not authorization to stop an existing cooling service, start macfand, or write fan sysfs attributes. Physical qualification needs separate owner approval after this procedure and the exact test plan have been reviewed for the target machine.

## Scope and stop conditions

- Qualify one identified Apple model and one identified kernel/interface combination at a time. Do not infer qualification for another model, fan layout, SMC, or driver from a successful run.
- Keep CPU/GPU firmware thermal protection, throttling, PROCHOT, SMC protections, and emergency shutdown enabled.
- Do not use thermal stress to test emergency behavior. Emergency thresholds and stale-sensor response are tested with synthetic fixtures.
- Do not proceed if the active controller is unknown, interface mode semantics are uncertain, fan bounds are absent or contradictory, required sensors are unavailable, independent monitoring is unavailable, or any abort threshold lacks a machine-specific source.
- Do not change the kernel, bootloader, firmware, GPU power state, or undocumented SMC keys as part of this procedure.

## Preparation record

Record before seeking authorization:

1. Exact Mac model identifier, firmware/SMC identity if available, kernel release, applesmc/macsmc driver name, and hwmon device path.
2. Each fan's detected interface attributes and semantics: legacy `fanN_output`/`fanN_manual`, modern applesmc `fanN_target`/`pwmN_enable`, or another explicitly reviewed interface. Do not classify by kernel version.
3. Per-fan minimum, maximum, current RPM, control mode, and current target read from that device. Values must be real device reports; never substitute a guessed range.
4. Each configured sensor's key/label, live value, freshness, and physical interpretation. Note GPU runtime state and do not poll a suspended GPU just to obtain telemetry.
5. Source for the machine-specific abort temperature and adapter/battery conditions. If no defensible abort values can be established, do not test.
6. Room temperature, AC/battery state, adapter rating, workload state, current cooling service and configuration, and current temperatures/RPMs over a stable baseline period.
7. Test operator, independent monitor operator or automated monitor, log locations, exact macfand binary/config hashes, start/stop commands, rollback commands, and communication method.

## Ownership gate

1. Inventory active cooling controllers and their systemd units/processes. Confirm exactly one controller owns fan policy.
2. The owner must explicitly authorize stopping the existing controller for this test window. The test operator stops it and verifies it is inactive before macfand starts. Never run mbpfan and macfand together.
3. Confirm no other process can change the fan mode. Check that every fan is in the expected firmware automatic mode before ownership acquisition.
4. Run macfand in the foreground for the first qualification. Do not enable or install an automatically starting service during initial qualification.
5. If the gate cannot be satisfied, leave the existing controller untouched and do not start macfand.

## Independent monitoring

Run a monitor independent of macfand and its D-Bus client. Record all relevant CPU, GPU, battery/power-supply temperatures, fan RPMs, requested targets, mode attributes, and system logs at an interval shorter than the macfand control interval. Monitoring must not wake a runtime-suspended GPU. Keep the monitor visible to the operator throughout the test and verify its output is advancing before starting control.

Before the test, confirm the monitor raises an alarm at the documented abort boundaries without changing fan controls. If the monitor stalls, loses sensor access, or reports an unavailable required sensor, stop macfand and begin restoration immediately.

## Test sequence

1. Confirm baseline temperatures and RPMs are stable, sensors are fresh, and fan controls are in automatic mode. Save baseline readings and logs.
2. Start the reviewed foreground macfand binary with the reviewed model profile. Verify startup reports the expected model, exact fan/sensor counts, plausible readings, and real hardware bounds. Do not proceed on warnings, missing sensors, or unexpected values.
3. Observe automatic ownership handoff and confirm each mode attribute has the expected manual value before any target is written.
4. Apply only targets produced by the reviewed fan curve and clamp against the live per-fan hardware min/max. At each step, verify mode, requested target, observed RPM response, and independent temperatures before continuing. Do not issue arbitrary targets outside the reviewed plan.
5. Exercise ordinary workload only within the preapproved envelope. Do not induce emergency temperatures, stall a fan, disconnect power, suspend/resume, or trigger GPU power transitions during initial qualification.
6. End the control interval promptly if any abort condition occurs. Send SIGTERM and verify automatic firmware mode returns for every acquired fan. Confirm RPMs resume expected firmware behavior and temperatures remain stable.
7. Repeat the automatic restoration check after an authorized configuration reload only if reload behavior is included in the approved test plan.

## Abort and rollback

Abort immediately if a temperature reaches its documented machine-specific abort boundary, rises unexpectedly, any fan fails to respond, RPM falls below a safe observed level, a sensor becomes unavailable/stale, an external controller changes mode, the monitor stops, or macfand reports a control/write fault. D-Bus availability is not a cooling prerequisite and must not be used as a control path.

Rollback order:

1. Send SIGTERM to the foreground macfand process and wait for exit.
2. Independently read every fan mode and verify firmware automatic mode. Do not trust the daemon's exit message alone.
3. If any fan remains manual, keep independent monitoring active and do not start mbpfan. Use only the exact interface restoration operation reviewed for that detected driver: legacy applesmc manual mode off, modern applesmc automatic mode value, or the separately qualified driver-specific handoff. Never write a guessed target or undocumented SMC key.
4. If automatic control cannot be restored promptly, stop the workload and use the machine's normal operating-system shutdown path while monitoring. Do not leave the machine unattended or assume a process restart/power cycle guarantees restoration.
5. Once all fans are verified in automatic mode and macfand is confirmed stopped, the owner may authorize restarting the prior cooling service. Confirm it is the sole active controller and verify its readings.
6. Preserve logs, exact observed values, failure point, and restoration outcome. Do not repeat a failed test until the failure is understood and the procedure is reviewed again.

## Limits of the evidence

SIGKILL, kernel panic, power loss, SMC failure, and abrupt platform shutdown do not run process cleanup handlers. A successful SIGTERM test does not qualify those cases. The service must not claim that software cleanup guarantees restoration after these events. Physical qualification results apply only to the exact machine, interface, configuration, and kernel recorded in the test report.
