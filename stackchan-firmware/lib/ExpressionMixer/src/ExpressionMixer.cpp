#include "ExpressionMixer.h"

#include <cmath>

namespace face {

namespace {

constexpr float kMaxStepS   = 0.1f;   // a stalled frame never makes the face jump
constexpr float kTauS       = 0.20f;  // most parameters
constexpr float kTauFastS   = 0.06f;  // surprise opening, gaze saccades
constexpr float kTauSlowS   = 0.80f;  // getting sleepy
constexpr uint32_t kAnticipationMs = 90;  // the dip before a surprise

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float lerp(float a, float b, float t) { return a + (b - a) * t; }
float ease(float cur, float target, float dt, float tau) { return cur + (target - cur) * (1.0f - std::exp(-dt / tau)); }

// A damped spring that settles in about the time `tau` the old easing took.
// zeta < 1 overshoots a little (0.55: ~12 %), so motion pops and settles.
// Semi-implicit Euler in 5 ms steps: stable for every frame time.
void spring(float& x, float& v, float target, float dt, float tau, float zeta)
{
    const float w = 2.2f / tau;  // natural frequency for that settling time
    while (dt > 0.0f) {
        const float h = dt > 0.005f ? 0.005f : dt;
        v += (w * w * (target - x) - 2.0f * zeta * w * v) * h;
        x += v * h;
        dt -= h;
    }
}

constexpr float kZetaEyes = 0.55f;  // eyes and brows: a visible pop
constexpr float kZetaGaze = 0.75f;  // gaze: a slight overshoot, like a real saccade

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

template <typename Springs>
void easeEye(EyeParams& cur, const EyeParams& target, float dt, float open_tau, Springs& s, float open_target)
{
    // Opening, pupils and brows on springs (sleepy stays a slow, damped droop).
    const float zeta = open_tau >= kTauSlowS ? 1.0f : kZetaEyes;
    spring(cur.open, s.open.v, open_target, dt, open_tau, zeta);
    spring(cur.pupil, s.pupil.v, target.pupil, dt, kTauS, kZetaEyes);
    // Brows move with the eyes' opening speed: a surprise raises them at once.
    spring(cur.brow_raise, s.brow_raise.v, target.brow_raise, dt, open_tau, zeta);
    cur.lid_tilt  = ease(cur.lid_tilt, target.lid_tilt, dt, kTauS);
    cur.squint    = ease(cur.squint, target.squint, dt, kTauS);
    cur.brow_tilt = ease(cur.brow_tilt, target.brow_tilt, dt, kTauS);
    // Keep everything drawable however far a spring swings.
    cur.open       = clampf(cur.open, 0.0f, 1.45f);
    cur.pupil      = clampf(cur.pupil, 0.5f, 1.5f);
    cur.brow_raise = clampf(cur.brow_raise, -1.2f, 1.2f);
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
    // A change to a big, open expression is anticipated: the eyes dip first.
    const float before = _mood_pose.left.open;
    _mood      = m;
    _intensity = clampf(intensity, 0.0f, 1.0f);
    if (_started && blend(moodTarget(Mood::Neutral), moodTarget(m), _intensity).left.open - before > 0.15f) {
        _antic_until = _last_ms + kAnticipationMs;
    }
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
    // Anticipation: before a big opening, the eyes narrow for a moment.
    const bool dip = static_cast<int32_t>(_antic_until - now_ms) > 0;
    easeEye(_cur.left, _target.left, dt, dip ? kTauFastS : open_tau, _sl, dip ? 0.75f : _target.left.open);
    easeEye(_cur.right, _target.right, dt, dip ? kTauFastS : open_tau, _sr, dip ? 0.75f : _target.right.open);
    spring(_cur.gaze_x, _sgx.v, _target.gaze_x, dt, kTauFastS * 1.5f, kZetaGaze);
    spring(_cur.gaze_y, _sgy.v, _target.gaze_y, dt, kTauFastS * 1.5f, kZetaGaze);
    _cur.gaze_x = clampf(_cur.gaze_x, -1.1f, 1.1f);
    _cur.gaze_y = clampf(_cur.gaze_y, -1.1f, 1.1f);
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

uint32_t IdleGaze::wait(uint32_t lo, uint32_t span)
{
    return static_cast<uint32_t>(static_cast<float>(lo + next() % span) / _pace);
}

void IdleGaze::update(uint32_t now_ms, bool active)
{
    if (!_started || active != _active) {
        // Start, or switch between idle glances and a steered gaze.
        _started = true;
        _active  = active;
        _x = _y  = 0.0f;
        _away    = false;
        _next_ms = now_ms + (active ? wait(2000, 3000) : wait(6000, 6000));
        _micro_ms = now_ms + wait(300, 900);
    }
    // Micro-saccades: always, tiny (a few % of the eye's travel).
    if (static_cast<int32_t>(now_ms - _micro_ms) >= 0) {
        _mx       = (static_cast<float>(next() % 9) - 4.0f) / 100.0f;
        _my       = (static_cast<float>(next() % 7) - 3.0f) / 100.0f;
        _micro_ms = now_ms + wait(300, 900);
    }
    if (static_cast<int32_t>(now_ms - _next_ms) < 0) {
        return;
    }
    if (_away) {
        // Back, then wait: 2-5 s between idle glances, 6-12 s of steady gaze.
        _x = _y  = 0.0f;
        _away    = false;
        _next_ms = now_ms + (active ? wait(2000, 3000) : wait(6000, 6000));
    } else if (active) {
        // A small glance, held 0.6-1.5 s.
        _x       = (static_cast<float>(next() % 61) - 30.0f) / 100.0f;
        _y       = (static_cast<float>(next() % 41) - 20.0f) / 100.0f;
        _away    = true;
        _next_ms = now_ms + 600 + next() % 900;
    } else {
        // Looking at someone for a while: glance away briefly (0.4-0.7 s), mostly sideways or down.
        _x       = ((next() % 2) ? 1.0f : -1.0f) * (0.18f + static_cast<float>(next() % 10) / 100.0f);
        _y       = -static_cast<float>(next() % 15) / 100.0f;
        _away    = true;
        _next_ms = now_ms + 400 + next() % 300;
    }
}

}  // namespace face
