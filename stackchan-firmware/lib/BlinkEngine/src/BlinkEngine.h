// BlinkEngine: when the eyelids close, and how far.
//
// Milestone 3, basic version: blinks at irregular intervals (controlled
// randomness, deterministic per seed), sometimes a double blink, and slower,
// more frequent blinks when sleepy. closure() is 0 (open) .. 1 (shut) and is
// applied by FaceEngine on top of the expression's own eye openness.
#pragma once

#include <cstdint>

namespace face {

class BlinkEngine {
public:
    explicit BlinkEngine(uint32_t seed = 0xB11E5u) : _rng(seed ? seed : 1u) {}

    void setSleepy(bool sleepy) { _sleepy = sleepy; }
    // Blink right now (e.g. on a new emotion, which looks natural).
    void trigger(uint32_t now_ms);
    void update(uint32_t now_ms);

    float closure() const { return _closure; }
    uint32_t blinks() const { return _blinks; }  // started so far

private:
    uint32_t next();
    void schedule(uint32_t now_ms);
    void start(uint32_t now_ms);

    uint32_t _rng;
    bool _sleepy        = false;
    bool _started       = false;
    bool _blinking      = false;
    bool _double_next   = false;
    uint32_t _next_ms   = 0;
    uint32_t _start_ms  = 0;
    uint32_t _dur_ms    = 150;
    uint32_t _blinks    = 0;
    float _closure      = 0.0f;
};

}  // namespace face
