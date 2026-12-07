#include "LogRing.h"

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

extern "C" int log_printfv(const char* format, va_list arg);  // Arduino's (esp32-hal-uart.c)

namespace {
char* s_ring          = nullptr;
size_t s_cap          = 0;
size_t s_head         = 0;  // the next write position
size_t s_len          = 0;
SemaphoreHandle_t s_lock = nullptr;
vprintf_like_t s_prev = nullptr;
char s_line[256];  // static: no stack cost in the logging task (under s_lock)

void put(const char* p, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        if (p[i] == '\r') continue;  // Arduino ends lines with CRLF
        s_ring[s_head] = p[i];
        s_head         = s_head + 1 == s_cap ? 0 : s_head + 1;
        if (s_len < s_cap) ++s_len;
    }
}

// A line that cannot get the lock in 5 ms still reaches the console; it is only missing here.
void keep(const char* fmt, va_list args)
{
    if (s_ring == nullptr || xPortInIsrContext()) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(5)) != pdTRUE) return;
    int n = std::vsnprintf(s_line, sizeof(s_line), fmt, args);
    if (n > 0) {
        if (static_cast<size_t>(n) >= sizeof(s_line)) {  // cut: keep the line ending
            n                = sizeof(s_line) - 1;
            s_line[n - 1]    = '\n';
        }
        put(s_line, static_cast<size_t>(n));
    }
    xSemaphoreGive(s_lock);
}

int idfVprintf(const char* fmt, va_list args)
{
    va_list copy;
    va_copy(copy, args);
    const int r = s_prev ? s_prev(fmt, args) : std::vprintf(fmt, args);
    keep(fmt, copy);
    va_end(copy);
    return r;
}
}  // namespace

extern "C" int __wrap_log_printf(const char* fmt, ...)
{
    va_list args, copy;
    va_start(args, fmt);
    va_copy(copy, args);
    const int r = log_printfv(fmt, args);
    keep(fmt, copy);
    va_end(copy);
    va_end(args);
    return r;
}

namespace logring {

bool begin(size_t bytes)
{
    if (s_ring) return true;
    s_lock = xSemaphoreCreateMutex();
    auto* ring = static_cast<char*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!s_lock || !ring) return false;
    s_cap  = bytes;
    s_ring = ring;
    s_prev = esp_log_set_vprintf(idfVprintf);
    return true;
}

size_t read(char* buf, size_t cap)
{
    if (cap == 0) return 0;
    if (!s_ring) {
        buf[0] = '\0';
        return 0;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t n           = s_len < cap - 1 ? s_len : cap - 1;  // the newest n bytes
    const size_t start = (s_head + s_cap - n) % s_cap;
    for (size_t i = 0; i < n; ++i) buf[i] = s_ring[(start + i) % s_cap];
    xSemaphoreGive(s_lock);
    // Start at a whole line (the oldest one may have been cut by the ring).
    size_t skip = 0;
    if (n == s_cap) {
        while (skip < n && buf[skip] != '\n') ++skip;
        if (skip < n) ++skip;
    }
    std::memmove(buf, buf + skip, n - skip);
    buf[n - skip] = '\0';
    return n - skip;
}

}  // namespace logring
