// Host-side tests for lib/BodyModel: pio test -e native
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>

#include "BodyLayout.h"
#include "BodyModel.h"
#include "CardModel.h"
#include "Protocol.h"
#include "StatusLeds.h"
#include "AudioFrame.h"
#include "BargeDetector.h"
#include "JitterBuffer.h"
#include "SpeakerVolume.h"

using namespace body;

void setUp() {}
void tearDown() {}

// Run the model at 60 fps for `ms`, starting at *now (updated).
static void run(BodyModel& m, uint32_t& now, uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 16) {
        now += 16;
        m.update(now);
    }
}

// ---------------------------------------------------------------- BodyModel

static void test_starts_at_rest_on_neutral()
{
    BodyModel m;
    const MoodTarget t = m.target();
    TEST_ASSERT_EQUAL(static_cast<int>(Mood::Neutral), static_cast<int>(m.mood()));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, t.arm_left_deg, m.pose().arm_left_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, t.heart_bpm, m.pose().heart_bpm);
    TEST_ASSERT_TRUE(m.pose().heart == t.heart);
}

static void test_first_update_only_starts_the_clock()
{
    BodyModel m;
    m.setMood(Mood::Excited, 1.0f);
    const float before = m.pose().arm_left_deg;
    m.update(123456);
    TEST_ASSERT_EQUAL_FLOAT(before, m.pose().arm_left_deg);
}

static void test_arms_ease_rather_than_jump()
{
    BodyModel m;
    m.setLively(false);  // the springs alone
    uint32_t now = 1000;
    m.update(now);
    m.setMood(Mood::Surprised, 1.0f);
    run(m, now, 48);  // three frames
    const float target = moodTarget(Mood::Surprised).arm_left_deg;
    TEST_ASSERT_TRUE(m.pose().arm_left_deg > moodTarget(Mood::Neutral).arm_left_deg);
    TEST_ASSERT_TRUE(m.pose().arm_left_deg < target * 0.5f);
    run(m, now, 1500);  // arms settle in ~1 s
    TEST_ASSERT_FLOAT_WITHIN(1.0f, target, m.pose().arm_left_deg);
}

static void test_intensity_blends_from_neutral()
{
    BodyModel m;
    m.setMood(Mood::Excited, 0.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, moodTarget(Mood::Neutral).arm_left_deg, m.target().arm_left_deg);
    m.setMood(Mood::Excited, 0.5f);
    const float mid = 0.5f * (moodTarget(Mood::Neutral).heart_bpm + moodTarget(Mood::Excited).heart_bpm);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, mid, m.target().heart_bpm);
    m.setMood(Mood::Excited, 1.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, moodTarget(Mood::Excited).heart_bpm, m.target().heart_bpm);
}

static void test_intensity_is_clamped_and_nan_is_default()
{
    BodyModel m;
    m.setMood(Mood::Happy, 5.0f);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, m.intensity());
    m.setMood(Mood::Happy, -1.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.intensity());
    m.setMood(Mood::Happy, NAN);
    TEST_ASSERT_EQUAL_FLOAT(0.7f, m.intensity());
}

static void test_heart_rate_matches_bpm()
{
    BodyModel m;  // neutral: 60 bpm
    uint32_t now = 0;
    m.update(now);
    run(m, now, 60000);
    TEST_ASSERT_INT_WITHIN(1, 60, static_cast<int>(m.beats()));
}

static void test_heart_rate_eases_to_new_mood()
{
    BodyModel m;
    uint32_t now = 0;
    m.update(now);
    m.setMood(Mood::Excited, 1.0f);
    run(m, now, 10000);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, moodTarget(Mood::Excited).heart_bpm, m.pose().heart_bpm);
    const uint32_t start = m.beats();
    run(m, now, 60000);
    TEST_ASSERT_INT_WITHIN(2, static_cast<int>(moodTarget(Mood::Excited).heart_bpm),
                           static_cast<int>(m.beats() - start));
}

static void test_pose_stays_in_range()
{
    BodyModel m;
    uint32_t now = 0;
    m.update(now);
    for (int mood = 0; mood < kMoodCount; ++mood) {
        m.setMood(static_cast<Mood>(mood), 1.0f);
        for (int i = 0; i < 300; ++i) {
            now += 16;
            m.update(now);
            const Pose& p = m.pose();
            TEST_ASSERT_TRUE(p.breath >= 0.0f && p.breath <= 1.0f);
            TEST_ASSERT_TRUE(p.heart_scale >= 1.0f && p.heart_scale <= 1.0f + kBeatAmplitude + 1e-4f);
            TEST_ASSERT_TRUE(p.glow >= 0.0f && p.glow <= 1.0f);
        }
    }
}

static void test_stall_is_capped()
{
    BodyModel m;
    uint32_t now = 1000;
    m.update(now);
    m.setLively(false);
    m.setMood(Mood::Excited, 1.0f);
    m.update(now + 5000);  // a 5 s stall moves the arms by one capped step only (0.1 s of spring)
    const float from = moodTarget(Mood::Neutral).arm_left_deg, to = moodTarget(Mood::Excited).arm_left_deg;
    TEST_ASSERT_TRUE(m.pose().arm_left_deg > from + 1.0f);
    TEST_ASSERT_TRUE(m.pose().arm_left_deg < from + 0.5f * (to - from));
}

static void test_clock_wrap_is_safe()
{
    BodyModel m;
    uint32_t now = 0xFFFFFF00u;
    m.update(now);
    run(m, now, 2000);  // crosses 0xFFFFFFFF
    TEST_ASSERT_INT_WITHIN(1, 2, static_cast<int>(m.beats()));
}

static void test_beat_pulse_shape()
{
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, beatPulse(0.0f));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.55f, beatPulse(0.2f));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, beatPulse(0.6f));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, beatPulse(0.999f), beatPulse(-0.001f));  // continuous at the wrap
}

static void test_huff_jerks_arms_up_then_settles()
{
    BodyModel m;
    m.setLively(false);
    uint32_t now = 0;
    m.update(now);
    m.setMood(Mood::Angry, 0.9f);
    run(m, now, 3000);
    const float rest = m.pose().arm_left_deg;
    m.huff(now, 1.0f);
    TEST_ASSERT_TRUE(m.huffing());
    run(m, now, 300);  // arms up fast
    TEST_ASSERT_TRUE(m.pose().arm_left_deg > 100.0f);
    TEST_ASSERT_TRUE(m.pose().heart.r > 240 && m.pose().heart.g < 40);  // red
    run(m, now, kHuffMs);                                                // over
    TEST_ASSERT_FALSE(m.huffing());
    run(m, now, 3000);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, rest, m.pose().arm_left_deg);  // back to the mood's pose
}

