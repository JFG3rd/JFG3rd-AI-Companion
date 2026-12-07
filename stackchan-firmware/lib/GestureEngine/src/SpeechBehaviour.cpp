#include "SpeechBehaviour.h"

namespace gestures {

uint32_t SpeechBehaviour::next()
{
    // xorshift32: small, deterministic with a seed (the tests).
    _rng ^= _rng << 13;
    _rng ^= _rng >> 17;
    _rng ^= _rng << 5;
    return _rng;
}

void SpeechBehaviour::start(uint32_t now_ms)
{
    if (!speaking(now_ms)) _first = true;  // a new turn (a repeated start keeps the first phrase's state)
    _speaking = true;
    _last_ms  = now_ms;
}

SpeechBehaviour::Action SpeechBehaviour::phrase(uint32_t now_ms)
{
    Action a;
    if (!_speaking) start(now_ms);
    _last_ms = now_ms;
    if (_first) {
        _first = false;
        if (next() % 100 < kLookAwayPercent) {
            a.look_away = true;
            _beat_ms    = now_ms;  // counts as a beat for the gap
            _beat_yet   = true;
            a.blink     = next() % 100 < kBlinkPercent;
            return a;
        }
    }
    const bool gap_ok = !_beat_yet || now_ms - _beat_ms >= kMinBeatGapMs;
    if (gap_ok && next() % 100 < kBeatPercent) {
        a.beat    = true;
        _beat_ms  = now_ms;
        _beat_yet = true;
    }
    a.blink = next() % 100 < kBlinkPercent;
    return a;
}

void SpeechBehaviour::stop(uint32_t now_ms)
{
    _speaking = false;
    _last_ms  = now_ms;
}

bool SpeechBehaviour::speaking(uint32_t now_ms) const
{
    return _speaking && now_ms - _last_ms < kTimeoutMs;
}

size_t SpeechBehaviour::beatFrames(Keyframe* out, size_t cap)
{
    if (out == nullptr || cap < 2) return 0;
    const float size = 2.5f + static_cast<float>(next() % 15) / 10.0f;  // 2.5..3.9 degrees
    if (next() % 2 == 0) {
        // A slight dip, as when a phrase ends.
        out[0] = {{0.0f, -size}, 0.35f, 180, 0.0f};
    } else {
        // A slight turn to one side, as when the next thought starts.
        const float side = next() % 2 == 0 ? size : -size;
        out[0] = {{side, 0.0f}, 0.3f, 260, 0.0f};
    }
    out[1] = {{0.0f, 0.0f}, 0.3f, 120, 0.0f};  // back
    return 2;
}

}  // namespace gestures
