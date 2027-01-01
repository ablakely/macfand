# License provenance review (draft)

The current repository declares MIT in [LICENSE](../LICENSE), added in
[c8517a8](https://github.com/ablakely/macfand/commit/c8517a8538f18a02880c498ccc51ee6425182308)
on 2022-06-26. Its ancestor macfanctld source at
[f958bb1](https://github.com/ablakely/macfand/tree/f958bb1860f598ba92f9dc2880cad8892124099e)
contains GPL version 3 or later notices on the original config.c, control.c
and macfanctl.c, attributed to Mikael Strom (2010); the historical
[Debian copyright](https://github.com/ablakely/macfand/blob/f958bb1860f598ba92f9dc2880cad8892124099e/debian/copyright)
also records GPLv3. That packaging was removed in the 2022 source cleanup.
The new Debian packaging was written independently using the current Makefile.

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

## Decision required

The maintainer should review which source portions were independently
written, which were inherited or adapted, their attribution and any
permissions received from original contributors. Decide appropriate
licensing and notices for the existing source and proposed binary after
that review; do not remove historical notices or assume that a new LICENSE
file resolves inherited rights. Retain appropriate attribution for any
retained legacy script. No license change or legal conclusion is made by
this document. Debian binary publication remains blocked on this review.