// Sleepy holds the body still: no breathing, no visible beat; waking brings both back.
static void test_sleepy_body_holds_still()
{
    BodyModel m;
    uint32_t t = 0;
    m.update(t);
    m.setMood(Mood::Sleepy, 1.0f);
    for (int i = 0; i < 300; ++i) m.update(t += 33);  // 10 s
    float breath = 0.0f, scale = 0.0f;
    for (int i = 0; i < 300; ++i) {
        m.update(t += 33);
        breath = std::max(breath, m.pose().breath);
        scale  = std::max(scale, m.pose().heart_scale);
    }
    TEST_ASSERT_TRUE(m.stillness() > 0.99f);
    TEST_ASSERT_TRUE(breath < 0.01f);
    TEST_ASSERT_TRUE(scale < 1.002f);
    m.setMood(Mood::Surprised, 0.8f);
    for (int i = 0; i < 150; ++i) m.update(t += 33);  // 5 s
    TEST_ASSERT_TRUE(m.stillness() < 0.01f);
    breath = 0.0f;
    for (int i = 0; i < 150; ++i) {
        m.update(t += 33);
        breath = std::max(breath, m.pose().breath);
    }
    TEST_ASSERT_TRUE(breath > 0.3f);
}


// ---------------------------------------------------------------- natural movement (2026-12-11)

static float maxAbs(float a, float b) { return std::fabs(a) > std::fabs(b) ? std::fabs(a) : std::fabs(b); }

static void test_surprise_overshoots_then_settles()
{
    BodyModel m;
    m.setLively(false);
    uint32_t now = 0;
    m.update(now);
    m.setMood(Mood::Surprised, 1.0f);
    const float target = moodTarget(Mood::Surprised).arm_left_deg;
    float peak = 0.0f;
    for (int i = 0; i < 90; ++i) {
        now += 16;
        m.update(now);
        peak = std::max(peak, m.pose().arm_left_deg);
    }
    TEST_ASSERT_TRUE(peak > target + 1.0f);  // an underdamped snap
    run(m, now, 2000);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, target, m.pose().arm_left_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, moodTarget(Mood::Surprised).elbow_left_deg, m.pose().elbow_left_deg);
}

static void test_idle_motion_is_never_frozen_and_stays_small()
{
    BodyModel m;
    m.seed(7);
    uint32_t now = 0;
    m.update(now);
    run(m, now, 3000);
    const float base = moodTarget(Mood::Neutral).arm_left_deg;
    float lo = 1e9f, hi = -1e9f, dy = 0.0f;
    for (int i = 0; i < 1250; ++i) {  // 20 s
        now += 16;
        m.update(now);
        lo = std::min(lo, m.pose().arm_left_deg);
        hi = std::max(hi, m.pose().arm_left_deg);
        dy = std::max(dy, m.pose().body_dy_px);
    }
    TEST_ASSERT_TRUE(hi - lo > 1.0f);                       // it moves
    TEST_ASSERT_TRUE(lo > base - 12.0f && hi < base + 16.0f);  // but gently
    TEST_ASSERT_EQUAL_FLOAT(0.0f, dy);                     // neutral never dips
}

static void test_every_mood_moves_within_limits()
{
    for (int mood = 0; mood < kMoodCount; ++mood) {
        BodyModel m;
        m.seed(11 + mood);
        uint32_t now = 0;
        m.update(now);
        m.setMood(static_cast<Mood>(mood), 1.0f);
        for (int i = 0; i < 1900; ++i) {  // 30 s
            now += 16;
            m.update(now);
            const Pose& p = m.pose();
            TEST_ASSERT_TRUE(p.arm_left_deg >= -30.0f && p.arm_left_deg <= 175.0f);
            TEST_ASSERT_TRUE(p.elbow_right_deg >= -160.0f && p.elbow_right_deg <= 210.0f);
            TEST_ASSERT_TRUE(p.body_dy_px >= 0.0f && p.body_dy_px <= kMaxDipPx);
            TEST_ASSERT_TRUE(p.breath >= 0.0f && p.breath <= 1.0f);
        }
    }
}

static void test_sleepy_is_fully_still()
{
    BodyModel m;
    uint32_t now = 0;
    m.update(now);
    m.setMood(Mood::Sleepy, 1.0f);
    run(m, now, 12000);
    const Pose a = m.pose();
    float moved = 0.0f, dy = 0.0f;
    for (int i = 0; i < 625; ++i) {  // 10 s
        now += 16;
        m.update(now);
        const Pose& p = m.pose();
        moved = std::max(moved, maxAbs(p.arm_left_deg - a.arm_left_deg, p.arm_right_deg - a.arm_right_deg));
        moved = std::max(moved, maxAbs(p.elbow_left_deg - a.elbow_left_deg, p.elbow_right_deg - a.elbow_right_deg));
        dy    = std::max(dy, p.body_dy_px);
        m.speechPhrase();  // no talking hands while asleep
    }
    TEST_ASSERT_TRUE(moved < 0.2f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, dy);
    TEST_ASSERT_EQUAL(0, static_cast<int>(m.accents()));
}

static void test_accents_fire_within_their_interval()
{
    BodyModel m;
    m.seed(3);
    uint32_t now = 0;
    m.update(now);
    run(m, now, 60000);  // neutral: a weight shift every 8-15 s
    TEST_ASSERT_TRUE(m.accents() >= 3 && m.accents() <= 8);
    TEST_ASSERT_EQUAL(static_cast<int>(Accent::WeightShift), static_cast<int>(m.lastAccent()));

    BodyModel h;  // happy waves, and every third time a "yay"
    h.seed(5);
    now = 0;
    h.update(now);
    h.setMood(Mood::Happy, 1.0f);
    float peak = 0.0f;
    for (int i = 0; i < 4000; ++i) {  // 64 s
        now += 16;
        h.update(now);
        peak = std::max(peak, std::max(h.pose().arm_left_deg, h.pose().arm_right_deg));
    }
    TEST_ASSERT_TRUE(h.accents() >= 3);
    TEST_ASSERT_TRUE(peak > 95.0f);  // a hand went up
}

static void test_angry_stomps_only_when_really_angry()
{
    BodyModel m;
    m.seed(9);
    uint32_t now = 0;
    m.update(now);
    m.setMood(Mood::Angry, 0.5f);
    run(m, now, 30000);
    TEST_ASSERT_EQUAL(0, static_cast<int>(m.accents()));
    m.setMood(Mood::Angry, 0.9f);
    run(m, now, 30000);
    TEST_ASSERT_TRUE(m.accents() >= 3);
}

static void test_waking_up_stretches()
{
    BodyModel m;
    uint32_t now = 0;
    m.update(now);
    m.setMood(Mood::Sleepy, 1.0f);
    run(m, now, 10000);
    TEST_ASSERT_FALSE(m.stretching());
    m.setMood(Mood::Surprised, 0.8f);  // a poke wakes it
    TEST_ASSERT_TRUE(m.stretching());
    run(m, now, 800);
    TEST_ASSERT_TRUE(m.pose().arm_left_deg > 120.0f && m.pose().arm_right_deg > 120.0f);
    run(m, now, 2000);
    TEST_ASSERT_FALSE(m.stretching());
    // A mood change while awake does not stretch.
    m.setMood(Mood::Happy, 0.8f);
    TEST_ASSERT_FALSE(m.stretching());
}

