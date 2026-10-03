// JitterBuffer: smooths the Pi's speech over Wi-Fi before the speaker.
//
// Samples arrive in bursts; the speaker takes exactly 20 ms at a time.
// Playback starts once `prefill` samples are buffered (or the utterance has
// ended and is shorter), then plays continuously; a gap (underrun) plays
// silence and is counted. When the utterance has ended and the buffer is
// drained, playback stops. Pure C++ (native tests); one producer and one
// consumer, guarded by the caller's lock.
#pragma once

#include <cstddef>
#include <cstdint>

namespace audio {

class JitterBuffer {
public:
    // `storage` holds `capacity` samples (the caller owns it, e.g. in PSRAM).
    JitterBuffer(int16_t* storage, size_t capacity, size_t prefill);

    // Append samples; false (nothing appended) if they do not fit: the Pi
    // paces its sending, so a full buffer means it ran too far ahead.
    bool push(const int16_t* s, size_t n);
    // The utterance has no more samples: play out what is buffered, then stop.
    void markEnd() { _ended = true; }
    // Stop now and drop everything.
    void clear();

    // Fill `out` with exactly n samples (silence when not playing or on an
    // underrun). Returns true while the speaker should be on.
    bool pop(int16_t* out, size_t n);

    bool playing() const { return _playing; }
    size_t buffered() const { return _count; }
    uint32_t underruns() const { return _underruns; }
    uint32_t overruns() const { return _overruns; }

private:
    int16_t* _buf;
    size_t _cap;
    size_t _prefill;
    size_t _head = 0, _count = 0;
    bool _playing = false, _ended = false;
    uint32_t _underruns = 0, _overruns = 0;
};

}  // namespace audio
