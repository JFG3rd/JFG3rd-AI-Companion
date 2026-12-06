// StatusView: temporary Milestone 1 engineering screen (320x240).
// Left: link / radar / motion text. Right: top-down plot of all 3 LD2450 targets.
// Replaced by the procedural FaceEngine in Milestone 3.
//
// Rendering goes to an off-screen canvas (PSRAM) and is pushed in one go to
// avoid flicker. A full push takes roughly 30 ms of SPI time, which is why the
// display has its own low rate (DISPLAY_UPDATE_RATE_HZ).
#pragma once

#include <M5GFX.h>

#include <cstdint>

struct StatusTarget {
    bool valid  = false;
    int16_t x_mm = 0;
    int16_t y_mm = 0;
};

struct StatusModel {
    const char* firmware  = "";
    const char* device_id = "";
    // network
    bool wifi         = false;
    const char* ip    = "";
    int32_t rssi      = 0;
    bool ws           = false;
    bool session      = false;  // hello_ack received
    int32_t rtt_ms    = -1;
    // radar
    const char* radar_status = "NO_DATA";
    float radar_hz           = 0.0f;
    uint32_t radar_valid     = 0;
    uint32_t radar_invalid   = 0;
    uint32_t radar_bytes     = 0;
    uint32_t radar_resyncs   = 0;
    uint8_t target_count     = 0;
    int8_t active            = -1;
    StatusTarget targets[3];
    int radar_x_sign         = 1;
    // motion
    const char* owner   = "";
    float head_yaw      = 0.0f;
    float head_pitch    = 0.0f;
    bool head_commanded = false;
    bool torque         = false;
    bool selftest       = false;
    // M1.4: pairing with the Pi: this code, the same as on Companion Control ("" = not pairing)
    const char* pairing_code = "";
    // OTA
    bool ota            = false;
    uint8_t ota_progress = 0;
};

class StatusView {
public:
    bool begin(M5GFX& display, float plot_range_mm);
    void render(const StatusModel& m);

private:
    void drawText(const StatusModel& m);
    void drawPlot(const StatusModel& m);

    M5GFX* _display = nullptr;
    M5Canvas _canvas;
    bool _ok              = false;
    float _plot_range_mm  = 6000.0f;
};
