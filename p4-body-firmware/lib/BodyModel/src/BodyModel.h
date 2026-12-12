// BodyModel: what the body looks like right now, as plain numbers.
//
// Pure C++ (no LVGL, no ESP-IDF) so it runs in the native tests. BodyView
// draws whatever pose() says; nothing here knows about pixels.
//
// A mood sets a base pose (shoulder and elbow angles, shoulders dropped when sad)
// and rhythms (heart rate, breathing, heart colour); intensity blends both from
// Neutral (0) to the full mood (1). Each joint follows its base pose on a damped
// spring (a little overshoot, then it settles; a surprise snaps). On top of that
// the body is never frozen (2026-12-11, the user: "more natural movement for the
// different emotions"): a slow drift on every joint, a rhythm per mood (a happy
// bounce, an excited pump, an angry tremor), the arms lifting with each breath,
// rare accents (a wave, a sigh, a chin tap, a stomp) and one-shot moves for the
// head's gestures, for speaking (talking hands) and for waking up (a stretch).
// Sleepy holds the body still. Everything keeps animating when the Pi is gone:
// the model never waits on anything.
#pragma once

#include <cstdint>

namespace body {

// Same order and names as proto::Emotion (checked in App.cpp).
enum class Mood : uint8_t { Neutral, Happy, Sad, Surprised, Curious, Thinking, Sleepy, Excited, Angry };
constexpr int kMoodCount = 9;

// The head gestures the body joins (the tantrum is huff()).
enum class Gesture : uint8_t { Nod, Shake, Tilt, Recoil, LeanIn };

struct Rgb {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    bool operator==(const Rgb& o) const { return r == o.r && g == o.g && b == o.b; }
};

// Angles: a shoulder at 0 hangs straight down, 90 points outward, more is raised.
// An elbow turns the forearm on from the upper arm the same way: 0 = straight,
// positive = on round (outward, then up, then inward over the head), negative =
// in toward the body (hands on the hips, a forearm across the belly).

// A mood at full intensity: the part that blends with Neutral.
struct MoodTarget {
    float arm_left_deg     = 0.0f;  // shoulders (screen-left, screen-right)
    float arm_right_deg    = 0.0f;
    float elbow_left_deg   = 0.0f;
    float elbow_right_deg  = 0.0f;
    float shoulder_drop_px = 0.0f;  // shoulders lower (sad)
    float heart_bpm        = 60.0f;
    float breaths_per_min  = 12.0f;
    float breath_depth     = 0.5f;  // 0..1 of the maximum chest expansion
    float glow             = 0.5f;  // 0..1 heart glow
    Rgb heart;
};

MoodTarget moodTarget(Mood m);
// Linear blend a -> b; t is clamped to 0..1.
MoodTarget blend(const MoodTarget& a, const MoodTarget& b, float t);

// The rare one-off moves a mood makes now and then.
enum class Accent : uint8_t { None, WeightShift, Wave, Sigh, ChinTap, SwitchSide, Yay, Stomp };

// How a mood moves (beyond its pose). Numbers blend with Neutral's by intensity.
struct MotionSpec {
    float osc_shoulder_deg = 0.0f;  // the mood's rhythm: amplitude on the shoulders
    float osc_elbow_deg    = 0.0f;  // ... and the elbows
    float osc_hz           = 0.0f;
    bool osc_alternate     = false; // the arms in turn (out of phase) rather than together
    float noise_deg        = 0.0f;  // slow drift on every joint
    float bounce_px        = 0.0f;  // a knee dip in time with the rhythm (body_dy_px)
    float spring_hz        = 1.2f;  // the joints' springs
    float spring_zeta      = 0.85f; // < 1 overshoots
    float talk_scale       = 1.0f;  // how big the talking hands are
    Accent accent          = Accent::None;
    float accent_min_s     = 0.0f;
    float accent_max_s     = 0.0f;
};

MotionSpec motionSpec(Mood m);

struct Pose {
    float arm_left_deg     = 0.0f;  // shoulders
    float arm_right_deg    = 0.0f;
    float elbow_left_deg   = 0.0f;
    float elbow_right_deg  = 0.0f;
    float shoulder_drop_px = 0.0f;  // 0.. a few px: the shoulders sink (sad)
    float body_dy_px       = 0.0f;  // 0..kMaxDipPx: the upper body dips (knees bend; the neck stays under the head)
    float breath           = 0.0f;  // 0..1 current chest expansion (depth already applied)
    float heart_scale      = 1.0f;  // 1 at rest, up to 1 + kBeatAmplitude on a beat
    float glow             = 0.0f;  // 0..1
    float heart_bpm        = 60.0f;
    Rgb heart;
};

constexpr float kBeatAmplitude  = 0.14f;  // heart grows by up to 14 % on the "lub"
constexpr float kRhythmEaseTauS = 1.5f;   // heart rate, breathing and colour change slowly
constexpr float kMaxStepS       = 0.1f;   // a stalled frame never makes the pose jump
constexpr uint32_t kHuffMs      = 1600;   // the body's part of a tantrum
constexpr float kStillEaseTauS  = 1.0f;   // sleepy: breathing and heartbeat fade out (and back in on waking)
constexpr float kMaxDipPx       = 10.0f;
constexpr float kBreathLiftDeg  = 3.0f;   // the shoulders lift with a full breath

class BodyModel {
public:
    BodyModel();

