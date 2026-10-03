// BlinkEngine: when the eyelids close, and how far.
//
// Blinks at irregular intervals (controlled randomness, deterministic per
// seed), sometimes a double blink, slower and more frequent when sleepy. Per
// eye: now and then one eye trails the other by 30-60 ms, and with `winks`
// allowed (happy, curious) an occasional blink is a wink. The rate follows the
// mood (setRate). closure() is 0 (open) .. 1 (shut), the most closed eye;
// left()/right() are the eyes' own, applied by FaceEngine on top of the
// expression's eye openness.
#pragma once

#include <cstdint>

namespace face {

class BlinkEngine {
public:
    explicit BlinkEngine(uint32_t seed = 0xB11E5u) : _rng(seed ? seed : 1u) {}

    void setSleepy(bool sleepy) { _sleepy = sleepy; }
    // Blinks per minute relative to normal: 1.5 excited, 0.6 thinking, 0.2 a surprised stare.
    void setRate(float rate) { _rate = rate < 0.1f ? 0.1f : (rate > 3.0f ? 3.0f : rate); }
    void setWinks(bool winks) { _winks = winks; }
    // Blink right now (e.g. on a new emotion, which looks natural).
    void trigger(uint32_t now_ms);
    void update(uint32_t now_ms);

    float closure() const { return _left > _right ? _left : _right; }
    float left() const { return _left; }    // the screen's left eye (the robot's right)
    float right() const { return _right; }
    uint32_t blinks() const { return _blinks; }  // started so far

private:
    uint32_t next();
    uint32_t percent();
    void schedule(uint32_t now_ms);
    void start(uint32_t now_ms);

    uint32_t _rng;
    float closureAt(uint32_t t) const;  // the blink's shape at t ms into it
    bool _sleepy        = false;
    float _rate         = 1.0f;
    bool _winks         = false;
    uint32_t _lag_ms    = 0;     // one eye trails by this much (0 = together)
    int8_t _lag_eye     = 0;     // 0 left, 1 right
    int8_t _wink_eye    = -1;    // -1 = a normal blink; else only this eye closes
    float _left = 0.0f, _right = 0.0f;
    bool _started       = false;
    bool _blinking      = false;
    bool _double_next   = false;
    uint32_t _next_ms   = 0;
    uint32_t _start_ms  = 0;
    uint32_t _dur_ms    = 150;
    uint32_t _blinks    = 0;

};

}  // namespace face
