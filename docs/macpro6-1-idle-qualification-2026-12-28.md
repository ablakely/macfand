# MacPro6,1 — physical idle fan-control qualification and defect audit

**Date:** 2026-12-28  
**Tested revision:** `6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd` (`dev-applesmc-hwmon-safety`)  
**Disposition:** Limited physical idle control and SIGINT restoration demonstrated; **not full thermal qualification or approval for unattended service use**.

## Scope and evidence

This is a source audit at the pinned GitHub revision, correlated with operator-provided terminal captures from the CellGrid Mac Pro bring-up. No runtime files, machine profiles, service units, or hardware settings were changed by this audit. The physical observations below are historical, operator-run measurements; they are not a new physical test. The capture does not contain binary/config hashes, independent timestamped thermal logs, complete operator/environment records, machine-specific abort boundaries, or a final regression-suite exit code. Preserve these as missing evidence, not assumed passes. The owner-operated test does not supersede [the physical qualification procedure](physical-qualification.md).

| Item | Observed |
|---|---|
| Platform | Apple MacPro6,1 (Late 2013), firmware 481.0.0.0.0 |
| Hardware | Xeon E5-1650 v2, 6C/12T, 16 GB RAM, two FirePro D500s, one shared main fan |
| OS/kernel | Debian 13, 6.12.122+deb13-amd64, stock applesmc and AMDGPU |
| SMC interface | Legacy `/sys/devices/platform/applesmc.768`, accessible as `/sys/class/hwmon/hwmon0/device`; name `applesmc` |
| Fan bounds / mode | 790–1900 RPM; `fan1_manual=0` before run; `fan1_safe` read returned EINVAL (not used for discovery) |
| Build | macfand 1.1.0b, macctl 0.1.0, D-Bus enabled; compiled without warnings visible in supplied transcript |
| Tests | Named profile, logger, model, legacy/modern hwmon, external hwmon, discovery rejection, macctl and private-bus groups report PASS; transcript ends during daemon-bus output, without final suite marker or exit status. Later groups are unverified. |
| Baseline | CPU package 50 C, AMDGPU edge 47 C on each card, SMC TCXc ~49 C, TG0d ~44 C, TG1d ~44.5 C, Te0t PCIe switch 73.25 C, Tp0t PSU 49 C, TPCD 54 C; fan ~790 RPM |
| Service | macfand installed, disabled/inactive before foreground test; mbpfan unit absent |

### Configuration used (historical, not a validated recommendation)

```text
config: {
    profileDir = "/usr/share/macfand/machines";
    modelID = "macpro6,1";
    polling_interval = 2;
    rampup_step = 300;
    rampdown_deadband = 100;
    rampdown_step = 100;
    temp_hysteresis = 2;
    emergency_temp = 85;
    history_samples = 60;
    fan_ctrl = ({
        fan_sensors = ("TCXc", "TG0d", "TG1d");
        use_avg = false;
        floor = 40;
        ceiling = 75;
        min_speed = 790;
        max_speed = 1900;
    });
    log_level = 2;
};
```

The values above are local experimental settings, not platform-qualified thresholds. The stock profile's 770 RPM minimum is clamped to the observed hardware 790 RPM minimum (see [src/control.c L110-L135](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/control.c#L110-L135)).

## Physical observations

Prior separate manual sysfs check: targets 1100/1500/1900 RPM produced 1105/1489/1871 RPM respectively, followed by readback of automatic mode. This establishes the legacy interface can drive and restore the shared fan, not a thermal envelope.

During the foreground `sudo /usr/bin/macfand -n` run, the profile loaded, CPU and two GPU sensor keys were printed, and the target remained **1052 RPM**. The measured series is reproduced below. Times are nominal sample offsets inferred from the configured two-second interval, not independently timestamped.

