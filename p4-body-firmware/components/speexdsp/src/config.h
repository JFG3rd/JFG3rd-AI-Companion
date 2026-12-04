/* Written for this build (the autotools would generate it). The ESP32-P4 has a single-precision FPU:
 * floating point, kiss FFT (speexdsp's own, no external library). */
#pragma once

#define FLOATING_POINT 1
#define USE_KISS_FFT 1
#define EXPORT
#define OS_SUPPORT_CUSTOM 1  /* os_support_custom.h: the state goes to PSRAM */
