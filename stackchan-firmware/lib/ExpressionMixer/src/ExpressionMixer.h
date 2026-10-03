// ExpressionMixer: emotion + gaze -> FaceParams, never switching abruptly.
//
// Milestone 3, basic version: each of the eight emotions is a target pose of
// the face; intensity blends it from neutral; every parameter eases toward its
// target with its own time constant (surprise opens the eyes fast, returning to
// neutral or getting sleepy is slow). The continuous valence/arousal model of
// the full M3 plan builds on this later without changing callers.
//
// The eyes' opening, pupils, brows and the gaze follow damped springs: they
// overshoot a little and settle, so a surprise "pops" (animation principles:
// anticipation, overshoot and settle). A strong change is anticipated by a
// short dip of the eyes.
//
// IdleGaze adds life: small glances away and back while nothing directs the
// eyes, constant tiny micro-saccades, and, during a long steady gaze, a brief
// look away and back. Its pace follows the mood.
#pragma once

#include <cstdint>

#include "FaceParams.h"

namespace face {

// A mood at full intensity (both eyes; asymmetric moods set them apart).
FaceParams moodTarget(Mood m);

class ExpressionMixer {
public:
    ExpressionMixer();

    // intensity is clamped to 0..1.
    void setMood(Mood m, float intensity);
    // Where the eyes look (-1..1 each), e.g. from the gaze controller. Moods
    // like "thinking" add their own offset on top.
    void setGaze(float x, float y);
    // Advance to now_ms (wrap-safe). The first call only starts the clock.
    void update(uint32_t now_ms);

    const FaceParams& params() const { return _cur; }
    Mood mood() const { return _mood; }
    float intensity() const { return _intensity; }

private:
    struct Spring {  // value + velocity: overshoots a little, then settles
        float v = 0.0f;
    };
    struct EyeSprings {
        Spring open, pupil, brow_raise;
    };
    EyeSprings _sl, _sr;
    Spring _sgx, _sgy;
    uint32_t _antic_until = 0;  // anticipation: the eyes dip before a big change
    FaceParams _target;
    FaceParams _cur;
    FaceParams _mood_pose;  // target without the external gaze
    float _gaze_x = 0.0f, _gaze_y = 0.0f;
    Mood _mood       = Mood::Neutral;
    float _intensity = 0.7f;
    uint32_t _last_ms = 0;
    bool _started     = false;
    bool _fast_open   = false;  // surprise: eyes open quickly
};

// Glances away and back while the eyes are otherwise idle. Deterministic for a
// given seed, so it is testable.
class IdleGaze {
public:
    explicit IdleGaze(uint32_t seed = 0x1234567u) : _rng(seed ? seed : 1u) {}
    // `active` = true: nothing steers the eyes, so they glance around (x/y,
    // -~0.3..0.3). false: someone steers them; glances stop, but a long steady
    // gaze gets a brief look away and back (in x/y as well). Micro-saccades
    // (tiny, every 0.3-1.2 s) are in x/y always.
    void update(uint32_t now_ms, bool active);
    float x() const { return _x + _mx; }
    float y() const { return _y + _my; }
    // How lively: 1 = normal, > 1 more often (excited), < 1 calmer (sleepy, thinking).
    void setPace(float pace) { _pace = pace < 0.2f ? 0.2f : (pace > 3.0f ? 3.0f : pace); }

private:
    uint32_t next();
    uint32_t wait(uint32_t lo, uint32_t span);  // lo + random(span), scaled by the pace
    uint32_t _rng;
    float _x = 0.0f, _y = 0.0f;    // glance or look-away
    float _mx = 0.0f, _my = 0.0f;  // micro-saccade
    float _pace       = 1.0f;
    uint32_t _next_ms = 0;
    uint32_t _micro_ms = 0;
    bool _away        = false;
    bool _started     = false;
    bool _active      = true;
};

}  // namespace face