| Sample | Nominal seconds | Target RPM | Actual RPM |
|---:|---:|---:|---:|
| 1 | 0 | 1052 | 790 |
| 2 | 2 | 1052 | 827 |
| 3 | 4 | 1052 | 925 |
| 4 | 6 | 1052 | 1001 |
| 5 | 8 | 1052 | 1042 |
| 6 | 10 | 1052 | 1059 |
| 7 | 12 | 1052 | 1058 |
| 8 | 14 | 1052 | 1055 |
| 9 | 16 | 1052 | 1052 |
| 10 | 18 | 1052 | 1052 |
| 11 | 20 | 1052 | 1051 |
| 12 | 22 | 1052 | 1051 |
| 13 | 24 | 1052 | 1051 |

- Initial 790 RPM; final 1051 RPM, error -1 RPM (-0.095%).
- First within 1% at sample 5 (nominal 8 seconds, 1042 RPM); all subsequent displayed samples remained within 1%.
- Maximum observed 1059 RPM: overshoot 7 RPM (0.665%).
- Mapped sensors printed TCXc 47–48 C, TG0d 44 C, TG1d 44 C. Displayed values are rounded; the exact interpolation input cannot be reconstructed from these strings alone. The target and printed control temperature are consistent with peak-based selection and hysteresis, not average control.
- Operator stopped with Ctrl+C (`^CExiting.`). Independent subsequent sysfs readback: `fan1_manual=0`, `fan1_output=790`, `fan1_input=790`. Thus graceful SIGINT restoration was physically demonstrated for this run.
- No intentional stress, emergency threshold crossing, fault injection or combined workload was part of this run. Do not extrapolate the result to SIGKILL, kernel panic, abrupt power loss, temperature safety, or other Apple systems.

## Findings and proposed fixes

### MP61-01 — silent 100-index sensor truncation (confirmed, safety priority P1)

The operator's raw sysfs enumeration contains 104 labeled temperature inputs; kernel startup describes 104 indexed inputs. macfand lists IDs 1–100 only and ends at Tm0P. At the pinned revision, [include/config.h L18-L25](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/include/config.h#L18-L25) hard-codes `MAXSENSORS=100`; [src/applesmc.c L154-L158](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/applesmc.c#L154-L158) allocates that many slots, and [src/applesmc.c L439-L477](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/applesmc.c#L439-L477) probes only numerical IDs 1 through 100. This is an index ceiling, not merely a display cap. The same ceiling bounds external label scanning (lines 271–283) and the total discovered-plus-external inventory (lines 478–512). Profile descriptor and validation limits also share this constant (config.h lines 69–73; config.c lines 267–322).

By matching the first 100 labels in daemon order to the 104-label raw inventory, four omitted entries are Tm0p (26.5 C), Tp0F, Tp0T and Tp0t (each 49 C at capture). The existing profile describes Tp0t as PSU secondary heatsink and Tm0p as logic-board local proximity; Tp0t is absent from the daemon inventory despite being in the profile. The high-index raw order is inferred from the supplied sorted glob and matching startup IDs; capture explicit index/key pairs next time. These are duplicate-looking readings/aliases, not proof of independent sensor placement or of redundancy under all conditions.

