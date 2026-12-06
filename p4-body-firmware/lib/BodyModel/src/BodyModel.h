// BodyModel: what the body looks like right now, as plain numbers.
//
// Pure C++ (no LVGL, no ESP-IDF) so it runs in the native tests. BodyView
// draws whatever pose() says; nothing here knows about pixels.
//
// A mood sets targets (arm angles, heart rate, breathing, heart colour);
// update() eases the pose toward them and advances the heartbeat and breathing
// phases. Intensity blends each target from Neutral (0) to the full mood (1).
// Everything keeps animating when the Pi is gone: the model never waits on
// anything.
#pragma once

#include <cstdint>

namespace body {

// Same order and names as proto::Emotion (checked in App.cpp).
enum class Mood : uint8_t { Neutral, Happy, Sad, Surprised, Curious, Thinking, Sleepy, Excited, Angry };
constexpr int kMoodCount = 9;

struct Rgb {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    bool operator==(const Rgb& o) const { return r == o.r && g == o.g && b == o.b; }
};

// A mood at full intensity.
struct MoodTarget {
    float arm_left_deg    = 0.0f;  // 0 = hanging down, 90 = horizontal (outward), >90 = raised
    float arm_right_deg   = 0.0f;
    float heart_bpm       = 60.0f;
    float breaths_per_min = 12.0f;
    float breath_depth    = 0.5f;  // 0..1 of the maximum chest expansion
    float glow            = 0.5f;  // 0..1 heart glow
    Rgb heart;
};

MoodTarget moodTarget(Mood m);
// Linear blend a -> b; t is clamped to 0..1.
MoodTarget blend(const MoodTarget& a, const MoodTarget& b, float t);

struct Pose {
    float arm_left_deg  = 0.0f;
    float arm_right_deg = 0.0f;
    float breath        = 0.0f;  // 0..1 current chest expansion (depth already applied)
    float heart_scale   = 1.0f;  // 1 at rest, up to 1 + kBeatAmplitude on a beat
    float glow          = 0.0f;  // 0..1
    float heart_bpm     = 60.0f;
    Rgb heart;
};

constexpr float kBeatAmplitude  = 0.14f;  // heart grows by up to 14 % on the "lub"
constexpr float kArmEaseTauS    = 0.25f;  // arms settle in ~1 s (4 tau)
constexpr float kRhythmEaseTauS = 1.5f;   // heart rate, breathing and colour change slowly
constexpr float kMaxStepS       = 0.1f;   // a stalled frame never makes the pose jump
constexpr uint32_t kHuffMs      = 1600;   // the body's part of a tantrum
constexpr float kHuffEaseTauS   = 0.07f;  // arms jerk up fast
constexpr float kStillEaseTauS  = 1.0f;   // sleepy: breathing and heartbeat fade out (and back in on waking)

class BodyModel {
public:
    BodyModel();

    // intensity is clamped to 0..1; NaN means the protocol default (0.7).
    void setMood(Mood m, float intensity);
    // The body's part of a tantrum: arms jerk up, the heart flashes red and
    // races, then everything settles back to the mood. intensity 0..1.
    void huff(uint32_t now_ms, float intensity);
    bool huffing() const { return _huff_active; }
    // Advance to now_ms (wrap-safe, like millis()). The first call only starts the clock.
    void update(uint32_t now_ms);

    const Pose& pose() const { return _pose; }
    Mood mood() const { return _mood; }
    float intensity() const { return _intensity; }
    const MoodTarget& target() const { return _target; }
    // Heartbeats since construction; lets tests check the rate.
    uint32_t beats() const { return _beats; }
    // 0 = moving .. 1 = still: sleepy holds the body still (no breathing, no visible heartbeat; 2026-12-05).
    float stillness() const { return _still; }

private:
    Mood _mood        = Mood::Neutral;
    float _intensity  = 0.7f;
    MoodTarget _target;
    Pose _pose;
    float _heart_r = 0.0f, _heart_g = 0.0f, _heart_b = 0.0f;  // eased colour, unrounded
    float _breaths_per_min = 12.0f;
    float _breath_depth    = 0.5f;
    float _beat_phase      = 0.0f;  // 0..1
    float _breath_phase    = 0.0f;  // 0..1
    uint32_t _beats        = 0;
    float _still           = 0.0f;  // eased toward the sleepy intensity
    bool _huff_active      = false;
    uint32_t _huff_start_ms = 0;
    float _huff_intensity  = 1.0f;
    uint32_t _last_ms      = 0;
    bool _started          = false;
};

// Heartbeat pulse shape over one beat, phase 0..1: a "lub" at 0 and a smaller
// "dub" just after. Returns 0..1.
float beatPulse(float phase);

}  // namespace body