static void test_gestures_play_and_return_to_the_pose()
{
    for (Gesture g : {Gesture::Nod, Gesture::Shake, Gesture::Tilt, Gesture::Recoil, Gesture::LeanIn}) {
        BodyModel m;
        m.setLively(false);
        uint32_t now = 0;
        m.update(now);
        run(m, now, 2000);
        const Pose rest = m.pose();
        m.gesture(g, 1.0f);
        float dev = 0.0f;
        for (int i = 0; i < 200; ++i) {  // 3.2 s: every gesture is over
            now += 16;
            m.update(now);
            const Pose& p = m.pose();
            dev = std::max(dev, maxAbs(p.elbow_left_deg - rest.elbow_left_deg, p.elbow_right_deg - rest.elbow_right_deg));
        }
        TEST_ASSERT_TRUE(dev > 5.0f);
        TEST_ASSERT_FLOAT_WITHIN(0.5f, rest.elbow_left_deg, m.pose().elbow_left_deg);
        TEST_ASSERT_FLOAT_WITHIN(0.5f, rest.arm_right_deg, m.pose().arm_right_deg);
    }
}

static void test_talking_hands_now_and_then()
{
    BodyModel m;
    m.setLively(false);
    m.seed(21);
    uint32_t now = 0;
    m.update(now);
    run(m, now, 2000);
    const Pose rest = m.pose();
    int beats = 0;
    for (int phrase = 0; phrase < 20; ++phrase) {
        m.speechPhrase();
        float dev = 0.0f;
        for (int i = 0; i < 60; ++i) {  // ~1 s per phrase
            now += 16;
            m.update(now);
            dev = std::max(dev, maxAbs(m.pose().elbow_left_deg - rest.elbow_left_deg,
                                       m.pose().elbow_right_deg - rest.elbow_right_deg));
        }
        if (dev > 3.0f) ++beats;
    }
    TEST_ASSERT_TRUE(beats >= 6 && beats <= 18);  // ~60 % of phrases
    TEST_ASSERT_FLOAT_WITHIN(0.5f, rest.elbow_left_deg, m.pose().elbow_left_deg);
}

static void test_huff_wins_over_a_gesture()
{
    BodyModel m;
    uint32_t now = 0;
    m.update(now);
    m.setMood(Mood::Angry, 0.9f);
    run(m, now, 2000);
    m.gesture(Gesture::LeanIn, 1.0f);
    m.huff(now, 1.0f);
    run(m, now, 300);
    TEST_ASSERT_TRUE(m.pose().arm_left_deg > 100.0f && m.pose().arm_right_deg > 100.0f);
    TEST_ASSERT_TRUE(m.pose().elbow_left_deg < 40.0f);  // not the lean-in's folded forearms
}

static void test_arm_joints_geometry()
{
    const Point s{500, 200};
    for (float deg : {0.0f, 35.0f, 90.0f, 115.0f}) {  // a straight arm ends where armEnd says
        const ArmJoints j = armJoints(s, deg, 0.0f, 100, true);
        const Point e     = armEnd(s, deg, 100, true);
        TEST_ASSERT_INT_WITHIN(1, e.x, j.hand.x);
        TEST_ASSERT_INT_WITHIN(1, e.y, j.hand.y);
    }
    ArmJoints j = armJoints(s, 0.0f, 90.0f, 100, true);  // hanging, the forearm out to the left
    TEST_ASSERT_EQUAL(500, j.elbow.x);
    TEST_ASSERT_EQUAL(252, j.elbow.y);
    TEST_ASSERT_EQUAL(452, j.hand.x);
    TEST_ASSERT_EQUAL(252, j.hand.y);
    j = armJoints(s, 0.0f, -90.0f, 100, false);  // the right arm's forearm in toward the body (left)
    TEST_ASSERT_EQUAL(452, j.hand.x);
    j = armJoints(s, 30.0f, 150.0f, 100, false);  // surprised: the forearm straight up
    TEST_ASSERT_INT_WITHIN(1, j.elbow.x, j.hand.x);
    TEST_ASSERT_TRUE(j.hand.y < j.elbow.y);
}

static void test_hit_test_follows_a_bent_arm()
{
    const BodyLayout l = makeLayout(1024, 600);
    const MoodTarget t = moodTarget(Mood::Curious);  // the right hand raised
    const ArmJoints j  = armJoints(l.shoulder_right, t.arm_right_deg, t.elbow_right_deg, l.arm_length, false);
    TEST_ASSERT_EQUAL(static_cast<int>(Region::ArmRight),
                      static_cast<int>(hitTest(l, j.hand.x, j.hand.y, nullptr, t.arm_left_deg, t.arm_right_deg,
                                               t.elbow_left_deg, t.elbow_right_deg)));
    const Point straight = armEnd(l.shoulder_right, t.arm_right_deg, l.arm_length, false);
    TEST_ASSERT_EQUAL(static_cast<int>(Region::None),
                      static_cast<int>(hitTest(l, straight.x, straight.y, nullptr, t.arm_left_deg, t.arm_right_deg,
                                               t.elbow_left_deg, t.elbow_right_deg)));
}

static void test_mood_order_matches_protocol()
{
    const char* names[kMoodCount] = {"neutral",  "happy",  "sad",     "surprised", "curious",
                                     "thinking", "sleepy", "excited", "angry"};
    for (int i = 0; i < kMoodCount; ++i) {
        proto::Emotion e;
        TEST_ASSERT_TRUE(proto::emotionFromString(names[i], e));
        TEST_ASSERT_EQUAL(i, static_cast<int>(e));
    }
}

// ---------------------------------------------------------------- BodyLayout

static bool overlaps(const Rect& a, const Rect& b)
{
    return a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
}

