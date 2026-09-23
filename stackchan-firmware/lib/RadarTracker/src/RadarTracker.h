// RadarTracker: owns the LD2450 serial link and turns the byte stream into a
// radar snapshot (targets, provisional active target, link health).
//
// Runs on the StackChan so the reflex loop (radar -> eyes/head) never waits on
// the network. The Pi only receives summarized presence telemetry.
#pragma once

#include <Arduino.h>

#include "LD2450Parser.h"
#include "RadarAnalysis.h"

// Explicit hardware binding. Pins and baud are authoritative (see Config.h);
// the serial instance is injected so no UART number is baked in here.
struct RadarSerialConfig {
    HardwareSerial* port   = nullptr;
    int rx_pin             = -1;
    int tx_pin             = -1;
    uint32_t baud          = 256000;
    uint32_t serial_config = SERIAL_8N1;
    size_t rx_buffer_bytes = 2048;
    size_t max_bytes_per_poll = 512;
    uint32_t stale_after_ms   = 500;
};

struct RadarSnapshot {
    ld2450::Frame frame;
    int active                   = -1;  // provisional (nearest) target slot, -1 = none
    uint8_t count                = 0;
    ld2450::RadarStatus status   = ld2450::RadarStatus::NoData;
    uint32_t last_frame_age_ms   = UINT32_MAX;  // UINT32_MAX = never
    float frame_rate_hz          = 0.0f;
    ld2450::ParserStats stats;
};

class RadarTracker {
public:
    bool begin(const RadarSerialConfig& cfg);

    // Drain available bytes into the parser. Cheap; call every loop pass.
    void poll(uint32_t now_ms);
    // Update health, frame rate and target selection.
    void process(uint32_t now_ms);

    const RadarSnapshot& snapshot() const { return _snap; }

    // Pause reading (e.g. during OTA). On resume, stale bytes are discarded.
    void setPaused(bool paused);
    bool paused() const { return _paused; }

private:
    RadarSerialConfig _cfg;
    ld2450::LD2450Parser _parser;
    ld2450::FrameRateMeter _rate;
    ld2450::Frame _latest;
    RadarSnapshot _snap;
    uint32_t _last_frame_ms = 0;
    bool _have_frame        = false;
    bool _paused            = false;
    bool _started           = false;
};
