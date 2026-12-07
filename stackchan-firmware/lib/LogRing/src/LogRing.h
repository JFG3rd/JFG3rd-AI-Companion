// LogRing: the head's recent log in PSRAM, for GET /api/log (2026-12-07, the panel's Logs page).
//
// Every line still goes to the USB console as before. The project's ESP_LOGx (Arduino maps them to
// log_printf) are caught by wrapping log_printf at link time (-Wl,--wrap=log_printf in platformio.ini);
// ESP-IDF's own esp_log lines (errors only in the prebuilt framework) through esp_log_set_vprintf.
// The line format is Arduino's: "[  12345][I][File.cpp:42] func(): [TAG] text", milliseconds since start.
#pragma once

#include <cstddef>

namespace logring {

// Once, early (before most logging; lines before it reach only the console).
bool begin(size_t bytes);
// The newest part of the log, oldest line first, into buf (NUL-terminated); returns its length.
size_t read(char* buf, size_t cap);

}  // namespace logring
