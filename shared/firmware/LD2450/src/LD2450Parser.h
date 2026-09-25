// LD2450Parser: platform-independent byte-stream decoder for the HLK-LD2450
// 24 GHz radar "basic target information" report.
//
// Deliberately free of Arduino / HardwareSerial / FreeRTOS / Wi-Fi so it can be
// unit tested on the host (`pio test -e native`). RadarTracker owns the serial
// port and feeds bytes in here.
//
// Frame layout (30 bytes, little endian):
//   AA FF 03 00 | target0 (8) | target1 (8) | target2 (8) | 55 CC
// Each target:
//   x (int16, mm) | y (int16, mm) | speed (int16, cm/s) | resolution (uint16, mm)
// x / y / speed use sign-magnitude: bit15 set = positive, clear = negative,
// magnitude in bits 0..14. An all-zero target slot means "no target".
#pragma once

#include <cstddef>
#include <cstdint>

namespace ld2450 {

constexpr size_t kMaxTargets   = 3;
constexpr size_t kFrameSize    = 30;
constexpr size_t kHeaderSize   = 4;
constexpr size_t kTargetSize   = 8;
constexpr uint8_t kHeader[kHeaderSize] = {0xAA, 0xFF, 0x03, 0x00};
constexpr uint8_t kFooter[2]           = {0x55, 0xCC};

struct Target {
    bool valid            = false;
    int16_t x_mm          = 0;  // lateral, sensor frame (sign convention: see HARDWARE.md)
    int16_t y_mm          = 0;  // forward distance from sensor
    int16_t speed_cm_s    = 0;  // radial speed, sign per datasheet
    uint16_t resolution_mm = 0;  // distance resolution reported by the sensor
};

struct Frame {
    Target targets[kMaxTargets];
    uint8_t count() const;
};

struct ParserStats {
    uint32_t bytes_received = 0;  // every byte pushed into the parser
    uint32_t valid_frames   = 0;  // frames with correct header + footer
    uint32_t invalid_frames = 0;  // header matched but footer did not
    uint32_t resync_count   = 0;  // times the parser lost sync and had to hunt for a header
};

// Decode one sign-magnitude int16 field as used by the LD2450.
int16_t decodeSignMagnitude(uint16_t raw);

class LD2450Parser {
public:
    // Push one byte. Returns true when this byte completed a valid frame;
    // the frame is then available via lastFrame().
    bool push(uint8_t b);

    // Push a buffer. Returns the number of valid frames completed.
    // lastFrame() holds the most recent one.
    size_t feed(const uint8_t* data, size_t len);

    const Frame& lastFrame() const { return _last; }
    // The 30 bytes of the last valid frame, exactly as received (header and
    // footer included). The body display forwards these to the head.
    const uint8_t* lastRawFrame() const { return _last_raw; }
    const ParserStats& stats() const { return _stats; }
    void reset();

private:
    bool step(uint8_t b);
    void decodeInto(Frame& out) const;
    void onHuntingByte();
    void rescanAfterFailure();

    uint8_t _buf[kFrameSize] = {};
    size_t _len    = 0;
    bool _hunting  = false;  // true while discarding bytes looking for a header
    Frame _last;
    uint8_t _last_raw[kFrameSize] = {};
    ParserStats _stats;
};

}  // namespace ld2450
