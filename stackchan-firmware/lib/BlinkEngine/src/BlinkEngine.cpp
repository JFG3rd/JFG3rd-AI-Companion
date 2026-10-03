#include "BlinkEngine.h"

namespace face {

namespace {
constexpr uint32_t kNormalMs      = 140;   // a normal blink, close + open
constexpr uint32_t kSleepyMs      = 420;   // slow, heavy blink
constexpr uint32_t kDoubleGapMs   = 90;    // pause between the two halves of a double blink
constexpr uint32_t kDoublePercent = 20;
constexpr uint32_t kLagPercent    = 15;    // one eye trails the other
constexpr uint32_t kWinkPercent   = 4;     // of the blinks while winks are allowed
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
    const uint32_t base = _sleepy ? 1200 + next() % 1800 : 2000 + next() % 4000;
    _next_ms            = now_ms + static_cast<uint32_t>(static_cast<float>(base) / _rate);
}

void BlinkEngine::start(uint32_t now_ms)
{
    _blinking = true;
    _start_ms = now_ms;
    _dur_ms   = _sleepy ? kSleepyMs : kNormalMs;
    ++_blinks;
    // Each blink: together, one eye trailing, or (rarely, when allowed) a wink.
    _wink_eye = -1;
    _lag_ms   = 0;
    if (_winks && !_sleepy && percent() < kWinkPercent) {
        _wink_eye = static_cast<int8_t>((next() >> 16) & 1u);
        _dur_ms   = kNormalMs * 2;  // a wink is deliberate: slower
    } else if (!_sleepy && percent() < kLagPercent) {
        _lag_ms  = 30 + (next() >> 8) % 31;
        _lag_eye = static_cast<int8_t>((next() >> 16) & 1u);
    }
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
        _double_next = !_sleepy && percent() < kDoublePercent;
    }
    if (!_blinking) {
        _left = _right = 0.0f;
        return;
    }
    const uint32_t t = now_ms - _start_ms;
    if (t >= _dur_ms + _lag_ms) {
        _blinking = false;
        _left = _right = 0.0f;
        if (_double_next) {
            _double_next = false;
            _next_ms     = now_ms + kDoubleGapMs;  // the second half of a double blink
        } else {
            schedule(now_ms);
        }
        return;
    }
    const float lead  = closureAt(t);
    const float trail = t >= _lag_ms ? closureAt(t - _lag_ms) : 0.0f;
    _left  = _lag_eye == 0 ? trail : lead;
    _right = _lag_eye == 0 ? lead : trail;
    if (_wink_eye == 0) _right = 0.0f;
    if (_wink_eye == 1) _left = 0.0f;
}

// 0..99 from the generator's high bits: xorshift's low bits are correlated
// from one call to the next, which skewed rare events (winks came out at 10 %, not 4 %).
uint32_t BlinkEngine::percent()
{
    return (next() >> 8) % 100;
}

float BlinkEngine::closureAt(uint32_t t) const
{
    if (t >= _dur_ms) return 0.0f;
    // Close in the first 40 %, open in the rest: blinks shut fast and open slower.
    const float p = static_cast<float>(t) / static_cast<float>(_dur_ms);
    return p < 0.4f ? p / 0.4f : 1.0f - (p - 0.4f) / 0.6f;
}

}  // namespace face
