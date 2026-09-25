#include "RadarLink.h"

#include <cstring>

namespace radarlink {

namespace {

constexpr uint8_t kFrameTag[4]     = {'L', 'D', '2', '4'};
constexpr uint8_t kSubscribeTag[4] = {'L', 'D', 'S', 'B'};
// LD2450 frame header and footer (duplicated from LD2450Parser.h to keep this
// library free of the parser; the head's parser checks them again anyway).
constexpr uint8_t kLdHeader[4] = {0xAA, 0xFF, 0x03, 0x00};
constexpr uint8_t kLdFooter[2] = {0x55, 0xCC};

// Reordering on a LAN is a few packets deep. Anything further behind means the
// body restarted and counts from 0 again: resync instead of dropping as late.
constexpr uint32_t kMaxReorder = 16;

}  // namespace

size_t encodeFrame(uint8_t* out, size_t cap, uint32_t seq, const uint8_t* frame)
{
    if (!out || !frame || cap < kFrameDatagramSize) {
        return 0;
    }
    std::memcpy(out, kFrameTag, 4);
    out[4] = static_cast<uint8_t>(seq);
    out[5] = static_cast<uint8_t>(seq >> 8);
    out[6] = static_cast<uint8_t>(seq >> 16);
    out[7] = static_cast<uint8_t>(seq >> 24);
    std::memcpy(out + 8, frame, kFrameBytes);
    return kFrameDatagramSize;
}

bool decodeFrame(const uint8_t* in, size_t len, uint32_t& seq, const uint8_t*& frame)
{
    if (!in || len != kFrameDatagramSize || std::memcmp(in, kFrameTag, 4) != 0) {
        return false;
    }
    const uint8_t* f = in + 8;
    if (std::memcmp(f, kLdHeader, 4) != 0 || f[kFrameBytes - 2] != kLdFooter[0] ||
        f[kFrameBytes - 1] != kLdFooter[1]) {
        return false;
    }
    seq = static_cast<uint32_t>(in[4]) | (static_cast<uint32_t>(in[5]) << 8) |
          (static_cast<uint32_t>(in[6]) << 16) | (static_cast<uint32_t>(in[7]) << 24);
    frame = f;
    return true;
}

size_t encodeSubscribe(uint8_t* out, size_t cap, uint16_t port, const char* device_id)
{
    size_t id_len = device_id ? std::strlen(device_id) : 0;
    if (id_len > kIdMax) {
        id_len = kIdMax;
    }
    const size_t n = 4 + 2 + 1 + id_len;
    if (!out || cap < n) {
        return 0;
    }
    std::memcpy(out, kSubscribeTag, 4);
    out[4] = static_cast<uint8_t>(port);
    out[5] = static_cast<uint8_t>(port >> 8);
    out[6] = static_cast<uint8_t>(id_len);
    if (id_len) {
        std::memcpy(out + 7, device_id, id_len);
    }
    return n;
}

bool decodeSubscribe(const uint8_t* in, size_t len, uint16_t& port, char* id, size_t id_cap)
{
    if (!in || len < 7 || len > kSubscribeMaxSize || std::memcmp(in, kSubscribeTag, 4) != 0) {
        return false;
    }
    const size_t id_len = in[6];
    if (id_len > kIdMax || len != 7 + id_len) {
        return false;
    }
    port = static_cast<uint16_t>(in[4] | (in[5] << 8));
    if (port == 0) {
        return false;
    }
    if (id && id_cap) {
        const size_t n = id_len < id_cap - 1 ? id_len : id_cap - 1;
        std::memcpy(id, in + 7, n);
        id[n] = '\0';
    }
    return true;
}

void SeqTracker::onPacket(uint32_t seq)
{
    _last_late = false;
    if (!_started) {
        _started = true;
    } else if (seq == _next) {
        // in order
    } else if (seq - _next < 0x80000000u) {
        _lost += seq - _next;  // skipped ahead: the gap was lost
    } else if (_next - seq > kMaxReorder) {
        ++_restarts;           // far behind: the body restarted and counts from 0 again
    } else {
        ++_late;               // slightly behind: an old packet overtaken by newer ones
        _last_late = true;
        return;
    }
    ++_received;
    _next = seq + 1;
}

void Subscription::onSubscribe(uint32_t ip, uint16_t port, const char* device_id, uint32_t now_ms)
{
    _have    = true;
    _ip      = ip;
    _port    = port;
    _seen_ms = now_ms;
    std::strncpy(_id, device_id ? device_id : "", kIdMax);
    _id[kIdMax] = '\0';
}

bool Subscription::active(uint32_t now_ms) const
{
    return _have && now_ms - _seen_ms < kSubscriptionTtlMs;
}

}  // namespace radarlink
