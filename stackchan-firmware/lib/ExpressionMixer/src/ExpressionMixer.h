// ExpressionMixer: emotion + gaze -> FaceParams, never switching abruptly.
//
// Milestone 3, basic version: each of the eight emotions is a target pose of
// the face; intensity blends it from neutral; every parameter eases toward its
// target with its own time constant (surprise opens the eyes fast, returning to
// neutral or getting sleepy is slow). The continuous valence/arousal model of
// the full M3 plan builds on this later without changing callers.
//
// IdleGaze adds life when nothing directs the eyes: small glances away and
// back at irregular intervals.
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
    // Returns the offset to add to the gaze (-~0.3..0.3). `active` = false
    // (someone is steering the gaze) returns 0 and restarts the idle timer.
    void update(uint32_t now_ms, bool active);
    float x() const { return _x; }
    float y() const { return _y; }

private:
    uint32_t next();
    uint32_t _rng;
    float _x = 0.0f, _y = 0.0f;
    uint32_t _next_ms = 0;
    bool _away        = false;
    bool _started     = false;
};

}  // namespace face
