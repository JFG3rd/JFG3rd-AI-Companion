// RadarLink: the LD2450 radar hangs off the body display (ESP32-P4); the
// StackChan head, which runs the reflex loop, receives its frames over UDP.
// See /PROTOCOL.md ("Device-to-device: radar link").
//
//   head -> body  (broadcast, every kSubscribeIntervalMs)   "LDSB" | port u16 LE | id_len u8 | id
//   body -> head  (unicast, one per radar frame, ~10 Hz)    "LD24" | seq u32 LE  | 30-byte LD2450 frame
//
// The frame is forwarded exactly as the radar sent it, so the head feeds it to
// the same LD2450 parser it used when the radar was on its own UART. The Pi is
// never in this path. Pure C++ for the native tests.
#pragma once

#include <cstddef>
#include <cstdint>

namespace radarlink {

constexpr uint16_t kSubscribePort       = 8766;  // the body listens here
constexpr uint16_t kFramePort           = 8767;  // the head listens here (sent in the subscribe)
constexpr uint32_t kSubscribeIntervalMs = 2000;
constexpr uint32_t kSubscriptionTtlMs   = 6000;  // three missed subscribes: stop sending
constexpr size_t kFrameBytes            = 30;    // = ld2450::kFrameSize
constexpr size_t kFrameDatagramSize     = 4 + 4 + kFrameBytes;
constexpr size_t kIdMax                 = 23;
constexpr size_t kSubscribeMaxSize      = 4 + 2 + 1 + kIdMax;

// Returns the bytes written, or 0 if `cap` is too small.
size_t encodeFrame(uint8_t* out, size_t cap, uint32_t seq, const uint8_t* frame);
// Checks the tag, the size and the LD2450 header/footer; `frame` points into `in`.
bool decodeFrame(const uint8_t* in, size_t len, uint32_t& seq, const uint8_t*& frame);

// device_id is truncated to kIdMax bytes.
size_t encodeSubscribe(uint8_t* out, size_t cap, uint16_t port, const char* device_id);
// `id` receives the NUL-terminated device id (truncated to id_cap - 1).
bool decodeSubscribe(const uint8_t* in, size_t len, uint16_t& port, char* id, size_t id_cap);

// Counts received, lost and late datagrams from their sequence numbers.
class SeqTracker {
public:
    void onPacket(uint32_t seq);
    uint32_t received() const { return _received; }
    uint32_t lost() const { return _lost; }
    uint32_t late() const { return _late; }       // arrived after a newer one (dropped by the caller)
    uint32_t restarts() const { return _restarts; }
    // True when the last packet was older than one already seen: ignore it.
    bool lastWasLate() const { return _last_late; }

private:
    bool _started      = false;
    uint32_t _next     = 0;
    uint32_t _received = 0;
    uint32_t _lost     = 0;
    uint32_t _late     = 0;
    uint32_t _restarts = 0;
    bool _last_late    = false;
};

// The body's view of who wants radar frames: the last subscriber, for
// kSubscriptionTtlMs after its last subscribe. One head per body.
class Subscription {
public:
    void onSubscribe(uint32_t ip, uint16_t port, const char* device_id, uint32_t now_ms);
    bool active(uint32_t now_ms) const;
    uint32_t ip() const { return _ip; }  // network byte order, as received
    uint16_t port() const { return _port; }
    const char* deviceId() const { return _id; }

private:
    bool _have      = false;
    uint32_t _ip    = 0;
    uint16_t _port  = 0;
    uint32_t _seen_ms = 0;
    char _id[kIdMax + 1] = "";
};

}  // namespace radarlink
