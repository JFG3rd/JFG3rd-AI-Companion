#include "RunLog.h"

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_core_dump.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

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

// The task-watchdog interrupt writes the starving tasks here just before the panic; the next start reads it.
struct Starved {
    uint32_t magic;
    char text[64];
    uint8_t check;
};
RTC_NOINIT_ATTR Starved s_starved;

uint8_t starvedSum(const Starved& s)
{
    uint8_t sum = 0x3C;
    for (char c : s.text) sum = static_cast<uint8_t>(sum + static_cast<uint8_t>(c));
    return sum;
}

// Lines come as "\n - IDLE0 (CPU 0)" (and a header on some versions): keep the task parts, "; " between.
void starvedLine(void* opaque, const char* msg)
{
    (void)opaque;
    const char* p = std::strstr(msg, " - ");
    if (!p) return;
    p += 3;
    size_t n = std::strlen(s_starved.text);
    if (n && n + 2 < sizeof(s_starved.text)) {
        s_starved.text[n++] = ';';
        s_starved.text[n++] = ' ';
    }
    while (*p && *p != '\n' && n + 1 < sizeof(s_starved.text)) s_starved.text[n++] = *p++;
    s_starved.text[n] = '\0';
}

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
    if (r == ESP_RST_TASK_WDT && s_starved.magic == kMagic && s_starved.check == starvedSum(s_starved)) {
        s_starved.text[sizeof(s_starved.text) - 1] = '\0';
        s_crash.valid = true;  // even without a readable dump, the names are worth reporting
        std::snprintf(s_crash.starved, sizeof(s_crash.starved), "%s", s_starved.text);
    }
    std::memset(&s_starved, 0, sizeof(s_starved));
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
    if (s_crash.valid && s_crash.task[0] && n >= 0 && static_cast<size_t>(n) < cap) {
        n += std::snprintf(out + n, cap - n, "; last crash dump: %s pc 0x%08lx", s_crash.task,
                           static_cast<unsigned long>(s_crash.pc));
    }
    if (s_crash.starved[0] && n >= 0 && static_cast<size_t>(n) < cap) {
        std::snprintf(out + n, cap - n, "; starved: %s", s_crash.starved);
    }
}

void watchTask()
{
    if (esp_task_wdt_add(nullptr) != ESP_OK) ESP_LOGE(TAG, "task watchdog: %s not added", pcTaskGetName(nullptr));
}

void feed() { esp_task_wdt_reset(); }

// ------------------------------------------------------------------ CPU load
namespace {
constexpr uint32_t kCpuSampleMs = 5000;
constexpr UBaseType_t kMaxTasks = 40;
struct Seen {
    TaskHandle_t handle;
    configRUN_TIME_COUNTER_TYPE run;
};
TaskStatus_t* s_tasks = nullptr;  // PSRAM, kMaxTasks
Seen* s_seen          = nullptr;  // the previous sample's counters
UBaseType_t s_seen_n  = 0;
int64_t s_cpu_at_us   = 0;
uint32_t s_cpu_ms     = 0;
uint32_t s_cpu_log_ms = 0;
CpuLoad s_cpu;
}  // namespace