    // intensity is clamped to 0..1; NaN means the protocol default (0.7).
    // Leaving Sleepy plays the wake-up stretch.
    void setMood(Mood m, float intensity);
    // The body's part of a tantrum: arms jerk up, the heart flashes red and
    // races, then everything settles back to the mood. intensity 0..1.
    void huff(uint32_t now_ms, float intensity);
    bool huffing() const { return _huff_active; }
    // The body's part of a head gesture; intensity 0..1 (NaN = 1).
    void gesture(Gesture g, float intensity);
    // The robot starts a spoken phrase: a small hand gesture now and then (talking hands).
    void speechPhrase();
    // Lively off: only the pose, its springs, gestures and the huff (no drift, rhythm,
    // accents, breath lift or mood-entry moves). For tests of the base dynamics.
    void setLively(bool on) { _lively = on; }
    void seed(uint32_t s) { _rng = s ? s : 0x9E3779B9u; }
    // Advance to now_ms (wrap-safe, like millis()). The first call only starts the clock.
    void update(uint32_t now_ms);

    const Pose& pose() const { return _pose; }
    Mood mood() const { return _mood; }
    float intensity() const { return _intensity; }
    const MoodTarget& target() const { return _target; }
    const MotionSpec& motion() const { return _spec; }
    // Heartbeats since construction; lets tests check the rate.
    uint32_t beats() const { return _beats; }
    // 0 = moving .. 1 = still: sleepy holds the body still (no breathing, no visible heartbeat; 2026-12-05).
    float stillness() const { return _still; }
    // Which accent played last, and how many so far (tests).
    Accent lastAccent() const { return _last_accent; }
    uint32_t accents() const { return _accent_count; }
    bool stretching() const;
    // The joints' spring positions (the pose without the motion on top): tests.
    float baseShoulder(int side) const { return _joint[side].x; }
    float baseElbow(int side) const { return _joint[2 + side].x; }

private:
    enum class Shot : uint8_t { None, WeightShift, Wave, Sigh, ChinTap, Yay, Stomp,
                                Nod, Shake, Tilt, Recoil, LeanIn, Talk, Stretch, Entry };
    struct Play {
        Shot kind = Shot::None;
        float start_s = 0.0f;
        float dur_s = 0.0f;
        int side = 0;  // 0 screen-left, 1 screen-right, 2 both
        float k = 1.0f;  // size
        bool active(float t) const { return kind != Shot::None && t - start_s < dur_s; }
    };
    struct Offsets {
        float sh[2] = {0.0f, 0.0f};
        float el[2] = {0.0f, 0.0f};
        float dy = 0.0f;
        float breath = 0.0f;
    };
    struct Spring {
        float x = 0.0f;
        float v = 0.0f;
    };
    void start(Play& p, Shot kind, float dur_s, int side, float k);
    void addPlay(const Play& p, Offsets& o) const;
    void scheduleAccent();
    void fireAccent();
    float rand01();
    float randRange(float a, float b) { return a + (b - a) * rand01(); }

    Mood _mood        = Mood::Neutral;
    float _intensity  = 0.7f;
    MoodTarget _target;
    MotionSpec _spec;
    Pose _pose;
    Spring _joint[4];  // shoulder L, R, elbow L, R
    float _drop = 0.0f;
    float _heart_r = 0.0f, _heart_g = 0.0f, _heart_b = 0.0f;  // eased colour, unrounded
    float _breaths_per_min = 12.0f;
    float _breath_depth    = 0.5f;
    float _beat_phase      = 0.0f;  // 0..1
    float _breath_phase    = 0.0f;  // 0..1
    float _osc_phase       = 0.0f;  // the mood's rhythm, in cycles
    float _t               = 0.0f;  // the model's own clock, s
    float _noise_ph[8]     = {};
    uint32_t _beats        = 0;
    float _still           = 0.0f;  // eased toward the sleepy intensity
    bool _huff_active      = false;
    uint32_t _huff_start_ms = 0;
    float _huff_intensity  = 1.0f;
    uint32_t _last_ms      = 0;
    bool _started          = false;
    bool _lively           = true;
    bool _mirror           = false;  // curious / thinking: the raised hand on the other side
    uint32_t _rng          = 0x9E3779B9u;
    float _accent_due      = 0.0f;
    int _accent_turn       = 0;
    int _talk_side         = 0;
    Accent _last_accent    = Accent::None;
    uint32_t _accent_count = 0;
    Play _accent, _gesture, _talk, _stretch, _entry;
};

// Heartbeat pulse shape over one beat, phase 0..1: a "lub" at 0 and a smaller
// "dub" just after. Returns 0..1.
float beatPulse(float phase);

}  // namespace body
