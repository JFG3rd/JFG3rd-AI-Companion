#include "ExpressionMixer.h"

#include <cmath>

namespace face {

namespace {

constexpr float kMaxStepS   = 0.1f;   // a stalled frame never makes the face jump
constexpr float kTauS       = 0.20f;  // most parameters
constexpr float kTauFastS   = 0.06f;  // surprise opening, gaze saccades
constexpr float kTauSlowS   = 0.80f;  // getting sleepy

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float lerp(float a, float b, float t) { return a + (b - a) * t; }
float ease(float cur, float target, float dt, float tau) { return cur + (target - cur) * (1.0f - std::exp(-dt / tau)); }

EyeParams blendEye(const EyeParams& a, const EyeParams& b, float t)
{
    return {lerp(a.open, b.open, t),         lerp(a.lid_tilt, b.lid_tilt, t),
            lerp(a.squint, b.squint, t),     lerp(a.pupil, b.pupil, t),
            lerp(a.brow_raise, b.brow_raise, t), lerp(a.brow_tilt, b.brow_tilt, t)};
}

FaceParams blend(const FaceParams& a, const FaceParams& b, float t)
{
    FaceParams f;
    f.left        = blendEye(a.left, b.left, t);
    f.right       = blendEye(a.right, b.right, t);
    f.gaze_x      = lerp(a.gaze_x, b.gaze_x, t);
    f.gaze_y      = lerp(a.gaze_y, b.gaze_y, t);
    f.mouth_smile = lerp(a.mouth_smile, b.mouth_smile, t);
    f.mouth_open  = lerp(a.mouth_open, b.mouth_open, t);
    f.mouth_width = lerp(a.mouth_width, b.mouth_width, t);
    return f;
}

void easeEye(EyeParams& cur, const EyeParams& target, float dt, float open_tau)
{
    cur.open     = ease(cur.open, target.open, dt, open_tau);
    cur.lid_tilt = ease(cur.lid_tilt, target.lid_tilt, dt, kTauS);
    cur.squint   = ease(cur.squint, target.squint, dt, kTauS);
    cur.pupil    = ease(cur.pupil, target.pupil, dt, kTauS);
    // Brows move with the eyes' opening speed: a surprise raises them at once.
    cur.brow_raise = ease(cur.brow_raise, target.brow_raise, dt, open_tau);
    cur.brow_tilt  = ease(cur.brow_tilt, target.brow_tilt, dt, kTauS);
}

FaceParams both(EyeParams eye, float smile, float open, float width, float gx = 0.0f, float gy = 0.0f)
{
    FaceParams f;
    f.left = f.right = eye;
    f.mouth_smile    = smile;
    f.mouth_open     = open;
    f.mouth_width    = width;
    f.gaze_x         = gx;
    f.gaze_y         = gy;
    return f;
}

}  // namespace

FaceParams moodTarget(Mood m)
{
    //   eye: open  lid_tilt squint pupil  brow_raise brow_tilt      mouth: smile open width   gaze x/y
    switch (m) {
        case Mood::Happy:     return both({0.95f, 0.0f, 0.55f, 1.05f, 0.25f, 0.0f}, 0.85f, 0.15f, 1.10f);
        case Mood::Sad:       return both({0.75f, -0.7f, 0.0f, 0.95f, 0.15f, -0.8f}, -0.65f, 0.0f, 0.85f, 0.0f, -0.35f);
        case Mood::Surprised: return both({1.30f, 0.0f, 0.0f, 0.70f, 1.0f, 0.0f}, 0.0f, 0.75f, 0.70f);
        case Mood::Curious: {
            FaceParams f = both({1.05f, 0.0f, 0.0f, 1.25f, 0.2f, 0.0f}, 0.2f, 0.05f, 0.80f, 0.15f, 0.1f);
            f.left.open        = 1.15f;  // one eye wider, its brow up: a questioning look
            f.left.brow_raise  = 0.75f;
            f.right.open       = 0.85f;
            f.right.lid_tilt   = 0.3f;
            f.right.brow_raise = -0.1f;
            f.right.brow_tilt  = 0.3f;
            return f;
        }
        case Mood::Thinking: {
            FaceParams f = both({0.85f, 0.2f, 0.1f, 1.0f, 0.1f, 0.3f}, -0.1f, 0.0f, 0.55f, -0.45f, 0.45f);
            f.right.brow_raise = 0.45f;  // the brow on the side the eyes look to goes up
            f.right.brow_tilt  = -0.2f;
            return f;
        }
        case Mood::Sleepy:    return both({0.30f, -0.25f, 0.0f, 0.90f, -0.3f, -0.2f}, 0.0f, 0.0f, 0.70f, 0.0f, -0.2f);
        case Mood::Excited:   return both({1.15f, 0.0f, 0.35f, 1.30f, 0.6f, 0.0f}, 1.0f, 0.55f, 1.20f);
        case Mood::Angry:     return both({0.80f, 0.85f, 0.15f, 0.80f, -0.35f, 1.0f}, -0.55f, 0.08f, 0.80f);
        case Mood::Neutral:
        default:              return both({1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f}, 0.1f, 0.0f, 1.0f);
    }
}

ExpressionMixer::ExpressionMixer()
{
    setMood(Mood::Neutral, 0.7f);
    _cur = _target;  // start at rest, not easing in from zero
}

void ExpressionMixer::setMood(Mood m, float intensity)
{
    if (std::isnan(intensity)) {
        intensity = 0.7f;
    }
    _mood      = m;
    _intensity = clampf(intensity, 0.0f, 1.0f);
    _mood_pose = blend(moodTarget(Mood::Neutral), moodTarget(m), _intensity);
    _fast_open = (m == Mood::Surprised || m == Mood::Excited);
    setGaze(_gaze_x, _gaze_y);
}

void ExpressionMixer::setGaze(float x, float y)
{
    _gaze_x         = clampf(x, -1.0f, 1.0f);
    _gaze_y         = clampf(y, -1.0f, 1.0f);
    _target         = _mood_pose;
    _target.gaze_x  = clampf(_mood_pose.gaze_x + _gaze_x, -1.0f, 1.0f);
    _target.gaze_y  = clampf(_mood_pose.gaze_y + _gaze_y, -1.0f, 1.0f);
}

void ExpressionMixer::update(uint32_t now_ms)
{
    if (!_started) {
        _started = true;
        _last_ms = now_ms;
        return;
    }
    float dt = static_cast<float>(now_ms - _last_ms) / 1000.0f;  // unsigned: wrap-safe
    _last_ms = now_ms;
    if (dt <= 0.0f) {
        return;
    }
    if (dt > kMaxStepS) {
        dt = kMaxStepS;
    }
    // Opening wide for a surprise is quick; drooping into sleep is slow.
    const float open_tau = _fast_open ? kTauFastS : (_mood == Mood::Sleepy ? kTauSlowS : kTauS);
    easeEye(_cur.left, _target.left, dt, open_tau);
    easeEye(_cur.right, _target.right, dt, open_tau);
    _cur.gaze_x      = ease(_cur.gaze_x, _target.gaze_x, dt, kTauFastS);
    _cur.gaze_y      = ease(_cur.gaze_y, _target.gaze_y, dt, kTauFastS);
    _cur.mouth_smile = ease(_cur.mouth_smile, _target.mouth_smile, dt, kTauS);
    _cur.mouth_open  = ease(_cur.mouth_open, _target.mouth_open, dt, kTauS);
    _cur.mouth_width = ease(_cur.mouth_width, _target.mouth_width, dt, kTauS);
}

uint32_t IdleGaze::next()
{
    // xorshift32: tiny, deterministic, good enough for "irregular".
    _rng ^= _rng << 13;
    _rng ^= _rng >> 17;
    _rng ^= _rng << 5;
    return _rng;
}

void IdleGaze::update(uint32_t now_ms, bool active)
{
    if (!active) {
        _x = _y   = 0.0f;
        _away     = false;
        _next_ms  = now_ms + 2000 + next() % 3000;
        _started  = true;
        return;
    }
    if (!_started) {
        _started = true;
        _next_ms = now_ms + 2000 + next() % 3000;
    }
    if (static_cast<int32_t>(now_ms - _next_ms) < 0) {
        return;
    }
    if (_away) {
        // Back to the centre, then wait 2-5 s.
        _x = _y  = 0.0f;
        _away    = false;
        _next_ms = now_ms + 2000 + next() % 3000;
    } else {
        // A small glance, held 0.6-1.5 s.
        _x       = (static_cast<float>(next() % 61) - 30.0f) / 100.0f;
        _y       = (static_cast<float>(next() % 41) - 20.0f) / 100.0f;
        _away    = true;
        _next_ms = now_ms + 600 + next() % 900;
    }
}

}  // namespace face
