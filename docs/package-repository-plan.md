# MacControl package repository plan

This is a local architecture plan only. It does not create a repository, generate signing keys, publish packages, or change package trust on CrackBook.

## Channels and trust boundaries

Linux CrackBook may publish two optional Arch channels:

| Channel | Purpose | Signing authority | Intended users |
|---|---|---|---|
| `crackbook-candidate` | Hardware and kernel candidate qualification | Candidate package and database key | Test systems whose operators explicitly trust candidate packages |
| `crackbook` | Reviewed stable kernel and application packages | Separate stable release key | Systems opting into stable Linux CrackBook packages |

Candidate package builders must not possess the stable private key. Candidate and stable trust must remain independently configurable. A host that trusts only the stable key must reject candidate artifacts, even if they are copied into the stable mirror by mistake.

Package archive signatures and repository database signatures are separate checks. Require both for these channels (`SigLevel = Required DatabaseRequired TrustedOnly`) and verify the selected values against the minimum supported pacman release before publication. Never use `TrustAll` or silently fall back to unsigned package/database metadata. Arch's signing documentation distinguishes package-signature policy from database-signature policy; repository database signatures are produced separately from package signatures ([Pacman package signing](https://wiki.archlinux.org/title/Pacman/Package_signing), [repository database signing](https://wiki.archlinux.org/title/DeveloperWiki%3ARepo_DB_Signing)).

The stable private key should remain offline or in a dedicated signing service with narrowly scoped access. Candidate signing keys may be available to a constrained build/release worker, but should not be embedded in build images or ordinary package infrastructure. Publish key fingerprints and revocation/rotation instructions through an independently trusted channel before asking clients to trust a keyring package. Do not bootstrap a signing key solely from the repository it authenticates.

## Build and promotion flow

1. Build each package from a reviewed source revision in a clean Arch build root with declared dependencies. Record source commit, package version/release, architecture, build environment, dependency versions, and package digest.
2. Sign candidate package artifacts with the candidate key. Publish only after the candidate repository database and signatures are generated and verified together.
3. Qualify the candidate set on disposable or explicitly designated test systems. Record kernel, headers, module ABI, hardware, test results, known limitations, and rollback package versions. Kernel and matching headers are promoted as one release unit.
4. Promote an exact candidate artifact set by digest. Verify candidate signatures and provenance, rerun release checks, then attach stable package signatures using the separate stable key. Do not rebuild silently during promotion; if a rebuild is required, treat it as a new candidate and repeat qualification.
5. Construct and sign a staged stable database that references only already-uploaded, stable-signed packages. Verify package and database signatures using a clean client configured with the documented trust policy.
6. Publish the database and package set atomically (for example, switch a versioned repository directory or metadata pointer only after all referenced files are available). Retain prior package artifacts and database snapshots for rollback and mirror recovery.
7. Announce the source revisions, package digests, signatures, supported upgrade path, and rollback guidance. Keep candidate and stable repository configuration examples separate.

Package versioning must be checked with pacman's version comparison tooling. Do not publish different contents under the same package name, version, release, and architecture across channels. A channel switch must have documented version semantics and must not require users to disable signature checks or force an unsafe downgrade.

## Package boundaries

- `macfand` remains independently buildable on standard Linux and preserves the `macfand-git` AUR path. It does not depend on a CrackBook kernel or repository.
- `maccontrold` and `macctl` may share source/build infrastructure while remaining distinct packages and executables.
- `mac-applet` and `mac-overview` remain separate projects and packages.
- `linux-crackbook` and `linux-crackbook-headers` are kernel-distribution packages. Headers must match the exact kernel package build and ABI.
- Optional integrations may declare a kernel capability dependency only when that feature truly requires it. Ordinary fan control, status, and desktop applications must not acquire an unconditional custom-kernel dependency.
- A future Debian repository is a separate design using APT's signed Release metadata and distro-native package conventions; it must not reuse pacman repository databases or trust configuration.

## Release gates and operations

- Keep build, package, and signing roles separated. Signing keys are never copied into source repositories, CI logs, package archives, or public build workers.
- Test clean install, upgrade, downgrade/rollback, key rotation, revoked-key rejection, stale mirror behavior, and interrupted publication with disposable client roots.
- Verify that repository metadata does not point to missing packages and that stale mirrors cannot cause an unsigned fallback.
- Keep service enablement opt-in. Package installation must not start macfand or stop another cooling service.
- Never couple repository promotion to physical fan activation. Hardware qualification remains model/interface specific and requires its separate owner-approved procedure.

Repository creation and key generation remain future owner-authorized work. Until then, these contracts stay documented in the macfand repository.