void sampleCpu(uint32_t now_ms)
{
    if (now_ms - s_cpu_ms < kCpuSampleMs && s_cpu_ms) return;
    s_cpu_ms = now_ms;
    if (!s_tasks) {
        s_tasks = static_cast<TaskStatus_t*>(heap_caps_malloc(kMaxTasks * sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM));
        s_seen  = static_cast<Seen*>(heap_caps_calloc(kMaxTasks, sizeof(Seen), MALLOC_CAP_SPIRAM));
        if (!s_tasks || !s_seen) return;
    }
    const UBaseType_t n = uxTaskGetSystemState(s_tasks, kMaxTasks, nullptr);
    const int64_t now_us = esp_timer_get_time();
    const int64_t span   = now_us - s_cpu_at_us;
    const bool first     = s_cpu_at_us == 0;
    s_cpu_at_us          = now_us;
    CpuLoad load;
    if (!first && span > 0 && n) {
        load.valid = true;
        uint32_t idle_us[2] = {0, 0};
        for (UBaseType_t i = 0; i < n; ++i) {
            const TaskStatus_t& t = s_tasks[i];
            configRUN_TIME_COUNTER_TYPE before = t.ulRunTimeCounter;  // a new task: counted from its start
            for (UBaseType_t k = 0; k < s_seen_n; ++k) {
                if (s_seen[k].handle == t.xHandle) {
                    before = s_seen[k].run;
                    break;
                }
            }
            const uint32_t used = static_cast<uint32_t>(t.ulRunTimeCounter - before);  // wraps fine
            const uint32_t pct  = static_cast<uint32_t>(std::min<int64_t>(100, used * 100LL / span));
            if (std::strncmp(t.pcTaskName, "IDLE", 4) == 0) {
                const int core = t.pcTaskName[4] == '1' ? 1 : 0;
                idle_us[core] += used;
                continue;
            }
            // Keep the busiest few, sorted.
            uint8_t at = load.count;
            while (at > 0 && load.top[at - 1].pct < pct) --at;
            if (at >= 6) continue;
            const uint8_t last = std::min<uint8_t>(load.count, 5);
            for (uint8_t j = last; j > at; --j) load.top[j] = load.top[j - 1];
            std::snprintf(load.top[at].name, sizeof(load.top[at].name), "%s", t.pcTaskName);
            load.top[at].core = t.xCoreID == tskNO_AFFINITY ? -1 : static_cast<int8_t>(t.xCoreID);
            load.top[at].pct  = static_cast<uint8_t>(pct);
            if (load.count < 6) ++load.count;
        }
        for (int c = 0; c < 2; ++c) {
            load.idle[c]       = static_cast<uint8_t>(std::min<int64_t>(100, idle_us[c] * 100LL / span));
            load.least_idle[c]      = s_cpu.least_idle[c];
            load.least_idle_at_s[c] = s_cpu.least_idle_at_s[c];
            if (load.idle[c] < load.least_idle[c]) {
                load.least_idle[c]      = load.idle[c];
                load.least_idle_at_s[c] = now_ms / 1000;
            }
        }
        s_cpu = load;
        // Into the log when a core runs short (the panel's Logs page; the watchdog fires at 30 s of none),
        // at most every 30 s.
        if ((load.idle[0] < 10 || load.idle[1] < 10) && now_ms - s_cpu_log_ms >= 30000) {
            s_cpu_log_ms = now_ms;
            char text[160];
            int len = std::snprintf(text, sizeof(text), "cpu: idle core0 %u%%, core1 %u%%; busiest", load.idle[0],
                                    load.idle[1]);
            for (uint8_t j = 0; j < load.count && len > 0 && len < static_cast<int>(sizeof(text)); ++j) {
                len += std::snprintf(text + len, sizeof(text) - len, " %s/%d %u%%", load.top[j].name,
                                     load.top[j].core, load.top[j].pct);
            }
            ESP_LOGW(TAG, "%s", text);
        }
    }
    s_seen_n = n;
    for (UBaseType_t i = 0; i < n; ++i) s_seen[i] = {s_tasks[i].xHandle, s_tasks[i].ulRunTimeCounter};
}

const CpuLoad& cpu() { return s_cpu; }

}  // namespace runlog

// ESP-IDF's hook in the task watchdog's interrupt, just before the panic: which tasks starved. No logging
// here (interrupt); the next start reports it (runlog::begin).
extern "C" void esp_task_wdt_isr_user_handler(void)
{
    using namespace runlog;
    std::memset(&s_starved, 0, sizeof(s_starved));
    esp_task_wdt_print_triggered_tasks(starvedLine, nullptr, nullptr);
    s_starved.magic = kMagic;
    s_starved.check = starvedSum(s_starved);
}
