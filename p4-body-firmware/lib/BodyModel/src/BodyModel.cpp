#include "BodyModel.h"

#include <cmath>

namespace body {

namespace {

constexpr float kPi = 3.14159265358979f;

float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
float lerp(float a, float b, float t) { return a + (b - a) * t; }

// Fraction of the remaining distance covered in dt for a first-order lag.
float easeFactor(float dt_s, float tau_s) { return 1.0f - std::exp(-dt_s / tau_s); }

// Raised-cosine bump of half-width w centred on c.
float bump(float p, float c, float w)
{
    const float d = (p - c) / w;
    return (d > -1.0f && d < 1.0f) ? 0.5f * (1.0f + std::cos(kPi * d)) : 0.0f;
}

uint8_t toByte(float v)
{
    v = v < 0.0f ? 0.0f : (v > 255.0f ? 255.0f : v);
    return static_cast<uint8_t>(v + 0.5f);
}

}  // namespace

MoodTarget moodTarget(Mood m)
{
    //                arms L/R    bpm  breaths depth glow  heart colour
    switch (m) {
        case Mood::Happy:     return {35, 35, 80, 16, 0.60f, 0.80f, {255, 120, 150}};
        case Mood::Sad:       return {4, 4, 52, 8, 0.35f, 0.25f, {90, 110, 200}};
        case Mood::Surprised: return {80, 80, 110, 22, 0.80f, 0.90f, {255, 200, 80}};
        case Mood::Curious:   return {10, 45, 70, 14, 0.50f, 0.70f, {80, 200, 220}};
        case Mood::Thinking:  return {8, 60, 64, 10, 0.40f, 0.60f, {150, 110, 230}};
        case Mood::Sleepy:    return {2, 2, 48, 6, 0.90f, 0.15f, {70, 70, 140}};
        case Mood::Excited:   return {115, 115, 125, 24, 0.70f, 1.00f, {255, 90, 40}};
        case Mood::Angry:     return {28, 28, 118, 22, 0.75f, 0.90f, {255, 30, 20}};
        case Mood::Neutral:
        default:              return {12, 12, 60, 12, 0.50f, 0.50f, {230, 70, 90}};
    }
}

MoodTarget blend(const MoodTarget& a, const MoodTarget& b, float t)
{
    t = clamp01(t);
    MoodTarget out;
    out.arm_left_deg    = lerp(a.arm_left_deg, b.arm_left_deg, t);
    out.arm_right_deg   = lerp(a.arm_right_deg, b.arm_right_deg, t);
    out.heart_bpm       = lerp(a.heart_bpm, b.heart_bpm, t);
    out.breaths_per_min = lerp(a.breaths_per_min, b.breaths_per_min, t);
    out.breath_depth    = lerp(a.breath_depth, b.breath_depth, t);
    out.glow            = lerp(a.glow, b.glow, t);
    out.heart.r = toByte(lerp(a.heart.r, b.heart.r, t));
    out.heart.g = toByte(lerp(a.heart.g, b.heart.g, t));
    out.heart.b = toByte(lerp(a.heart.b, b.heart.b, t));
    return out;
}

float beatPulse(float phase)
{
    phase -= std::floor(phase);
    // Wrap the "lub" around 0 so the pulse is continuous at the beat boundary.
    const float lub = bump(phase, 0.0f, 0.07f) + bump(phase, 1.0f, 0.07f);
    const float dub = 0.55f * bump(phase, 0.2f, 0.06f);
    return clamp01(lub + dub);
}

BodyModel::BodyModel()
{
    setMood(Mood::Neutral, 0.7f);
    // Start at rest on the target, not easing in from zero.
    _pose.arm_left_deg  = _target.arm_left_deg;
    _pose.arm_right_deg = _target.arm_right_deg;
    _pose.heart_bpm     = _target.heart_bpm;
    _pose.glow          = _target.glow;
    _pose.heart         = _target.heart;
    _heart_r = _target.heart.r;
    _heart_g = _target.heart.g;
    _heart_b = _target.heart.b;
    _breaths_per_min = _target.breaths_per_min;
    _breath_depth    = _target.breath_depth;
}

void BodyModel::setMood(Mood m, float intensity)
{
    if (std::isnan(intensity)) {
        intensity = 0.7f;
    }
    _mood      = m;
    _intensity = clamp01(intensity);
    _target    = blend(moodTarget(Mood::Neutral), moodTarget(m), _intensity);
}

void BodyModel::huff(uint32_t now_ms, float intensity)
{
    _huff_active    = true;
    _huff_start_ms  = now_ms;
    _huff_intensity = std::isnan(intensity) ? 1.0f : clamp01(intensity);
}

void BodyModel::update(uint32_t now_ms)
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

    if (_huff_active && now_ms - _huff_start_ms >= kHuffMs) {
        _huff_active = false;
    }
    MoodTarget t        = _target;
    float arm_tau       = kArmEaseTauS;
    float rhythm_tau    = kRhythmEaseTauS;
    if (_huff_active) {
        // Arms up (90..115 degrees), a racing red heart; fast in, eased out.
        t.arm_left_deg = t.arm_right_deg = 90.0f + 25.0f * _huff_intensity;
        t.heart_bpm    = 150.0f;
        t.glow         = 1.0f;
        t.heart        = {255, 0, 0};
        arm_tau        = kHuffEaseTauS;
        rhythm_tau     = kHuffEaseTauS;
    }
    const float arm_k    = easeFactor(dt, arm_tau);
    const float rhythm_k = easeFactor(dt, rhythm_tau);

    _pose.arm_left_deg  = lerp(_pose.arm_left_deg, t.arm_left_deg, arm_k);
    _pose.arm_right_deg = lerp(_pose.arm_right_deg, t.arm_right_deg, arm_k);
    _pose.heart_bpm     = lerp(_pose.heart_bpm, t.heart_bpm, rhythm_k);
    _pose.glow          = lerp(_pose.glow, t.glow, rhythm_k);
    _breaths_per_min    = lerp(_breaths_per_min, _target.breaths_per_min, rhythm_k);
    _breath_depth       = lerp(_breath_depth, _target.breath_depth, rhythm_k);
    _heart_r = lerp(_heart_r, t.heart.r, rhythm_k);
    _heart_g = lerp(_heart_g, t.heart.g, rhythm_k);
    _heart_b = lerp(_heart_b, t.heart.b, rhythm_k);
    _pose.heart = {toByte(_heart_r), toByte(_heart_g), toByte(_heart_b)};

    _beat_phase += dt * _pose.heart_bpm / 60.0f;
    while (_beat_phase >= 1.0f) {
        _beat_phase -= 1.0f;
        ++_beats;
    }
    _breath_phase += dt * _breaths_per_min / 60.0f;
    _breath_phase -= std::floor(_breath_phase);

    // Sleepy: the body holds still (the user, 2026-12-05); the heart only glows, dimly.
    const float still_target = (_mood == Mood::Sleepy && !_huff_active) ? _intensity : 0.0f;
    _still = lerp(_still, still_target, easeFactor(dt, kStillEaseTauS));
    const float move = 1.0f - _still;

    _pose.heart_scale = 1.0f + kBeatAmplitude * move * beatPulse(_beat_phase);
    _pose.breath      = move * _breath_depth * 0.5f * (1.0f - std::cos(2.0f * kPi * _breath_phase));
}

}  // namespace body
