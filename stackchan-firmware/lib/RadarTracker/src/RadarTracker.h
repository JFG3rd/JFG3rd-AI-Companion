// RadarTracker: owns the LD2450 links and turns their bytes into a radar
// snapshot (targets, provisional active target, link health).
//
// Two ways to wire the radar, and the head supports both at the same time, so
// there is nothing to configure:
//   Uart     the radar is on the head's PORT.C (build without the body display);
//   Network  the radar is on the body display (ESP32-P4X, J1 header), which
//            forwards every raw frame over UDP (shared/firmware/RadarLink). The
//            head asks for them with a broadcast subscribe every 2 s.
// The source that delivered the last valid frame is the active one; the head's
// own UART wins if both deliver. Each source has its own parser, and the reflex
// loop (radar -> eyes/head) stays on the head: the Pi is never in the path.
#pragma once

#include <Arduino.h>
#include <WiFiUdp.h>

#include "LD2450Parser.h"
#include "RadarAnalysis.h"
#include "RadarLink.h"

// Explicit hardware binding. Pins and baud are authoritative (see Config.h);
// the serial instance is injected so no UART number is baked in here.
struct RadarSerialConfig {
    // UART source; port = nullptr disables it.
    HardwareSerial* port   = nullptr;
    int rx_pin             = -1;
    int tx_pin             = -1;
    uint32_t baud          = 256000;
    uint32_t serial_config = SERIAL_8N1;
    size_t rx_buffer_bytes = 2048;
    size_t max_bytes_per_poll = 512;
    uint32_t stale_after_ms   = 500;
    // Network source (radar on the body display); network = false disables it.
    bool network              = true;
    uint16_t listen_port      = radarlink::kFramePort;
    uint16_t subscribe_port   = radarlink::kSubscribePort;
    const char* device_id     = "";
    uint8_t max_packets_per_poll = 8;
};

enum class RadarSource : uint8_t { None, Uart, Network };
const char* toString(RadarSource s);

struct RadarSnapshot {
    ld2450::Frame frame;
    int active                   = -1;  // provisional (nearest) target slot, -1 = none
    uint8_t count                = 0;
    ld2450::RadarStatus status   = ld2450::RadarStatus::NoData;
    uint32_t last_frame_age_ms   = UINT32_MAX;  // UINT32_MAX = never
    float frame_rate_hz          = 0.0f;
    ld2450::ParserStats stats;               // of the active source
    RadarSource source           = RadarSource::None;
};

class RadarTracker {
public:
    bool begin(const RadarSerialConfig& cfg);

    // Drain available bytes / datagrams into the parsers. Cheap; call every loop pass.
    void poll(uint32_t now_ms);
    // Update health, frame rate and target selection.
    void process(uint32_t now_ms);

    const RadarSnapshot& snapshot() const { return _snap; }
    // Network source: datagram accounting and who is sending.
    const radarlink::SeqTracker& link() const { return _seq; }
    IPAddress sender() const { return _sender; }

    // Pause reading (e.g. during OTA). On resume, stale bytes are discarded.
    void setPaused(bool paused);
    bool paused() const { return _paused; }

private:
    void pollUart(uint32_t now_ms);
    void pollNetwork(uint32_t now_ms);
    void onFrames(RadarSource from, size_t frames, uint32_t now_ms);

    RadarSerialConfig _cfg;
    ld2450::LD2450Parser _uart_parser;
    ld2450::LD2450Parser _net_parser;
    ld2450::FrameRateMeter _rate;
    ld2450::Frame _latest;
    RadarSnapshot _snap;
    RadarSource _source      = RadarSource::None;  // who delivered _latest
    uint32_t _last_frame_ms  = 0;
    uint32_t _last_uart_ms   = 0;
    bool _have_frame         = false;
    bool _have_uart          = false;
    bool _paused             = false;
    bool _uart_started       = false;

    WiFiUDP _udp;
    bool _udp_open               = false;
    uint32_t _last_subscribe_ms  = 0;
    radarlink::SeqTracker _seq;
    IPAddress _sender;
};
