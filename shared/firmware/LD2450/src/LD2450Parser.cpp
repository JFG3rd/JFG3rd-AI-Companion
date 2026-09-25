#include "LD2450Parser.h"

#include <cstring>

namespace ld2450 {

uint8_t Frame::count() const
{
    uint8_t n = 0;
    for (const auto& t : targets) {
        if (t.valid) {
            ++n;
        }
    }
    return n;
}

int16_t decodeSignMagnitude(uint16_t raw)
{
    const int16_t magnitude = static_cast<int16_t>(raw & 0x7FFF);
    return (raw & 0x8000) ? magnitude : static_cast<int16_t>(-magnitude);
}

bool LD2450Parser::push(uint8_t b)
{
    ++_stats.bytes_received;
    return step(b);
}

size_t LD2450Parser::feed(const uint8_t* data, size_t len)
{
    size_t frames = 0;
    for (size_t i = 0; i < len; ++i) {
        if (push(data[i])) {
            ++frames;
        }
    }
    return frames;
}

void LD2450Parser::reset()
{
    _len     = 0;
    _hunting = false;
    _last    = Frame{};
    _stats   = ParserStats{};
}

void LD2450Parser::onHuntingByte()
{
    // Count a resync once per loss of sync, not once per discarded byte.
    if (!_hunting) {
        _hunting = true;
        ++_stats.resync_count;
    }
}

bool LD2450Parser::step(uint8_t b)
{
    // Header phase: match AA FF 03 00 byte by byte.
    if (_len < kHeaderSize) {
        if (b == kHeader[_len]) {
            _buf[_len++] = b;
            if (_len == kHeaderSize) {
                _hunting = false;
            }
            return false;
        }
        onHuntingByte();
        _len = 0;
        // The unexpected byte may itself start a new header.
        if (b == kHeader[0]) {
            _buf[_len++] = b;
        }
        return false;
    }

    _buf[_len++] = b;
    if (_len < kFrameSize) {
        return false;
    }

    // Full frame buffered: validate the footer.
    if (_buf[kFrameSize - 2] == kFooter[0] && _buf[kFrameSize - 1] == kFooter[1]) {
        decodeInto(_last);
        std::memcpy(_last_raw, _buf, kFrameSize);
        ++_stats.valid_frames;
        _len = 0;
        return true;
    }

    ++_stats.invalid_frames;
    onHuntingByte();
    rescanAfterFailure();
    return false;
}

void LD2450Parser::rescanAfterFailure()
{
    // A truncated frame followed by a good one leaves the good frame's header
    // somewhere inside our buffer. Re-run the buffered bytes (minus the first)
    // through the header matcher so we do not throw that frame away.
    // At most kFrameSize-1 bytes are replayed, so this can never reach the
    // footer check again and cannot recurse.
    uint8_t replay[kFrameSize - 1];
    std::memcpy(replay, _buf + 1, sizeof(replay));
    _len = 0;
    for (uint8_t r : replay) {
        step(r);
    }
}

void LD2450Parser::decodeInto(Frame& out) const
{
    for (size_t i = 0; i < kMaxTargets; ++i) {
        const uint8_t* p = _buf + kHeaderSize + i * kTargetSize;
        const uint16_t rx   = static_cast<uint16_t>(p[0] | (p[1] << 8));
        const uint16_t ry   = static_cast<uint16_t>(p[2] | (p[3] << 8));
        const uint16_t rs   = static_cast<uint16_t>(p[4] | (p[5] << 8));
        const uint16_t rres = static_cast<uint16_t>(p[6] | (p[7] << 8));

        Target& t = out.targets[i];
        t.valid   = (rx | ry | rs | rres) != 0;
        if (!t.valid) {
            t = Target{};
            continue;
        }
        t.x_mm          = decodeSignMagnitude(rx);
        t.y_mm          = decodeSignMagnitude(ry);
        t.speed_cm_s    = decodeSignMagnitude(rs);
        t.resolution_mm = rres;
    }
}

}  // namespace ld2450
