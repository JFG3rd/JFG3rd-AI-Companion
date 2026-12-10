// RunLog: why the head last restarted, and what it was doing just before (2026-12-05).
//
// The head hung or crashed overnight with nothing to show for it afterwards. Now each start keeps:
//  - the reset reason (power on, panic, watchdog, brown-out, software restart ...);
//  - a breadcrumb from the previous run, kept in RTC memory across every reset but a power cut:
//    how long it ran, Wi-Fi and the Pi link at the end, the least free heap, how long the link was down;
//  - the summary of the last crash dump in flash (the framework writes one on every panic): task,
//    program counter and backtrace, decoded on the Mac with the firmware's ELF (xtensa addr2line).
//    It is erased once read, so only the start right after a crash reports it.
// The task watchdog (30 s) covers the main loop, the network task and the screen task, so a frozen
// task becomes a panic: a crash dump and a restart instead of a dead head.
#pragma once

#include <cstddef>
#include <cstdint>

namespace runlog {

struct Previous {
    bool valid          = false;  // false after a power cut (RTC memory lost) or the first start
    uint32_t uptime_s   = 0;
    bool wifi           = false;
    bool ws             = false;
    int8_t rssi         = 0;
    uint32_t min_heap   = 0;
    uint32_t ws_down_s  = 0;      // how long the Pi link had been down at the end
};

struct Crash {
    bool valid   = false;
    char task[16] = "";
    uint32_t pc  = 0;
    uint32_t bt[16] = {};
    uint8_t depth = 0;
    bool corrupted = false;
    char elf_sha[17] = "";        // first 16 hex digits of the crashed build's ELF SHA-256
    // A task-watchdog reset (2026-12-09): the tasks that did not feed it, e.g. "IDLE0 (CPU 0)". The dump's
    // task is only whatever was running when it fired; this is the one that starved.
    char starved[64] = "";
};

// Where the CPU time went (2026-12-09): per core the idle share, and the busiest tasks, over the last
// sample (~5 s). A core with no idle time for 30 s is a task-watchdog reset.
struct CpuTask {
    char name[16] = "";
    int8_t core   = -1;  // -1: either core
    uint8_t pct   = 0;   // of one core
};
struct CpuLoad {
    bool valid        = false;
    uint8_t idle[2]   = {0, 0};      // percent, per core
    uint8_t least_idle[2] = {100, 100};  // the lowest seen since start
    uint32_t least_idle_at_s[2] = {0, 0};  // the uptime when it was seen (startup or later?)
    CpuTask top[6];
    uint8_t count     = 0;
};

void begin();      // at the very start: the reason, the breadcrumb, the crash dump; the watchdog at 30 s
void watchLoop();  // at the end of setup: the main loop under the watchdog too
void note(uint32_t now_ms, bool wifi, bool ws, int8_t rssi, uint32_t free_heap);  // each ~1 s
const char* resetReason();
const Previous& previous();
const Crash& crash();
// "panic, previous run 9.1 h (wifi up, link down 540 min, rssi -74), crash in loopTask pc 0x42001234"
void describe(char* out, size_t cap);
// The task watchdog for the calling task (the network and screen tasks); feed() each loop.
void watchTask();
void feed();
// From the main loop, often; it samples every ~5 s (and logs a line when a core runs short of idle time).
void sampleCpu(uint32_t now_ms);
const CpuLoad& cpu();

}  // namespace runlog