static void check_layout_sane(int32_t w, int32_t h)
{
    const BodyLayout l = makeLayout(w, h);
    TEST_ASSERT_EQUAL(h > w, l.portrait);
    // Status bar along the bottom; everything else above it.
    TEST_ASSERT_EQUAL(h - kStatusBarHeight, l.status.y);
    TEST_ASSERT_EQUAL(h, l.status.bottom());
    // Captions: under the figure, above the status bar, never into the card beside it.
    TEST_ASSERT_TRUE(l.caption.w > 200 && l.caption.h == kCaptionMaxH);
    TEST_ASSERT_TRUE(l.caption.x >= 0 && l.caption.bottom() <= l.status.y);
    TEST_ASSERT_TRUE(l.caption.right() <= l.body_area.right());
    TEST_ASSERT_TRUE(l.caption.y >= l.torso.bottom() - kCaptionMaxH);
    TEST_ASSERT_TRUE(l.torso.x >= 0 && l.torso.right() <= w && l.torso.bottom() <= l.status.y);
    TEST_ASSERT_TRUE(l.card.x >= 0 && l.card.right() <= w && l.card.y >= 0 && l.card.bottom() <= l.status.y);
    TEST_ASSERT_TRUE(l.card_full.bottom() <= l.status.y);
    TEST_ASSERT_TRUE(static_cast<int64_t>(l.card_full.w) * l.card_full.h > static_cast<int64_t>(l.card.w) * l.card.h);
    // As high as possible: the neck touches the top edge (the head sits there).
    TEST_ASSERT_EQUAL(0, l.neck.y);
    TEST_ASSERT_TRUE(l.neck.bottom() > l.torso.y);
    // The heart sits inside the torso.
    TEST_ASSERT_TRUE(l.torso.contains(l.heart_center.x, l.heart_center.y));
    TEST_ASSERT_TRUE(l.heart_center.x - l.heart_radius >= l.torso.x);
    // The card never covers the body, nor a hanging or resting arm.
    TEST_ASSERT_FALSE(overlaps(l.card, l.torso));
    for (float deg : {0.0f, 12.0f, 35.0f}) {
        const Point hand = armEnd(l.shoulder_right, deg, l.arm_length, false);
        TEST_ASSERT_FALSE(l.card.contains(hand.x + l.arm_width / 2, hand.y));
    }
    // The shoulders sit just inside the torso's edge (attached, not pinned on beside it),
    // and a hanging arm still shows beside the torso, not hidden behind it.
    TEST_ASSERT_TRUE(l.shoulder_left.x >= l.torso.x && l.shoulder_left.x < l.torso.x + l.arm_width / 4);
    TEST_ASSERT_TRUE(l.shoulder_right.x <= l.torso.right() && l.shoulder_right.x > l.torso.right() - l.arm_width / 4);
    TEST_ASSERT_TRUE(l.shoulder_left.x - l.arm_width / 2 < l.torso.x);
    TEST_ASSERT_TRUE(l.shoulder_right.x + l.arm_width / 2 > l.torso.right());
    // Shirt over pants, legs and shoes below, all above the status bar and
    // clear of the card.
    TEST_ASSERT_EQUAL(l.torso.y, l.shirt.y);
    TEST_ASSERT_EQUAL(l.torso.bottom(), l.hips.bottom());
    TEST_ASSERT_EQUAL(l.shirt.bottom(), l.hips.y);
    TEST_ASSERT_TRUE(l.belt.y < l.hips.y && l.belt.bottom() > l.hips.y);
    for (const Rect* r : {&l.leg_left, &l.leg_right, &l.shoe_left, &l.shoe_right}) {
        TEST_ASSERT_TRUE(r->h > 10 && r->x >= 0 && r->right() <= w && r->bottom() <= l.status.y);
        TEST_ASSERT_FALSE(overlaps(*r, l.card));
    }
    TEST_ASSERT_TRUE(l.leg_left.y < l.torso.bottom() && l.leg_left.right() <= l.leg_right.x);
    TEST_ASSERT_EQUAL(l.leg_left.bottom(), l.shoe_left.y);
    TEST_ASSERT_TRUE(l.heart_center.y < l.shirt.bottom() - l.heart_radius);  // on the chest
    // A horizontal arm stays on screen (landscape: the left one may leave it, the body sits 26 mm
    // further left under the head); a hanging one above the status bar; the torso always on screen.
    TEST_ASSERT_TRUE(l.torso.x >= 0);
    if (l.portrait) {
        TEST_ASSERT_TRUE(armEnd(l.shoulder_left, 90.0f, l.arm_length, true).x - l.arm_width / 2 >= 0);
    }
    TEST_ASSERT_TRUE(armEnd(l.shoulder_left, 0.0f, l.arm_length, true).x - l.arm_width / 2 >= 0);
    TEST_ASSERT_TRUE(armEnd(l.shoulder_right, 90.0f, l.arm_length, false).x + l.arm_width / 2 <= w);
    TEST_ASSERT_TRUE(armEnd(l.shoulder_right, 0.0f, l.arm_length, false).y + l.arm_width / 2 <= l.status.y);
    TEST_ASSERT_TRUE(l.arm_length >= 100);
}

static void test_layout_landscape() { check_layout_sane(1024, 600); }
static void test_layout_portrait() { check_layout_sane(600, 1024); }

static void test_landscape_body_left_card_right_portrait_card_below()
{
    const BodyLayout land = makeLayout(1024, 600);
    TEST_ASSERT_TRUE(land.torso.x + land.torso.w / 2 < 1024 * 4 / 10);  // well left of centre
    TEST_ASSERT_TRUE(land.card.x >= land.torso.right());
    TEST_ASSERT_TRUE(land.card.w >= 300);
    const BodyLayout port = makeLayout(600, 1024);
    TEST_ASSERT_TRUE(port.card.y >= port.torso.bottom());
}

static void test_body_is_thinner_and_as_left_as_arms_allow()
{
    // 2026-09-25 bring-up: body fixed (the head is mounted on it), thinner
    // than the centred 307 px torso, as far left as a horizontal arm allows;
    // 2026-12-03: 26 mm (174 px) further left, under the real head.
    const BodyLayout l = makeLayout(1024, 600);
    TEST_ASSERT_TRUE(l.torso.w < 307);
    TEST_ASSERT_TRUE(l.leg_left.bottom() - l.torso.y >= 430);  // shirt + pants + legs
    const Point out = armEnd(l.shoulder_left, 90.0f, l.arm_length, true);
    // 2026-12-12: the shoulders moved in from beside the torso to just inside its edge; the
    // torso (under the head) stayed, so the arm's end moved in by the same amount.
    // The torso then got thinner around the same neck (kTorsoSlim), the shoulders with it.
    const int32_t slimmed  = (static_cast<int32_t>(static_cast<float>(l.torso.w) / kTorsoSlim) - l.torso.w) / 2;
    const int32_t moved_in = (l.arm_width / 2 - 2) + l.arm_width / 8 + slimmed;
    TEST_ASSERT_INT_WITHIN(4, 16 - kLandscapeShiftLeft + moved_in, out.x - l.arm_width / 2);
}

