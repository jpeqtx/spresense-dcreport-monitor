# Third-party notices

## QZQSM library (vendored copies)

The `DcReportMonitorAll` and `DcReportMonitorAllUart` folders each contain
a vendored copy of the QZQSM library 1.4.0
(https://github.com/baggio63446333/QZQSM, tag 1.4.0), with a local patch
that assigns the Dc4 Is field in `decode_dc4()` (the field was never
assigned in 1.4.0). See `PATCH-NOTES.md` in each folder for the patch, its
basis in IS-QZSS-DCR-017, and the procedure for upstream updates.
The vendored files remain under the BSD 3-Clause License below
(Copyright (c) 2019, baggio63446333).

## QZQSM library (portions of this sketch)

Portions of `DcReportMonitorAll.ino` are derived from the `DcReportMonitor`
sample sketch of the QZQSM library
(https://github.com/baggio63446333/QZQSM).

Copyright (c) 2019, baggio63446333
Licensed under the BSD 3-Clause License:

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its contributors
   may be used to endorse or promote products derived from this software
   without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.

## QZSSDCX library (API use only)

This sketch uses the QZSSDCX library
(https://github.com/SWITCHSCIENCE/QZSSDCX) through its public API.
No code from the library is copied into this sketch.

Copyright (c) 2024 Switch Science
Licensed under the MIT License.
