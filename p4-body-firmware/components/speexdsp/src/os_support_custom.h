/* speexdsp's allocations go to PSRAM: the echo canceller's state (~100 KB with a 128 ms tail) would eat
 * the internal RAM Wi-Fi and LVGL need. Errors and warnings go to the ESP log. */
#pragma once

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

#define OVERRIDE_SPEEX_ALLOC
static inline void *speex_alloc(int size)
{
    void *p = heap_caps_calloc(1, (size_t)size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : calloc(1, (size_t)size);
}

#define OVERRIDE_SPEEX_ALLOC_SCRATCH
static inline void *speex_alloc_scratch(int size) { return speex_alloc(size); }

#define OVERRIDE_SPEEX_REALLOC
static inline void *speex_realloc(void *ptr, int size) { return heap_caps_realloc(ptr, (size_t)size, MALLOC_CAP_SPIRAM); }

#define OVERRIDE_SPEEX_FREE
static inline void speex_free(void *ptr) { heap_caps_free(ptr); }

#define OVERRIDE_SPEEX_FREE_SCRATCH
static inline void speex_free_scratch(void *ptr) { heap_caps_free(ptr); }

#define OVERRIDE_SPEEX_FATAL
static inline void _speex_fatal(const char *str, const char *file, int line)
{
    ESP_LOGE("speexdsp", "fatal (%s:%d): %s", file, line, str);
    abort();
}

#define OVERRIDE_SPEEX_WARNING
static inline void speex_warning(const char *str) { ESP_LOGW("speexdsp", "%s", str); }

#define OVERRIDE_SPEEX_WARNING_INT
static inline void speex_warning_int(const char *str, int val) { ESP_LOGW("speexdsp", "%s %d", str, val); }

#define OVERRIDE_SPEEX_NOTIFY
static inline void speex_notify(const char *str) { ESP_LOGI("speexdsp", "%s", str); }

#define OVERRIDE_SPEEX_PUTC
static inline void _speex_putc(int ch, void *file) { (void)ch; (void)file; }