static void test_body_shape_sliders()
{
    // The panel's proportions (2026-12-12): every corner of the ranges stays on the screen, above
    // the status bar, clear of the card, the legs apart; the neck (under the real head) never moves.
    const BodyLayout std_l = makeLayout(1024, 600);
    for (float tl : {0.8f, 1.0f, 1.2f})
        for (float tw : {0.8f, 1.2f})
            for (float ll : {0.8f, 1.2f})
                for (float lw : {0.7f, 1.3f}) {
                    const BodyLayout l = makeLayout(1024, 600, 1.0f, kLandscapeShiftLeft, BodyShape{tl, tw, ll, lw});
                    TEST_ASSERT_EQUAL(std_l.neck.x + std_l.neck.w / 2, l.neck.x + l.neck.w / 2);
                    TEST_ASSERT_TRUE(l.torso.x >= 0);
                    TEST_ASSERT_FALSE(overlaps(l.card, l.torso));
                    TEST_ASSERT_TRUE(l.leg_left.right() < l.leg_right.x);
                    TEST_ASSERT_TRUE(l.shoe_left.bottom() <= l.status.y);
                    TEST_ASSERT_TRUE(l.leg_left.h > 40);
                }
    // Each slider does what it says.
    const BodyLayout tall  = makeLayout(1024, 600, 1.0f, kLandscapeShiftLeft, BodyShape{1.2f, 1.0f, 0.8f, 1.0f});
    TEST_ASSERT_TRUE(tall.torso.h > std_l.torso.h + 20 && tall.leg_left.h < std_l.leg_left.h);
    const BodyLayout wide  = makeLayout(1024, 600, 1.0f, kLandscapeShiftLeft, BodyShape{1.0f, 1.2f, 1.0f, 1.3f});
    TEST_ASSERT_TRUE(wide.torso.w > std_l.torso.w + 20 && wide.leg_left.w > std_l.leg_left.w);
    TEST_ASSERT_EQUAL(std_l.arm_width, wide.arm_width);  // the arms keep their width
    const BodyLayout shortl = makeLayout(1024, 600, 1.0f, kLandscapeShiftLeft, BodyShape{1.0f, 1.0f, 0.8f, 1.0f});
    TEST_ASSERT_TRUE(shortl.shoe_left.y < std_l.shoe_left.y - 20);  // shorter legs: the feet come up
    // The lengths add: longer legs reach further down (behind a caption, which is drawn over them) ...
    const BodyLayout longl = makeLayout(1024, 600, 0.95f, kLandscapeShiftLeft, BodyShape{1.0f, 1.0f, 1.1f, 1.0f});
    const BodyLayout std95 = makeLayout(1024, 600, 0.95f);
    TEST_ASSERT_TRUE(longl.shoe_left.y > std95.shoe_left.y + 10);
    // ... both long: the torso keeps its length, the legs stop at the status bar.
    const BodyLayout both  = makeLayout(1024, 600, 1.0f, kLandscapeShiftLeft, BodyShape{1.2f, 1.0f, 1.2f, 1.0f});
    TEST_ASSERT_EQUAL(tall.torso.h, both.torso.h);
    TEST_ASSERT_TRUE(both.shoe_left.bottom() <= both.status.y && both.shoe_left.bottom() >= both.status.y - 4);
    // Portrait: the feet stay above the card below the figure.
    const BodyLayout port  = makeLayout(600, 1024, 1.0f, kLandscapeShiftLeft, BodyShape{1.2f, 1.0f, 1.2f, 1.0f});
    TEST_ASSERT_TRUE(port.shoe_left.bottom() < port.card.y);
}

static void test_card_fit_estimate()
{
    const BodyLayout l = makeLayout(1024, 600);
    TEST_ASSERT_TRUE(cardFits(l.card, 5, 30));             // "Hello" / a short line
    TEST_ASSERT_FALSE(cardFits(l.card, 10, 480));          // protocol maximum: full screen
    TEST_ASSERT_TRUE(cardFits(l.card_full, 48, 480));      // ...which fits the full card
    TEST_ASSERT_TRUE(cardFits(l.card, 0, 120) || !cardFits(l.card, 0, 121));  // monotonic around the edge
    size_t edge = 0;
    while (edge < 480 && cardFits(l.card, 0, edge + 1)) {
        ++edge;
    }
    TEST_ASSERT_TRUE(edge >= 150);  // a few sentences still go beside the body
    TEST_ASSERT_FALSE(cardFits(l.card, 0, edge + 1));
    TEST_ASSERT_TRUE(cardFits(l.card, 0, edge) && !cardFits(l.card, 48, edge));  // a title takes room
}

static void test_arm_end_geometry()
{
    const Point s{500, 200};
    Point p = armEnd(s, 0.0f, 100, true);
    TEST_ASSERT_EQUAL(500, p.x);
    TEST_ASSERT_EQUAL(300, p.y);  // straight down
    p = armEnd(s, 90.0f, 100, true);
    TEST_ASSERT_EQUAL(400, p.x);  // left arm goes left
    TEST_ASSERT_EQUAL(200, p.y);
    p = armEnd(s, 90.0f, 100, false);
    TEST_ASSERT_EQUAL(600, p.x);  // right arm goes right
}

static void test_hit_test()
{
    const BodyLayout l = makeLayout(1024, 600);
    auto hit = [&](int32_t x, int32_t y, const Rect* card, float left = 45.0f, float right = 45.0f) {
        return static_cast<int>(hitTest(l, x, y, card, left, right));
    };
    TEST_ASSERT_EQUAL(static_cast<int>(Region::Heart), hit(l.heart_center.x, l.heart_center.y, nullptr));
    TEST_ASSERT_EQUAL(static_cast<int>(Region::Torso), hit(l.torso.x + 2, l.torso.bottom() - 2, nullptr));
    TEST_ASSERT_EQUAL(static_cast<int>(Region::Torso),
                      hit(l.leg_left.x + 4, l.leg_left.y + l.leg_left.h / 2, nullptr, 0.0f, 0.0f));  // legs too
    TEST_ASSERT_EQUAL(static_cast<int>(Region::Torso), hit(l.shoe_right.x + 4, l.shoe_right.y + 4, nullptr));
    const Point hand_l = armEnd(l.shoulder_left, 45.0f, l.arm_length, true);
    TEST_ASSERT_EQUAL(static_cast<int>(Region::ArmLeft), hit(hand_l.x, hand_l.y, nullptr));
    const Point hand_r = armEnd(l.shoulder_right, 45.0f, l.arm_length, false);
    TEST_ASSERT_EQUAL(static_cast<int>(Region::ArmRight), hit(hand_r.x, hand_r.y, nullptr));
    // Where the arm was a moment ago is not the arm any more.
    TEST_ASSERT_EQUAL(static_cast<int>(Region::None), hit(hand_r.x, hand_r.y, nullptr, 45.0f, 115.0f));
    const int32_t cx = l.card.x + l.card.w / 2;
    const int32_t cy = l.card.y + l.card.h / 2;
    TEST_ASSERT_EQUAL(static_cast<int>(Region::Card), hit(cx, cy, &l.card));
    TEST_ASSERT_EQUAL(static_cast<int>(Region::None), hit(cx, cy, nullptr));
    TEST_ASSERT_EQUAL(static_cast<int>(Region::None), hit(1023, 599, nullptr));
    // A full-screen card takes every touch above the status bar, the heart's too.
    TEST_ASSERT_EQUAL(static_cast<int>(Region::Card), hit(l.heart_center.x, l.heart_center.y, &l.card_full));
}

static void test_empty_space_beside_the_body_is_not_an_arm()
{
    // Regression: on the P4X, presses well clear of a resting right arm were
    // reported as arm_right by the old box-shaped hit test.
    const BodyLayout l = makeLayout(1024, 600);
    const MoodTarget rest = moodTarget(Mood::Neutral);
    const int32_t x = l.shoulder_right.x + l.arm_length;  // level with the shoulder, arm hanging
    TEST_ASSERT_EQUAL(static_cast<int>(Region::None),
                      static_cast<int>(hitTest(l, x, l.shoulder_right.y, nullptr, rest.arm_left_deg,
                                               rest.arm_right_deg)));
    TEST_ASSERT_EQUAL(static_cast<int>(Region::None),
                      static_cast<int>(hitTest(l, x, 9, nullptr, rest.arm_left_deg, rest.arm_right_deg)));
}

