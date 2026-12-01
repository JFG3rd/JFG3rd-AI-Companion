// RadarBridge: the LD2450 radar wired to the body display, forwarded to the head.
//
// Optional hardware: with the P4X body display the radar goes on its J1 header
// (5V pin 4, GND pin 20, P4 RX = GPIO4 pin 18 <- radar TX, P4 TX = GPIO5 pin 16
// -> radar RX), which keeps the radar cable out of the head's servo joints.
// Without a radar connected nothing arrives and nothing is sent.
//
// Its own FreeRTOS task: read the UART, check each frame with the shared LD2450
// parser, and send every valid frame, unchanged, to the head that subscribed
// last (shared/firmware/RadarLink). The head runs the reflex loop; the body and
// the Pi only carry bytes. Never blocks the app task.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdint>
#include <mutex>

#include "LD2450Parser.h"
#include "RadarAnalysis.h"
#include "RadarLink.h"

struct RadarBridgeStatus {
    ld2450::RadarStatus status  = ld2450::RadarStatus::NoData;
    float frame_rate_hz         = 0.0f;
    uint32_t last_frame_age_ms  = UINT32_MAX;
    ld2450::ParserStats stats;
    uint32_t sent               = 0;  // datagrams sent to the head
    uint32_t send_errors        = 0;
    bool head_subscribed        = false;
    char head_ip[16]            = "";
    char head_id[radarlink::kIdMax + 1] = "";
    ld2450::Frame frame;              // the latest valid frame (sensor coordinates), for the body's menu
    bool paused                 = false;
};

class RadarBridge {
public:
    bool begin();
    RadarBridgeStatus status() const;
    // While paused (a firmware upload), frames are still read but not sent to the head.
    void setPaused(bool on) { _paused.store(on); }

private:
    static void taskEntry(void* arg);
    void taskLoop();
    void pollSubscribes(uint32_t now_ms);
    void forward(const uint8_t* frame, uint32_t now_ms);
    // Hi-Link's command protocol on the same UART: send one command, wait for its ack.
    bool command(uint16_t cmd, const uint8_t* value, size_t value_len, uint32_t timeout_ms);
    // The radar talks at another rate than config::RADAR_BAUD: switch it (once per boot).
    void switchRadarBaud(uint32_t now_ms);

    int _sock = -1;
    uint32_t _seq = 0;
    ld2450::LD2450Parser _parser;
    ld2450::FrameRateMeter _rate;
    radarlink::Subscription _sub;
    uint32_t _last_frame_ms = 0;
    bool _have_frame        = false;
    uint32_t _last_log_ms   = 0;
    uint32_t _last_dump_ms  = 0;  // raw bytes shown while no frame was recognised
    // Baud rates tried while bytes arrive but no frame does; the first is config::RADAR_BAUD.
    static constexpr uint32_t kBauds[] = {256000, 115200, 57600, 38400, 230400, 460800, 9600, 19200};
    size_t _baud_index      = 0;
    bool _baud_switch_due   = false;
    bool _baud_switch_tried = false;
    uint32_t _baud_since_ms = 0;
    uint32_t _search_bytes  = 0;

    mutable std::mutex _mutex;  // guards _status
    RadarBridgeStatus _status;
    std::atomic<uint32_t> _sent{0};
    std::atomic<uint32_t> _send_errors{0};
    std::atomic<bool> _paused{false};
};
