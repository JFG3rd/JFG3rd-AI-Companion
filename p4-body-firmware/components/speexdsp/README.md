# speexdsp (vendored)

From [xiph/speexdsp](https://github.com/xiph/speexdsp) release **SpeexDSP-1.2.1**
(commit `1b28a0f`), BSD-3-Clause (`COPYING`). Only what the echo canceller needs:
`mdf.c` (multi-delay block frequency-domain echo canceller), `preprocess.c`
(noise and residual-echo suppression), `filterbank.c`, `fftwrap.c` and kiss FFT.

Written for this build (not upstream): `src/config.h` (floating point, kiss FFT),
`src/os_support_custom.h` (allocations in PSRAM, messages to the ESP log),
`include/speex/speexdsp_config_types.h` (the types, normally generated). The
upstream files are unchanged.