static void test_region_order_matches_protocol()
{
    TEST_ASSERT_EQUAL(static_cast<int>(proto::TouchRegion::Heart), static_cast<int>(Region::Heart));
    TEST_ASSERT_EQUAL(static_cast<int>(proto::TouchRegion::Torso), static_cast<int>(Region::Torso));
    TEST_ASSERT_EQUAL(static_cast<int>(proto::TouchRegion::ArmLeft), static_cast<int>(Region::ArmLeft));
    TEST_ASSERT_EQUAL(static_cast<int>(proto::TouchRegion::ArmRight), static_cast<int>(Region::ArmRight));
    TEST_ASSERT_EQUAL(static_cast<int>(proto::TouchRegion::Card), static_cast<int>(Region::Card));
    TEST_ASSERT_EQUAL(static_cast<int>(proto::TouchRegion::None), static_cast<int>(Region::None));
}

// ---------------------------------------------------------------- CardModel

static void test_card_show_and_ttl()
{
    CardModel c;
    TEST_ASSERT_FALSE(c.visible());
    c.show("w1", 5, 1000);
    TEST_ASSERT_TRUE(c.visible());
    TEST_ASSERT_EQUAL_STRING("w1", c.id());
    TEST_ASSERT_FALSE(c.expire(5999));
    TEST_ASSERT_TRUE(c.expire(6000));
    TEST_ASSERT_FALSE(c.visible());
    TEST_ASSERT_FALSE(c.expire(7000));  // reported once
}

static void test_card_ttl_zero_stays()
{
    CardModel c;
    c.show("", 0, 0);
    TEST_ASSERT_FALSE(c.expire(0xFFFFFFF0u));
    TEST_ASSERT_TRUE(c.visible());
}

static void test_card_replace_restarts_ttl()
{
    CardModel c;
    c.show("a", 2, 0);
    c.show("b", 2, 1500);
    TEST_ASSERT_EQUAL_STRING("b", c.id());
    TEST_ASSERT_FALSE(c.expire(2500));
    TEST_ASSERT_TRUE(c.expire(3500));
}

static void test_card_clear_by_id()
{
    CardModel c;
    c.show("a", 0, 0);
    TEST_ASSERT_FALSE(c.clear("b"));  // another card: untouched
    TEST_ASSERT_TRUE(c.visible());
    TEST_ASSERT_TRUE(c.clear("a"));
    TEST_ASSERT_FALSE(c.visible());
    TEST_ASSERT_FALSE(c.clear("a"));  // already gone
    c.show("x", 0, 0);
    TEST_ASSERT_TRUE(c.clear(""));  // empty id clears any card
    c.show("y", 0, 0);
    TEST_ASSERT_TRUE(c.clear(nullptr));
}

static void test_card_ttl_wraps()
{
    CardModel c;
    c.show("w", 10, 0xFFFFF000u);
    TEST_ASSERT_FALSE(c.expire(0xFFFFF000u + 9000u));
    TEST_ASSERT_TRUE(c.expire(0xFFFFF000u + 10000u));  // past the wrap
}

static void test_card_long_id_is_truncated()
{
    CardModel c;
    c.show("0123456789012345678901234567890", 0, 0);
    TEST_ASSERT_EQUAL(CardModel::kIdLen - 1, std::strlen(c.id()));
}

// ---------------------------------------------------------------- StatusLeds

static void test_led_colors()
{
    TEST_ASSERT_TRUE((ledColors(LinkState::PiConnected, false).talk == Rgb{0, 80, 255}));  // Talk: blue
    TEST_ASSERT_TRUE((ledColors(LinkState::PiConnected, false).privacy == Rgb{0, 255, 0}));
    TEST_ASSERT_TRUE((ledColors(LinkState::Joining, false).talk == ledColors(LinkState::WifiUp, false).talk));
    TEST_ASSERT_TRUE((ledColors(LinkState::SetupAp, false).privacy == ledColors(LinkState::SetupAp, false).talk));
    // Privacy turns key 2 red whatever the link does, and leaves key 1 alone.
    for (int s = 0; s <= static_cast<int>(LinkState::PiConnected); ++s) {
        const LedColors c = ledColors(static_cast<LinkState>(s), true);
        TEST_ASSERT_TRUE((c.privacy == Rgb{255, 0, 0}));
        TEST_ASSERT_TRUE((c.talk == ledColors(static_cast<LinkState>(s), false).talk));
    }
}

void test_prompt_buttons_fill_the_bottom_and_hit_test()
{
    for (int32_t w : {1024, 600}) {
        const int32_t h = w == 1024 ? 600 : 1024;
        const body::BodyLayout l = body::makeLayout(w, h);
        const body::Rect& card   = l.card_full;
        for (int n = 1; n <= 3; ++n) {
            body::Rect r[body::kMaxPromptButtons];
            TEST_ASSERT_EQUAL_INT(n, body::promptButtons(card, n, r));
            for (int i = 0; i < n; ++i) {
                TEST_ASSERT_TRUE(r[i].x >= card.x && r[i].right() <= card.right());   // inside the card
                TEST_ASSERT_TRUE(r[i].bottom() <= card.bottom() && r[i].y >= card.bottom() - body::kPromptButtonsHeight);
                TEST_ASSERT_TRUE(r[i].w >= 120);                                        // big enough to hit
                if (i > 0) TEST_ASSERT_TRUE(r[i].x >= r[i - 1].right());               // no overlap
                const int32_t cx = r[i].x + r[i].w / 2, cy = r[i].y + r[i].h / 2;
                TEST_ASSERT_EQUAL_INT(i, body::promptButtonAt(card, n, cx, cy));
            }
            TEST_ASSERT_EQUAL_INT(-1, body::promptButtonAt(card, n, card.x + card.w / 2, card.y + 10));  // the text
        }
        body::Rect r[body::kMaxPromptButtons];
        TEST_ASSERT_EQUAL_INT(3, body::promptButtons(card, 7, r));
        TEST_ASSERT_EQUAL_INT(0, body::promptButtons(card, 0, r));
        TEST_ASSERT_EQUAL_INT(-1, body::promptButtonAt(card, 0, card.x + 30, card.bottom() - 30));
    }
}

void test_menu_button_sits_in_the_status_bar()
{
    for (int32_t w : {1024, 600}) {
        const body::BodyLayout l = body::makeLayout(w, w == 1024 ? 600 : 1024);
        const body::Rect& m      = l.menu_button;
        TEST_ASSERT_TRUE(m.x >= l.status.x && m.right() == l.status.right() && m.y == l.status.y);
        TEST_ASSERT_TRUE(body::menuHit(l, m.x + m.w / 2, m.y + m.h / 2));
        TEST_ASSERT_TRUE(body::menuHit(l, m.x + 5, m.y - 20));   // a little high still counts
        TEST_ASSERT_FALSE(body::menuHit(l, m.x - 5, m.y + 5));   // the rest of the bar does not
        TEST_ASSERT_FALSE(body::menuHit(l, l.heart_center.x, l.heart_center.y));
        // Talk sits just left of Menu, in the bar, and the two never both answer one tap.
        const body::Rect& t = l.talk_button;
        TEST_ASSERT_TRUE(t.right() < m.x && t.y == l.status.y && t.x > l.status.x);
        TEST_ASSERT_TRUE(body::talkHit(l, t.x + t.w / 2, t.y + t.h / 2));
        TEST_ASSERT_FALSE(body::menuHit(l, t.x + t.w / 2, t.y + t.h / 2));
        TEST_ASSERT_FALSE(body::talkHit(l, m.x + m.w / 2, m.y + m.h / 2));
    }
}

