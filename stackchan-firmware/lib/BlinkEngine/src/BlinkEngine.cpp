#include "BlinkEngine.h"

namespace face {

namespace {
constexpr uint32_t kNormalMs      = 140;   // a normal blink, close + open
constexpr uint32_t kSleepyMs      = 420;   // slow, heavy blink
constexpr uint32_t kDoubleGapMs   = 90;    // pause between the two halves of a double blink
constexpr uint32_t kDoublePercent = 20;
}  // namespace

uint32_t BlinkEngine::next()
{
    _rng ^= _rng << 13;
    _rng ^= _rng >> 17;
    _rng ^= _rng << 5;
    return _rng;
}

void BlinkEngine::schedule(uint32_t now_ms)
{
    // Awake: every 2-6 s. Sleepy: every 1.2-3 s (and slower, see start()).
    _next_ms = now_ms + (_sleepy ? 1200 + next() % 1800 : 2000 + next() % 4000);
}

void BlinkEngine::start(uint32_t now_ms)
{
    _blinking = true;
    _start_ms = now_ms;
    _dur_ms   = _sleepy ? kSleepyMs : kNormalMs;
    ++_blinks;
}

void BlinkEngine::trigger(uint32_t now_ms)
{
    if (!_blinking) {
        start(now_ms);
    }
}

void BlinkEngine::update(uint32_t now_ms)
{
    if (!_started) {
        _started = true;
        schedule(now_ms);
    }
    if (!_blinking && static_cast<int32_t>(now_ms - _next_ms) >= 0) {
        start(now_ms);
        _double_next = !_sleepy && next() % 100 < kDoublePercent;
    }
    if (!_blinking) {
        _closure = 0.0f;
        return;
    }
    const uint32_t t = now_ms - _start_ms;
    if (t >= _dur_ms) {
        _blinking = false;
        _closure  = 0.0f;
        if (_double_next) {
            _double_next = false;
            _next_ms     = now_ms + kDoubleGapMs;  // the second half of a double blink
        } else {
            schedule(now_ms);
        }
        return;
    }
    // Close in the first 40 %, open in the rest: blinks shut fast and open slower.
    const float p  = static_cast<float>(t) / static_cast<float>(_dur_ms);
    _closure       = p < 0.4f ? p / 0.4f : 1.0f - (p - 0.4f) / 0.6f;
}

}  // namespace face
