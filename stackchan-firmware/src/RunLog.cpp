#include "RunLog.h"

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_core_dump.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_task_wdt.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

static const char* TAG = "RunLog";

namespace runlog {
namespace {

constexpr uint32_t kMagic       = 0x4A464733;  // "JFG3"
constexpr uint32_t kWatchdogS   = 30;          // a task silent this long: panic, dump, restart

struct Crumb {
    uint32_t magic;
    uint32_t uptime_s;
    uint32_t min_heap;
    uint32_t ws_down_s;
    int8_t rssi;
    uint8_t wifi;
    uint8_t ws;
    uint8_t check;  // a simple sum, so leftover RTC garbage with the right magic is not believed
};

RTC_NOINIT_ATTR Crumb s_crumb;

const char* s_reason = "unknown";
Previous s_prev;
Crash s_crash;
uint32_t s_ws_down_since = 0;
bool s_ws_seen           = false;
uint32_t s_min_heap      = UINT32_MAX;

uint8_t checksum(const Crumb& c)
{
    const auto* p = reinterpret_cast<const uint8_t*>(&c);
    uint8_t sum   = 0x5A;
    for (size_t i = 0; i < offsetof(Crumb, check); ++i) sum = static_cast<uint8_t>(sum + p[i]);
    return sum;
}

const char* reasonText(esp_reset_reason_t r)
{
    switch (r) {
        case ESP_RST_POWERON: return "power on";
        case ESP_RST_EXT: return "reset pin";
        case ESP_RST_SW: return "software restart";
        case ESP_RST_PANIC: return "panic";
        case ESP_RST_INT_WDT: return "interrupt watchdog";
        case ESP_RST_TASK_WDT: return "task watchdog";
        case ESP_RST_WDT: return "other watchdog";
        case ESP_RST_DEEPSLEEP: return "deep sleep";
        case ESP_RST_BROWNOUT: return "brown-out";
        case ESP_RST_SDIO: return "sdio";
        case ESP_RST_USB: return "usb";
        case ESP_RST_JTAG: return "jtag";
        default: return "unknown";
    }
}

void readCrash()
{
    if (esp_core_dump_image_check() != ESP_OK) return;  // none stored (or erased)
    static esp_core_dump_summary_t sum;               // ~200 bytes: not on the setup stack
    if (esp_core_dump_get_summary(&sum) != ESP_OK) {
        esp_core_dump_image_erase();  // unreadable: do not keep it either
        return;
    }
    s_crash.valid = true;
    std::snprintf(s_crash.task, sizeof(s_crash.task), "%s", sum.exc_task);
    s_crash.pc        = sum.exc_pc;
    s_crash.depth     = static_cast<uint8_t>(std::min<uint32_t>(sum.exc_bt_info.depth, 16));
    s_crash.corrupted = sum.exc_bt_info.corrupted;
    for (uint8_t i = 0; i < s_crash.depth; ++i) s_crash.bt[i] = sum.exc_bt_info.bt[i];
    std::snprintf(s_crash.elf_sha, sizeof(s_crash.elf_sha), "%.16s",
                  reinterpret_cast<const char*>(sum.app_elf_sha256));
    // Reported by this start only (kept in RAM for /api/status): erased from flash, so an old dump is
    // never shown again as if new (2026-12-06: one from 12-05 came back with every power-on).
    if (esp_core_dump_image_erase() != ESP_OK) ESP_LOGW(TAG, "crash dump not erased");
}

}  // namespace

void begin()
{
    const esp_reset_reason_t r = esp_reset_reason();
    s_reason                   = reasonText(r);
    if (r != ESP_RST_POWERON && s_crumb.magic == kMagic && s_crumb.check == checksum(s_crumb)) {
        s_prev.valid     = true;
        s_prev.uptime_s  = s_crumb.uptime_s;
        s_prev.wifi      = s_crumb.wifi;
        s_prev.ws        = s_crumb.ws;
        s_prev.rssi      = s_crumb.rssi;
        s_prev.min_heap  = s_crumb.min_heap;
        s_prev.ws_down_s = s_crumb.ws_down_s;
    }
    std::memset(&s_crumb, 0, sizeof(s_crumb));
    readCrash();
    char text[200];
    describe(text, sizeof(text));
    ESP_LOGW(TAG, "started after: %s", text);

    // The task watchdog: the framework starts it at 5 s for the idle task only; 30 s from here on
    // (before the network and screen tasks add themselves). The main loop joins in watchLoop().
    const esp_task_wdt_config_t cfg = {kWatchdogS * 1000, (1u << 0), true};
    if (esp_task_wdt_reconfigure(&cfg) != ESP_OK) ESP_LOGE(TAG, "task watchdog not reconfigured");
}

void watchLoop() { enableLoopWDT(); }  // the framework feeds it after each loop()

void note(uint32_t now_ms, bool wifi, bool ws, int8_t rssi, uint32_t free_heap)
{
    s_min_heap = std::min(s_min_heap, free_heap);
    if (ws) {
        s_ws_seen       = true;
        s_ws_down_since = now_ms;
    }
    s_crumb.uptime_s  = now_ms / 1000;
    s_crumb.min_heap  = s_min_heap;
    s_crumb.ws_down_s = s_ws_seen && !ws ? (now_ms - s_ws_down_since) / 1000 : 0;
    s_crumb.rssi      = rssi;
    s_crumb.wifi      = wifi;
    s_crumb.ws        = ws;
    s_crumb.magic     = kMagic;
    s_crumb.check     = checksum(s_crumb);
}

const char* resetReason() { return s_reason; }
const Previous& previous() { return s_prev; }
const Crash& crash() { return s_crash; }

void describe(char* out, size_t cap)
{
    int n = std::snprintf(out, cap, "%s", s_reason);
    if (s_prev.valid && n >= 0 && static_cast<size_t>(n) < cap) {
        n += std::snprintf(out + n, cap - n, ", previous run %.1f h (wifi %s, link %s", s_prev.uptime_s / 3600.0,
                           s_prev.wifi ? "up" : "down", s_prev.ws ? "up" : "down");
        if (!s_prev.ws && s_prev.ws_down_s && static_cast<size_t>(n) < cap)
            n += std::snprintf(out + n, cap - n, " for %lu min", static_cast<unsigned long>(s_prev.ws_down_s / 60));
        if (static_cast<size_t>(n) < cap)
            n += std::snprintf(out + n, cap - n, ", rssi %d, least heap %lu)", s_prev.rssi,
                               static_cast<unsigned long>(s_prev.min_heap));
    }
    if (s_crash.valid && n >= 0 && static_cast<size_t>(n) < cap) {
        std::snprintf(out + n, cap - n, "; last crash dump: %s pc 0x%08lx", s_crash.task,
                      static_cast<unsigned long>(s_crash.pc));
    }
}

void watchTask()
{
    if (esp_task_wdt_add(nullptr) != ESP_OK) ESP_LOGE(TAG, "task watchdog: %s not added", pcTaskGetName(nullptr));
}

void feed() { esp_task_wdt_reset(); }

}  // namespace runlog