void test_figure_scale_keeps_the_neck_under_the_head()
{
    for (int32_t w : {1024, 600}) {
        const int32_t h          = w == 1024 ? 600 : 1024;
        const body::BodyLayout a = body::makeLayout(w, h);
        const body::BodyLayout b = body::makeLayout(w, h, 0.95f);
        const body::BodyLayout c = body::makeLayout(w, h, 1.1f);
        const int32_t na = a.neck.x + a.neck.w / 2, nb = b.neck.x + b.neck.w / 2, nc = c.neck.x + c.neck.w / 2;
        TEST_ASSERT_INT_WITHIN(2, na, nb);  // the neck stays under the head
        TEST_ASSERT_INT_WITHIN(2, na, nc);
        TEST_ASSERT_EQUAL_INT(0, b.neck.y);  // touching the top edge
        TEST_ASSERT_INT_WITHIN(3, a.torso.w * 95 / 100, b.torso.w);
        TEST_ASSERT_TRUE(b.leg_left.bottom() < a.leg_left.bottom());
        TEST_ASSERT_TRUE(c.torso.w > a.torso.w);
        TEST_ASSERT_TRUE(b.shoe_left.x >= 0 && c.shoe_left.x >= 0);
        TEST_ASSERT_TRUE(c.shoe_right.bottom() <= c.status.y);  // never under the status bar
        TEST_ASSERT_EQUAL_INT(a.status.y, b.status.y);
    }
}

void test_audio_frame_header_round_trip_and_refusals()
{
    uint8_t buf[16] = {};
    audio::Header h;
    h.kind   = audio::Kind::SpeakerPcm;
    h.seq    = 0xBEEF;
    h.length = 4;
    TEST_ASSERT_EQUAL_size_t(audio::kHeaderBytes, audio::encodeHeader(buf, h));
    audio::Header out;
    TEST_ASSERT_TRUE(audio::decodeHeader(buf, 12, out));
    TEST_ASSERT_EQUAL(static_cast<int>(audio::Kind::SpeakerPcm), static_cast<int>(out.kind));
    TEST_ASSERT_EQUAL_UINT16(0xBEEF, out.seq);
    TEST_ASSERT_EQUAL_UINT16(4, out.length);
    TEST_ASSERT_FALSE(audio::decodeHeader(buf, 10, out));    // payload longer than the data
    h.length = 3;                                            // odd PCM
    audio::encodeHeader(buf, h);
    TEST_ASSERT_FALSE(audio::decodeHeader(buf, 12, out));
    buf[0] = 'X';
    TEST_ASSERT_FALSE(audio::decodeHeader(buf, 12, out));    // magic
    audio::encodeHeader(buf, h);
    buf[3] = 99;
    TEST_ASSERT_FALSE(audio::decodeHeader(buf, 12, out));    // unknown kind
    h.kind   = audio::Kind::MicRef;                          // the echo test's frames (slice F)
    h.length = 4;
    audio::encodeHeader(buf, h);
    TEST_ASSERT_TRUE(audio::decodeHeader(buf, 12, out));
    h.length = 3;
    audio::encodeHeader(buf, h);
    TEST_ASSERT_FALSE(audio::decodeHeader(buf, 12, out));    // odd PCM
    h.kind   = audio::Kind::RefTest;
    h.length = 1;
    audio::encodeHeader(buf, h);
    TEST_ASSERT_TRUE(audio::decodeHeader(buf, 9, out));
}

// Slice F: what is left of the robot's voice never fires; speech over it does, after 300 ms.
namespace {
float rmsOf(float dbfs) { return 32768.0f * std::pow(10.0f, dbfs / 20.0f); }
// After the canceller (measured on the unit, 2026-12-04): mostly -75..-55 dBFS with short bursts.
float residualAt(int i) { return (i % 37) < 3 ? -42.0f : -65.0f + 10.0f * std::sin(i * 0.7f); }
}  // namespace

void test_barge_detector_ignores_its_own_voice_and_clicks()
{
    audio::BargeDetector d;
    for (int i = 0; i < 500; ++i) {  // 10 s of the robot talking in a quiet room
        TEST_ASSERT_FALSE(d.feed(rmsOf(residualAt(i))));
    }
    TEST_ASSERT_FLOAT_WITHIN(0.5f, -45.0f, d.thresholdDb());  // a quiet room: -55 + the 10 dB margin
    for (int i = 0; i < 5; ++i) {  // a 100 ms knock on the table
        TEST_ASSERT_FALSE(d.feed(rmsOf(-20.0f)));
    }
    for (int i = 0; i < 100; ++i) {
        TEST_ASSERT_FALSE(d.feed(rmsOf(residualAt(i))));
    }
}

void test_barge_detector_fires_on_speech_over_it_once()
{
    audio::BargeDetector d;
    int i = 0;
    for (; i < 100; ++i) d.feed(rmsOf(residualAt(i)));
    int fired_at = -1;
    for (int k = 0; k < 40; ++k, ++i) {  // someone talks at -35 dBFS, with short gaps between words
        const float level = (k % 6) == 5 ? residualAt(i) : -35.0f;
        if (d.feed(rmsOf(level))) {
            TEST_ASSERT_EQUAL_INT(-1, fired_at);
            fired_at = k;
        }
    }
    TEST_ASSERT_TRUE(fired_at >= 15 && fired_at <= 22);  // ~300 ms of speech (+ the gaps)
    d.restart();  // the next utterance: a fresh warm-up, then it may fire again
    for (int k = 0; k < 25; ++k, ++i) {
        TEST_ASSERT_FALSE(d.feed(rmsOf(-35.0f)));  // talking during the warm-up
    }
    TEST_ASSERT_TRUE(d.floorDb() < -50.0f);  // ... not learned as the room
    bool again = false;
    for (int k = 0; k < 30; ++k, ++i) again = again || d.feed(rmsOf(-30.0f));
    TEST_ASSERT_TRUE(again);
    d.setMarginDb(25.0f);  // less sensitive: -30 dBFS is no longer enough
    d.restart();
    bool fired = false;
    for (int k = 0; k < 60; ++k, ++i) fired = fired || d.feed(rmsOf(-35.0f));
    TEST_ASSERT_FALSE(fired);
}

