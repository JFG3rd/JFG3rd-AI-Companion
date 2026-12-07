// The audio link's binary frames (ws://<pi>:8765/audio), shared format with
// the Pi (companion/audio/frames.py). Little endian:
//   0 'A'  1 'U'  2 version (1)  3 kind  4-5 sequence  6-7 payload bytes  8.. payload
// PCM is 16 kHz mono 16-bit, 20 ms (320 samples, 640 bytes) per frame.
#pragma once

#include <cstddef>
#include <cstdint>

namespace audio {

constexpr uint32_t kSampleRate     = 16000;
constexpr size_t kFrameSamples     = 320;   // 20 ms
constexpr size_t kHeaderBytes      = 8;
constexpr size_t kMaxPayload       = 2048;
constexpr uint8_t kVersion         = 1;

enum class Kind : uint8_t {
    Hello        = 1,  // body -> Pi: payload = device id (ASCII)
    SpeakerPcm   = 2,  // Pi -> body: PCM to play
    MicPcm       = 3,  // body -> Pi: captured PCM
    SpeakerEnd   = 4,  // Pi -> body: no more PCM for this utterance; play out what is buffered
    SpeakerStop  = 5,  // Pi -> body: stop now, drop what is buffered
    CaptureStart = 6,  // Pi -> body: start sending the mic (only if privacy is off)
    CaptureStop  = 7,  // Pi -> body: stop sending the mic
    Volume       = 8,  // Pi -> body: payload 1 byte, speaker volume 0..100 (saved on the body)
    MicRef       = 9,  // body -> Pi: 20 ms interleaved: mic, ref (the echo test), or levels (the trace)
    RefTest      = 10, // Pi -> body: 1 byte: 1 = MicRef (mic, ref), 2 = trace (raw/clean/ref levels while speaking), 0 = stop
    BargeIn      = 11, // body -> Pi: no payload; someone talks over the robot (cleaned MicPcm follows)
    BargeMode    = 12, // Pi -> body: payload 2 bytes, on (1/0) and the margin in dB
    Mute         = 13, // Pi -> body: payload 1 byte, the speaker mute on (1) / off (0) (saved on the body)
    VolumeMax    = 14, // Pi -> body: payload 1 byte, the codec's volume at 100 % (20..100, saved; 2026-12-07)
};
constexpr Kind kLastKind = Kind::VolumeMax;

struct Header {
    Kind kind        = Kind::Hello;
    uint16_t seq     = 0;
    uint16_t length  = 0;  // payload bytes
};

// Write a header into buf (>= kHeaderBytes). Returns kHeaderBytes.
size_t encodeHeader(uint8_t* buf, const Header& h);
// Parse a received frame; false if it is not a valid audio frame (wrong
// magic/version, unknown kind, length beyond the data or kMaxPayload, odd PCM).
bool decodeHeader(const uint8_t* data, size_t len, Header& out);

}  // namespace audio
