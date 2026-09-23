// Pi <-> StackChan WebSocket protocol, version 1. See /PROTOCOL.md.
//
// Pure C++ + ArduinoJson so it builds for both the CoreS3 and the native test
// environment. Compatibility rules implemented here:
//   * unknown fields are ignored;
//   * unknown message types parse successfully as InType::Unknown (never an error);
//   * types reserved for later milestones parse as InType::Reserved.
#pragma once

#include <cstddef>
#include <cstdint>

namespace proto {

constexpr int kVersion        = 1;
constexpr int kMinVersion     = 1;  // oldest protocol this firmware can speak
constexpr int kMaxVersion     = 1;  // newest protocol this firmware can speak
constexpr size_t kMaxMessage  = 1024;
constexpr size_t kRequestIdLen = 40;
constexpr size_t kTypeNameLen  = 24;

// ---------------------------------------------------------------- inbound (Pi -> StackChan)

enum class InType : uint8_t {
    Unknown,
    Reserved,  // defined for a later milestone (emotion, gesture, speech, mouth, audio_*)
    HelloAck,
    Ping,
    Pong,
    Look,
    Head,
    Auto,
    SelfTest,
    GetDiag,
};

enum class ParseResult : uint8_t {
    Ok,
    Malformed,    // not JSON / not an object
    MissingType,  // object without a string "type"
};

struct Inbound {
    InType type = InType::Unknown;
    bool valid  = true;  // false when a known type lacks required fields
    char type_name[kTypeNameLen]   = "";
    char request_id[kRequestIdLen] = "";  // empty when absent
    int v          = 0;
    uint32_t seq   = 0;
    uint32_t t_ms  = 0;

    // hello_ack
    bool accepted = false;
    int proto     = 0;
    // pong
    uint32_t echo_t_ms = 0;
    // look: normalized gaze target, x -1 left .. +1 right, y -1 down .. +1 up
    float x = 0.0f;
    float y = 0.0f;
    // head: explicit pose in degrees; speed 0..1
    float yaw_deg   = 0.0f;
    float pitch_deg = 0.0f;
    float speed     = 0.5f;

    bool hasRequestId() const { return request_id[0] != '\0'; }
};

ParseResult parse(const char* json, size_t len, Inbound& out);
const char* toString(InType t);

// ---------------------------------------------------------------- outbound (StackChan -> Pi)
// All encoders return the number of bytes written (excluding NUL), or 0 if
// the buffer was too small.

struct HelloInfo {
    const char* device_id        = "";
    const char* firmware         = "";
    const char* const* caps      = nullptr;
    size_t caps_count            = 0;
};

struct TargetReport {
    bool valid             = false;
    int16_t x_mm           = 0;
    int16_t y_mm           = 0;
    int16_t speed_cm_s     = 0;
    uint16_t resolution_mm = 0;
};

struct PresenceReport {
    uint8_t count       = 0;
    int8_t active       = -1;  // slot index or -1
    bool provisional    = true;  // M1: nearest-target placeholder selection
    TargetReport targets[3];
};

struct RadarDiagReport {
    const char* status             = "NO_DATA";
    uint32_t bytes_received        = 0;
    uint32_t valid_frames          = 0;
    uint32_t invalid_frames        = 0;
    uint32_t resync_count          = 0;
    uint32_t last_frame_age_ms     = 0;  // UINT32_MAX when no frame yet
    float frame_rate_hz            = 0.0f;
    uint8_t detected_target_count  = 0;
};

struct LinkDiagReport {
    uint32_t ws_connects  = 0;
    int32_t rtt_ms        = -1;  // -1 = not measured yet
    uint32_t tx_dropped   = 0;
    uint32_t rx_dropped   = 0;
};

struct StateReport {
    const char* owner      = "AUTO_TRACK";
    bool tracking          = false;
    bool speaking          = false;
    bool selftest_active   = false;
    bool ota_active        = false;
    float head_yaw_deg     = 0.0f;
    float head_pitch_deg   = 0.0f;
    bool torque_enabled    = false;
    int32_t wifi_rssi      = 0;
    uint32_t uptime_ms     = 0;
    uint32_t free_heap     = 0;
};

size_t encodeHello(char* buf, size_t cap, const HelloInfo& info, uint32_t seq, uint32_t t_ms);
size_t encodePresence(char* buf, size_t cap, const PresenceReport& p, uint32_t seq, uint32_t t_ms);
size_t encodeState(char* buf, size_t cap, const StateReport& s, uint32_t seq, uint32_t t_ms);
size_t encodeDiag(char* buf, size_t cap, const RadarDiagReport& radar, const LinkDiagReport& link,
                  const char* request_id, uint32_t seq, uint32_t t_ms);
size_t encodePing(char* buf, size_t cap, const char* request_id, uint32_t seq, uint32_t t_ms);
size_t encodePong(char* buf, size_t cap, const char* request_id, uint32_t echo_t_ms, uint32_t seq, uint32_t t_ms);
size_t encodeAck(char* buf, size_t cap, const char* request_id, const char* for_type, bool ok, const char* error,
                 uint32_t seq, uint32_t t_ms);

}  // namespace proto