void test_jitter_buffer_prefill_underrun_end_and_overrun()
{
    static int16_t store[1000];
    audio::JitterBuffer jb(store, 1000, 400);
    int16_t chunk[160], out[160];
    for (int i = 0; i < 160; ++i) chunk[i] = static_cast<int16_t>(i + 1);
    TEST_ASSERT_FALSE(jb.pop(out, 160));                     // nothing yet: silence, speaker off
    TEST_ASSERT_EQUAL_INT16(0, out[0]);
    jb.push(chunk, 160);
    jb.push(chunk, 160);
    TEST_ASSERT_FALSE(jb.pop(out, 160));                     // 320 < prefill 400: still waiting
    jb.push(chunk, 160);
    TEST_ASSERT_TRUE(jb.pop(out, 160));                      // 480 >= 400: playing
    TEST_ASSERT_EQUAL_INT16(1, out[0]);
    TEST_ASSERT_TRUE(jb.pop(out, 160));
    TEST_ASSERT_TRUE(jb.pop(out, 160));
    TEST_ASSERT_TRUE(jb.pop(out, 160));                      // empty in the middle: silence, keep playing
    TEST_ASSERT_EQUAL_UINT32(1, jb.underruns());
    TEST_ASSERT_EQUAL_INT16(0, out[0]);
    jb.push(chunk, 100);
    jb.markEnd();
    TEST_ASSERT_TRUE(jb.pop(out, 160));                      // the last 100 samples, then silence
    TEST_ASSERT_EQUAL_INT16(100, out[99]);
    TEST_ASSERT_EQUAL_INT16(0, out[100]);
    TEST_ASSERT_FALSE(jb.playing());                         // played out: stopped
    // A short finished utterance plays without waiting for the prefill.
    jb.push(chunk, 50);
    jb.markEnd();
    TEST_ASSERT_TRUE(jb.pop(out, 160));
    TEST_ASSERT_EQUAL_INT16(50, out[49]);
    // Overrun: refused whole, counted.
    for (int i = 0; i < 6; ++i) jb.push(chunk, 160);
    TEST_ASSERT_FALSE(jb.push(chunk, 160));
    TEST_ASSERT_EQUAL_UINT32(1, jb.overruns());
    jb.clear();
    TEST_ASSERT_EQUAL_size_t(0, jb.buffered());
    TEST_ASSERT_FALSE(jb.pop(out, 160));
}

// The speaker maximum (2026-12-07): 100 % is the codec's top, the volume spans 40 dB below it.
void test_speaker_volume_spans_40_db_below_the_maximum()
{
    TEST_ASSERT_EQUAL_UINT8(0, audio::codecVolume(0, 60));                 // silent
    TEST_ASSERT_EQUAL_UINT8(60, audio::codecVolume(100, 60));              // the top
    TEST_ASSERT_EQUAL_UINT8(44, audio::codecVolume(50, 60));               // 20 dB below (15.6 %)
    TEST_ASSERT_EQUAL_UINT8(29, audio::codecVolume(1, 60));                // ~40 dB below
    TEST_ASSERT_EQUAL_UINT8(80, audio::codecVolume(100, 80));
    TEST_ASSERT_EQUAL_UINT8(1, audio::codecVolume(1, 20));                 // never below 1 when on
    TEST_ASSERT_EQUAL_UINT8(20, audio::codecVolume(100, 5));               // the top is at least 20
    TEST_ASSERT_EQUAL_UINT8(100, audio::codecVolume(200, 100));
    uint8_t last = 0;
    for (int v = 1; v <= 100; ++v) {  // louder never gets quieter
        const uint8_t c = audio::codecVolume(static_cast<uint8_t>(v), 60);
        TEST_ASSERT_TRUE(c >= last);
        last = c;
    }
    audio::Header h;
    uint8_t frame[9] = {'A', 'U', 1, static_cast<uint8_t>(audio::Kind::VolumeMax), 0, 0, 1, 0, 60};
    TEST_ASSERT_TRUE(audio::decodeHeader(frame, sizeof(frame), h));  // a kind the body knows
    TEST_ASSERT_TRUE(h.kind == audio::Kind::VolumeMax);
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_starts_at_rest_on_neutral);
    RUN_TEST(test_first_update_only_starts_the_clock);
    RUN_TEST(test_arms_ease_rather_than_jump);
    RUN_TEST(test_intensity_blends_from_neutral);
    RUN_TEST(test_intensity_is_clamped_and_nan_is_default);
    RUN_TEST(test_heart_rate_matches_bpm);
    RUN_TEST(test_heart_rate_eases_to_new_mood);
    RUN_TEST(test_pose_stays_in_range);
    RUN_TEST(test_stall_is_capped);
    RUN_TEST(test_clock_wrap_is_safe);
    RUN_TEST(test_beat_pulse_shape);
    RUN_TEST(test_huff_jerks_arms_up_then_settles);
    RUN_TEST(test_sleepy_body_holds_still);
    RUN_TEST(test_surprise_overshoots_then_settles);
    RUN_TEST(test_idle_motion_is_never_frozen_and_stays_small);
    RUN_TEST(test_every_mood_moves_within_limits);
    RUN_TEST(test_sleepy_is_fully_still);
    RUN_TEST(test_accents_fire_within_their_interval);
    RUN_TEST(test_angry_stomps_only_when_really_angry);
    RUN_TEST(test_waking_up_stretches);
    RUN_TEST(test_gestures_play_and_return_to_the_pose);
    RUN_TEST(test_talking_hands_now_and_then);
    RUN_TEST(test_huff_wins_over_a_gesture);
    RUN_TEST(test_arm_joints_geometry);
    RUN_TEST(test_hit_test_follows_a_bent_arm);
    RUN_TEST(test_mood_order_matches_protocol);
    RUN_TEST(test_layout_landscape);
    RUN_TEST(test_layout_portrait);
    RUN_TEST(test_landscape_body_left_card_right_portrait_card_below);
    RUN_TEST(test_body_is_thinner_and_as_left_as_arms_allow);
    RUN_TEST(test_body_shape_sliders);
    RUN_TEST(test_card_fit_estimate);
    RUN_TEST(test_arm_end_geometry);
    RUN_TEST(test_hit_test);
    RUN_TEST(test_empty_space_beside_the_body_is_not_an_arm);
    RUN_TEST(test_region_order_matches_protocol);
    RUN_TEST(test_card_show_and_ttl);
    RUN_TEST(test_card_ttl_zero_stays);
    RUN_TEST(test_card_replace_restarts_ttl);
    RUN_TEST(test_card_clear_by_id);
    RUN_TEST(test_card_ttl_wraps);
    RUN_TEST(test_card_long_id_is_truncated);
    RUN_TEST(test_led_colors);
    RUN_TEST(test_prompt_buttons_fill_the_bottom_and_hit_test);
    RUN_TEST(test_menu_button_sits_in_the_status_bar);
    RUN_TEST(test_figure_scale_keeps_the_neck_under_the_head);
    RUN_TEST(test_audio_frame_header_round_trip_and_refusals);
    RUN_TEST(test_barge_detector_ignores_its_own_voice_and_clicks);
    RUN_TEST(test_barge_detector_fires_on_speech_over_it_once);
    RUN_TEST(test_jitter_buffer_prefill_underrun_end_and_overrun);
    RUN_TEST(test_speaker_volume_spans_40_db_below_the_maximum);
    return UNITY_END();
}
