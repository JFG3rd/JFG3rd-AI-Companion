#pragma once

/* The last few KB of the body's log in PSRAM, for /api/log: the log is
 * readable without the USB cable. Every line still goes to the serial port. */

#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Hooks esp_log; call once, early, after the scheduler runs. */
esp_err_t log_ring_init(size_t bytes);

/* Copies the buffered log, oldest first, into buf (NUL-terminated); returns
 * its length. */
size_t log_ring_read(char *buf, size_t cap);

#ifdef __cplusplus
}
#endif
