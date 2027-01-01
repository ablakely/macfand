# License provenance review and approved correction

The repository previously declared MIT (preserved in [LICENSE-MIT](../LICENSE-MIT)), added in
[c8517a8](https://github.com/ablakely/macfand/commit/c8517a8538f18a02880c498ccc51ee6425182308)
on 2022-06-26. Its ancestor macfanctld source at
[f958bb1](https://github.com/ablakely/macfand/tree/f958bb1860f598ba92f9dc2880cad8892124099e)
contains GPL version 3 or later notices on the original config.c, control.c
and macfanctl.c, attributed to Mikael Strom (2010); the historical
[Debian copyright](https://github.com/ablakely/macfand/blob/f958bb1860f598ba92f9dc2880cad8892124099e/debian/copyright)
also records GPLv3. That packaging was removed in the 2022 source cleanup.
The new Debian packaging was written independently using the current Makefile.

## Fork chronology

- [7640b3e7](https://github.com/ablakely/macfand/commit/7640b3e70accb16d1e0d820d5f8cbf1071ff2772), 2022-06-25: first fork changes modify the original GPL-covered control.c and control.h to support more fans and sensors.
- [c8517a8](https://github.com/ablakely/macfand/commit/c8517a8538f18a02880c498ccc51ee6425182308), 2022-06-26: MIT LICENSE was introduced before the documented major rewrite.
- [b29cd716](https://github.com/ablakely/macfand/commit/b29cd716f4d5e48801b8dd583835d210a39badbe), 2022-06-28: major recoding includes new files and Git-recorded renames of inherited config.c, control.c and daemon sources.
- [a9db0281](https://github.com/ablakely/macfand/commit/a9db028194a8a6e1856de3d9b652076db900569e), 2022-07-03: the beta substantially replaces the inherited implementations. This establishes development chronology, not independent authorship of every element.

The conservative proposed resolution is to review distribution of the combined
derived program under GPL-3.0-or-later, restoring applicable upstream
attribution, retaining existing MIT notices/grants on independently licensed
contributions, and aligning package metadata. GPLv3 section 5 describes
conditions for distribution of modified covered source; MIT/Expat terms are
GPL-compatible according to the FSF. The maintainer approved this route. The combined project's LICENSE, NOTICE.md, inherited source attribution, and package metadata now record GPL-3.0-or-later; the earlier MIT notice remains intact.

## Initial comparison at 7cb75bb

- The legacy [init.d](../init.d) script matches the retrieved historical script text
  after changing only its NAME assignment. It is not installed in the
  current Debian binary, which uses a generated systemd service, but it
  remains in the source tree.
- Comparison of original config.c and control.c with their current
  counterparts (normalizing whitespace and omitting short/generic lines
  and comments) found no identical informative lines under that heuristic.
  The current daemon entry point has a few matching conventional
  initialization and cleanup statements. This is a screening comparison,
  not proof of independent authorship or a determination of licensing.
- The current Makefile acknowledges macfanctld as its origin. The historical
  notices and retained script warrant review before declaring all sources
  MIT-only or preparing final Debian copyright metadata.

## Maintainer disposition

The maintainer approved distribution of the combined project under GPL-3.0-or-later, with the earlier MIT notice and valid grants retained and original author attribution restored. See [NOTICE.md](../NOTICE.md). This is a conservative correction based on historical evidence, not a certification of every individual file's rights. Final packages must contain the corrected notices and identify their corresponding source commit. Previously published tags are not rewritten; an AUR recipe refresh and corrected release publication require separate verification and approval.
