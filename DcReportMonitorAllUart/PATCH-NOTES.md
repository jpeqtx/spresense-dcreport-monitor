# PATCH-NOTES — vendored QZQSM in DcReportMonitorAllUart

This sketch carries its own copy of the QZQSM library (`QZQSM.h`,
`QZQSM.cpp` in this folder) with one local fix. The QZQSM library
installed in the Arduino libraries folder is NOT used by this sketch
(the include is the quoted form `"QZQSM.h"`).

## Base version

- QZQSM 1.4.0, upstream https://github.com/baggio63446333/QZQSM
- Commit `43fab43ecdad852f8ea7bfdbfcfc7020038dbb7c` (tag `1.4.0`,
  identical to the installed library 1.4.0)
- License: BSD 3-Clause, Copyright (c) 2019, baggio63446333
  (license text retained at the top of both files)

## The patch (2 edit sites, both marked `[LOCAL PATCH 2026-11-29]`)

1. `QZQSM.cpp`, `decode_dc4()`: added `_u.Dc4.Is = get_val(53, 4);`
   - Bug: in 1.4.0, `decode_dc4()` assigns only Pn, Pm and Te[].
     `Is` (Information Serial Code) keeps whatever value the shared
     union held from a previous report, and `report_dc4()` prints it
     as the report's 「地震関連情報」 — a wrong value can be displayed
     for a Nankai Trough Earthquake report (Dc = 4).
   - Fix source: IS-QZSS-DCR-017, Figure 4.1.2-4 (Is starts at bit
     54, 1-based) and Table 4.1.2-18 (Is = 4 bits, range 1–15).
     The library's `get_val` uses 0-based bit positions, confirmed
     against its own Te (57), Pn (201) and Pm (207) positions in the
     same message, so Is is `get_val(53, 4)`.
   - Verified by a Python simulation of `get_val` + `decode_dc4`
     over synthetic 250-bit Dc4 frames: Is = 1, 4, 5, 6, 15 all
     extracted correctly, with Te/Pn/Pm unaffected.
2. `QZQSM.cpp`, top include: `<QZQSM.h>` changed to `"QZQSM.h"` so
   the vendored header is used when compiling this file.

No other changes to the library code.

## When upstream releases a new QZQSM

This sketch does not follow library updates automatically. A weekly
watch (see `~/workspace/spresense-dc-report/qzqsm-watch/`) tracks the
upstream repository; when it changes, the diff must be reviewed:
if upstream fixes this bug, delete the vendored files and restore
`#include <QZQSM.h>`; otherwise re-apply this patch on the new base.
