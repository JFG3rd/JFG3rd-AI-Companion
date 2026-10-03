/* Log ring buffer: every esp_log line goes to the serial port as before and
 * into a PSRAM ring that /api/log returns.
 *
 * The formatting buffer is static (no stack cost in the logging task) and
 * guarded by a mutex taken with a short timeout: a line that cannot get it
 * still reaches the serial port, it is only missing from the ring. ESP_LOG is
 * never called from an ISR (ESP_EARLY_LOG / ESP_DRAM_LOG are, and bypass
 * this hook). */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "log_ring.h"

static char *s_ring;
static size_t s_cap, s_head, s_len;  /* s_head: next write position */
static SemaphoreHandle_t s_lock;
static vprintf_like_t s_prev;
static char s_line[256];

static void ring_put(const char *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        s_ring[s_head] = p[i];
        s_head = s_head + 1 == s_cap ? 0 : s_head + 1;
    }
    s_len = s_len + n > s_cap ? s_cap : s_len + n;
}

static int ring_vprintf(const char *fmt, va_list args)
{
    va_list copy;
    va_copy(copy, args);
    const int r = s_prev ? s_prev(fmt, args) : vprintf(fmt, args);
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(5)) == pdTRUE) {
        int n = vsnprintf(s_line, sizeof(s_line), fmt, copy);
        if (n > 0) {
            if ((size_t)n >= sizeof(s_line)) {  /* cut: keep the line ending */
                n = sizeof(s_line) - 1;
                s_line[n - 1] = '\n';
            }
            ring_put(s_line, (size_t)n);
        }
        xSemaphoreGive(s_lock);
    }
    va_end(copy);
    return r;
}

esp_err_t log_ring_init(size_t bytes)
{
    if (s_ring) return ESP_OK;
    s_lock = xSemaphoreCreateMutex();
    s_ring = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    if (!s_lock || !s_ring) return ESP_ERR_NO_MEM;
    s_cap  = bytes;
    s_prev = esp_log_set_vprintf(ring_vprintf);
    return ESP_OK;
}

size_t log_ring_read(char *buf, size_t cap)
{
    if (!s_ring || cap == 0) {
        if (cap) buf[0] = '\0';
        return 0;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n     = s_len < cap - 1 ? s_len : cap - 1;  /* the newest n bytes */
    size_t start = (s_head + s_cap - n) % s_cap;
    for (size_t i = 0; i < n; i++) buf[i] = s_ring[(start + i) % s_cap];
    xSemaphoreGive(s_lock);
    buf[n] = '\0';
    return n;
}
