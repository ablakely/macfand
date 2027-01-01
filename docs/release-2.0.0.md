# macfand 2.0.0 release preparation

Audit date: 2026-12-31. **Blocked; not a published release.** Candidate base: `2f7b9a12f9afa2ec2ea4cdee6f76614e9e607511` on `dev-applesmc-hwmon-safety`, 297 commits ahead of `master` (`e303af73f7a2613629846dabbf904e66a4bab548`) and zero behind. The older `dev` is 38 commits behind master. Latest published version: v1.2 (2025-09-11); v2.0.0 tag not found at audit. The major bump reflects the substantial control-policy, service, and packaging changes, not a D-Bus API break. API major 1 and separate macctl version 0.1.0 remain unchanged.

## Gates

| Gate | Evidence / disposition |
| --- | --- |
| Source scope | macfand only; PR #20 macsmc backend excluded pending separate review. No changes to maccontrold/mac-connect. |
| CI | **Blocked.** Latest ten candidate push runs failed, including [run 52250690492](https://github.com/ablakely/macfand/actions/runs/52250690492). Job steps empty and logs unavailable; do not infer a cause or waive CI. Candidate must have successful builds with/without D-Bus and full synthetic suite at its final SHA. |
| Sensor completeness | **Implementation staged; focused synthetic pass.** The candidate base used `MAXSENSORS=100`; it is replaced with actual numeric directory-entry enumeration (512-channel bound, not an index limit), independent external reserve, and rejection of incomplete/oversized inventories. Legacy and modern 104-input fixtures include ID 4096, external ID 8192, global emergency, missing mapped readings and cap/malformed-name rejection. D-Bus 105-entry serialization coverage is added but unrun. Full CI and physical follow-up remain required. |
| Logging | MP61-02/03 corrections use append-only frames with normalized temperature/validity formatting and terminal-only color. MP61-04 reports effective policy after profile load; curve-only overrides inherit average/mapped policy consistently. Focused logger and control tests pass; full profile/daemon and PTY coverage remain pending. MP61-05 remains metadata review; do not guess sensor meaning. |
| Physical evidence | CrackBook operator reports sustained use and graceful legacy fan handoff; exact release binary/config hashes and complete logs are not verified. MacPro6,1 limited idle RPM response and SIGINT automatic restoration at earlier revision `6cd9e31` only. iMac13,2 issue #19 reports read-only modern discovery, not fan control. No general per-model thermal, emergency, unattended, or modern-interface physical fan-control claim. Respect the separate [qualification procedure](physical-qualification.md). |
| Packaging and upgrade | Historical staged source/AUR results in roadmap are not a fresh pass on the release branch. Verify final suite, real Arch makepkg metadata and version comparison, install/uninstall, no automatic activation, configuration preservation, and rollback. |
| Authorization | Do not bypass protected master checks or merge while gates are unresolved. Inspect repository review/check requirements and confirm final candidate is current before merge. |
| Publication | After all release gates pass, merge the reviewed PR, verify master CI and tag its exact commit v2.0.0; publish stable release notes with explicit tested hardware limitations, provenance and source artifacts. No tag or release yet. |

The follow-up retrieved source through the GitHub connector and locally ran isolated C fixtures. Normal and ASan/UBSan (leak detection disabled) runs passed hwmon, sparse inventory, external providers, discovery rejection, logger, and model detection. GCC `-Werror -fanalyzer` passed hwmon, sparse inventory, external providers, discovery rejection, and model detection; logger fixture analyzer flags its existing stdout `dup2` restoration as a potential descriptor leak. Logger normal and sanitizer fixtures pass. Complete source build, profile/D-Bus/daemon suite and packaging remain unavailable locally because libconfig/libsystemd development dependencies are missing. Direct Git clone failed certificate verification. Do not weaken verification or waive CI.

## Open GitHub items

- [#4](https://github.com/ablakely/macfand/issues/4), [#9](https://github.com/ablakely/macfand/issues/9): synthetic profile-parser coverage addresses reported startup crashes; retest and seek affected hardware confirmation, do not close as physically qualified.
- [#10](https://github.com/ablakely/macfand/issues/10): generated-service packaging fix is present; final staged package gate needed.
- [#14](https://github.com/ablakely/macfand/issues/14): MacPro7,1 parser safety improvements do not qualify T2 support.
- [#19](https://github.com/ablakely/macfand/issues/19): legacy and modern applesmc capability detection is implemented; read-only iMac13,2 evidence and synthetic mode semantics are useful, not physical fan qualification.
- [#20](https://github.com/ablakely/macfand/pull/20): separate macsmc_hwmon backend and submitted changes remain open and outside this release candidate.

## Upgrade and rollback notes

Before a later approved installation, record existing package/version, service state, cooling controller, config and any locally edited profiles. Preserve backups of `/etc/macfand.conf` and the profile directory (installation preserves the config file but can replace shipped profile files). Check `profileDir` against the installed path, model and actual sensor identifiers, hardware bounds, and every customized threshold. Do not assume settings or historical profile labels are qualified on a new driver.

The default build requires libconfig, libsystemd development files and pkg-config. A clean `make WITH_DBUS=0` builds the standalone alternative; use a matching install mode. The default Arch VCS recipe remains macfand-git and derives its version from the Makefile plus Git revision; it is not a new stable binary package. The macctl build/install is separate and optional. No service activation or controller replacement is part of the package or release.

Keep the previous cooling service under owner control until a separately approved physical handoff. Never run competing fan controllers. In case of an unsuccessful approved activation, stop the candidate gracefully and independently verify firmware mode before restoring the prior package/config/controller, following the physical qualification rollback procedure. No cleanup guarantee exists after SIGKILL, panic, power loss or hardware failure.