Impact: [src/applesmc.c L523-L548](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/applesmc.c#L523-L548) computes global maximum exclusively over discovered valid sensors, and [src/control.c L99-L136](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/control.c#L99-L136) uses that maximum in emergency logic. Omitted inputs can therefore be absent from global emergency checks, logs and D-Bus inventory. No actual missed overtemperature was observed; this is confirmed incomplete coverage, not a demonstrated thermal accident. A positive count does not imply complete discovery. No claim that the currently mapped three inputs were lost.

Proposed fix (not implemented):
- Separate sparse kernel attribute indices, descriptor count, external sources and total inventory capacity. Enumerate actual `temp<N>_input`/label pairs, with numeric sorting, strict parse, bounds, duplicate handling and explicit completeness diagnostics. Do not rely on incrementing through an arbitrary maximum index or simply raise 100 without eliminating silent truncation.
- Reserve capacity for configured external inputs; handle allocation/overflow, absent/failed mandatory sensors and incomplete discovery explicitly. Refuse software ownership or follow a reviewed fail-safe policy on incomplete required coverage; preserve the existing automatic restoration path and hardware identity checks.
- Audit all downstream consumers (profile parser, logger, D-Bus GetSensors/counts, CLI JSON, rebind/reload). Preserve public schema compatibility and avoid conflating index with inventory position.
- Regression gate: synthetic legacy and modern 104-input fixtures, sparse indices above 100, hot high-index sensor triggers expected emergency maximum, invalid/missing high-index mapped sensor fails hot, external provider resolution with >100 internal inputs, allocation/cap failure refuses unsafe ownership, duplicate labels, malformed attributes, stable ordering, and complete D-Bus inventory. Never induce thermal emergency on real hardware.

### MP61-02 — verbose output overwrites all but last sensor (confirmed source defect; observed symptom, P2)

Operator repeatedly saw `Sensors:Tm0P = 26CC`, not the full list expected for level 2. [src/logger.c L25-L36](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/logger.c#L25-L36) establishes a saved cursor/rewind scheme using two lines per fan; [src/logger.c L103-L138](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/logger.c#L103-L138) restores the same saved cursor (ESC[u) **inside every iteration** in fancy mode, so readings are painted over one another instead of appended. The last enumerated label Tm0P agrees with the displayed final value. Wrapped lines and unequal widths complicate the redraw further. Plain mode prints cumulatively without these restores; no plain-mode hardware comparison was supplied. At level 2, the same loop does not check sensor.valid, unlike the mapped-sensor output (lines 61–96), so invalid entries can print nanC/nanF rather than N/A.

Proposed fix: build a complete frame once, redraw from a single origin with line clearing and correct frame height (including verbose rows), or use append-only multiline output for verbose mode. Share one temperature formatter and explicitly render unavailable values as N/A; ensure blacklisted policy and missing mapped keys are visible as appropriate. Disable cursor rewriting for non-TTY output; use existing `-d` plain mode in diagnostic captures without additional physical activation. Add synthetic log-level-2 tests in plain and ANSI/PTY modes with all keys appearing once per appropriate section, invalid values, wrapped/shorter frames, long inventory and F/C formatting. Existing [tests/logger.c L9-L69](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/tests/logger.c#L9-L69) only captures log_level=1, fancy=0, usef=0, so does not cover this failure.

### MP61-03 — duplicated C suffix (observed display symptom, exact mechanism still suspected, P3)

`26CC` is in the operator capture. The source emits exactly one literal C (or F) for each verbose sensor formatting call (logger.c lines 113–130); fan summary temp_text similarly adds one unit. Cursor restoration without clearing residual characters and varying label/temperature lengths is consistent with stale trailing characters. It is not evidence of a literal double-suffix format string. Need raw ANSI byte capture and terminal/PTY rendering test to confirm precise mechanism. Fix in the same renderer work; test varying widths, C/F, missing data and consecutive frames. Do not claim this exact mechanism reproduced by today's audit.

### MP61-04 — misleading average-control startup message (confirmed diagnostics defect, P3)

[src/config.c L210-L214](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/config.c#L210-L214) assigns the boolean correctly but prints "enabling avg_control" whenever the field exists, including when false. The explicit configuration used false. [src/applesmc.c L555-L587](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/applesmc.c#L555-L587) computes the maximum of matched valid keys, despite the field name sensor_avg. [src/control.c L115-L123](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/control.c#L115-L123) selects peak when use_avg is false. Logger lines 42–50 also respect the effective fan group. No evidence of average actually being used in this run.

Proposed fix: describe effective policy (mapped peak, average, inherited or invalid) once after validation and profile resolution, respecting log verbosity; rename misleading local/field terminology only with compatibility review. Synthetic true/false/absent and override/inheritance tests should assert mode and distinguish a hot mapped sensor from a cooler global mean.

### MP61-05 — incomplete case-sensitive sensor descriptions (confirmed metadata gap, P3)

[src/applesmc.c L456-L475](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/src/applesmc.c#L456-L475) performs exact case-sensitive string matching to profile sensor descriptions and prints ??? when there is no exact match. [machines/macpro6,1.conf L25-L329](https://github.com/ablakely/macfand/blob/6cd9e31cd627efbf6d4edfb4e8f049c2d627c7cd/machines/macpro6,1.conf#L25-L329) contains 54 descriptions; only 20 match the observed first 100 labels, leaving 80 displayed without descriptions. Across all 104 reported keys, 22 match, 82 do not. This includes uppercase aliases (e.g. TG0D/TG0d, Te0T/Te0t), CPU key spelling mismatches (TC1C vs TC1c), and current/voltage/power descriptions not presented by the kernel temperature interface. Unknown labels are still read and can contribute to valid-temperature global aggregation; descriptions do not themselves determine sensor validity or fan thresholds. Do not infer a sensor's physical meaning from capitalization or a single snapshot.

Proposed fix: add exact observed aliases only where meaning is confirmed, keep unknown keys visible and explicitly unclassified, and record source/evidence for each physical mapping. Do not case-fold identifiers for control, merge duplicate observations blindly, invent meanings, or blacklist an unknown valid sensor just to quiet logs. Document the raw -127, negative and zero entries as invalid under the existing numeric filter; tiny positive values can still pass that filter and should be investigated rather than guessed to be real or removed without evidence. Preserve independent PSU/PCIe/CPU/GPU monitoring. Test case-sensitive aliases, unknown descriptors, required mapped sensor validity, and numeric units.

## Next qualification gates (ordered)

1. Fix MP61-01 first; complete synthetic discovery/emergency and fail-closed coverage, then fix MP61-02/03/04 and review MP61-05. Run the full synthetic suite with an exit code and final success marker. Preserve existing tests, hardware protections and installation-inactive behavior.
2. Capture read-only indexed sensor inventory, device/firmware/kernel identity, driver state, exact binary and profile hashes, full startup/plain logs, and baseline data. Cross-reference both native GPU readings with SMC keys (which physical PCI device corresponds to TG0d/TG1d remains unverified). Establish machine-specific abort thresholds and independent monitor/rollback readiness per physical-qualification.md, particularly PCIe switch and PSU.
3. Only after separate owner authorization and gates above, repeat supervised foreground idle operation and normal shutdown under the revised build. Confirm complete discovery, actual mapped peak, stable RPM tracking, independent mode readback and absence of unexpected errors.
4. Separately plan bounded ordinary CPU, each GPU, and dual-GPU inference qualification using independent monitoring, valid platform limits, and firmware thermal protection. Do not deliberately provoke emergency or inject hardware faults. Systemd lifecycle, reboot, sustained thermal stability and CellGridOS packaging remain open gates; keep software service disabled pending acceptance.
5. Record later evidence with actual dates, revision/config IDs and independent logs. The only physical passes claimed here are the observed manual RPM response, foreground idle response and SIGINT firmware restoration.

## Evidence provenance

Source links above reference the exact tested commit. Terminal evidence is the operator-supplied Dec 28 bring-up transcript (raw sensor list, foreground output and subsequent readback). This report quotes only relevant hardware/diagnostic observations; no network credentials or unrelated host details are included. Audit is source review plus transcript correlation, not a new test or modification.


## Release follow-up (2026-12-31)

The findings above remain historical evidence at the pinned revision. On the 2.0.0 preparation branch, MP61-01 now enumerates actual sparse channels with independent capacity for external providers and rejects malformed, incomplete or oversized internal inventories. Focused synthetic legacy/modern fixtures exercise 104 inputs including ID 4096, external channel 8192, global emergency, mapped-read failure and rejection. MP61-02/03 use append-only frame logging with one validity/unit formatter; MP61-04 reports effective sensor policy and fixes inherited-average selection. Normal and sanitizer fixtures pass; full CI and repeat independently monitored physical qualification remain open. MP61-05 descriptions remain unmodified pending verified mappings. No hardware control was performed during release follow-up.
