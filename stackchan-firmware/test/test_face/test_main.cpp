// Face logic (ExpressionMixer, IdleGaze, BlinkEngine): pio test -e native -f test_face
#include <unity.h>

#include <cmath>
#include <initializer_list>

#include "BlinkEngine.h"
#include "ExpressionMixer.h"
#include "Protocol.h"

using namespace face;

void setUp() {}
void tearDown() {}

static void run(ExpressionMixer& m, uint32_t& now, uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 20) {
        now += 20;
        m.update(now);
    }
}

// ---------------------------------------------------------------- mixer

static void test_starts_neutral_at_rest()
{
    ExpressionMixer m;
    TEST_ASSERT_EQUAL(static_cast<int>(Mood::Neutral), static_cast<int>(m.mood()));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, m.params().left.open);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, m.params().gaze_x);
}

static void test_mood_eases_not_jumps()
{
    ExpressionMixer m;
    uint32_t now = 1000;
    m.update(now);
    m.setMood(Mood::Happy, 1.0f);
    run(m, now, 40);
    const float target = moodTarget(Mood::Happy).mouth_smile;
    TEST_ASSERT_TRUE(m.params().mouth_smile > 0.1f && m.params().mouth_smile < target * 0.5f);
    run(m, now, 1500);
    TEST_ASSERT_FLOAT_WITHIN(0.02f, target, m.params().mouth_smile);
}

static void test_intensity_blends_from_neutral()
{
    ExpressionMixer m;
    uint32_t now = 0;
    m.update(now);
    m.setMood(Mood::Sad, 0.0f);
    run(m, now, 2000);
    TEST_ASSERT_FLOAT_WITHIN(0.02f, moodTarget(Mood::Neutral).mouth_smile, m.params().mouth_smile);
    m.setMood(Mood::Sad, 0.5f);
    run(m, now, 2000);
    const float half = 0.5f * (moodTarget(Mood::Neutral).mouth_smile + moodTarget(Mood::Sad).mouth_smile);
    TEST_ASSERT_FLOAT_WITHIN(0.02f, half, m.params().mouth_smile);
}

static void test_surprise_opens_fast_sleep_closes_slowly()
{
    ExpressionMixer a;
    uint32_t now = 0;
    a.update(now);
    a.setMood(Mood::Surprised, 1.0f);
    run(a, now, 160);  // ~2.7 fast time constants
    const float wide = moodTarget(Mood::Surprised).left.open;
    TEST_ASSERT_TRUE(a.params().left.open > 1.0f + 0.9f * (wide - 1.0f));

    ExpressionMixer b;
    now = 0;
    b.update(now);
    b.setMood(Mood::Sleepy, 1.0f);
    run(b, now, 160);
    TEST_ASSERT_TRUE(b.params().left.open > 0.8f);  // still mostly open: drowsiness is slow
    run(b, now, 4000);
    TEST_ASSERT_FLOAT_WITHIN(0.03f, moodTarget(Mood::Sleepy).left.open, b.params().left.open);
}

static void test_gaze_follows_and_is_clamped()
{
    ExpressionMixer m;
    uint32_t now = 0;
    m.update(now);
    m.setGaze(0.5f, -0.25f);
    run(m, now, 500);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.5f, m.params().gaze_x);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -0.25f, m.params().gaze_y);
    m.setGaze(5.0f, -5.0f);
    run(m, now, 500);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.0f, m.params().gaze_x);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -1.0f, m.params().gaze_y);
}

static void test_thinking_looks_up_and_away()
{
    ExpressionMixer m;
    uint32_t now = 0;
    m.update(now);
    m.setMood(Mood::Thinking, 1.0f);
    run(m, now, 1000);
    TEST_ASSERT_TRUE(m.params().gaze_y > 0.3f);
    TEST_ASSERT_TRUE(m.params().gaze_x < -0.3f);
}

static void test_all_moods_in_range()
{
    for (int i = 0; i < kMoodCount; ++i) {
        const FaceParams f = moodTarget(static_cast<Mood>(i));
        for (const EyeParams* e : {&f.left, &f.right}) {
            TEST_ASSERT_TRUE(e->open >= 0.2f && e->open <= 1.4f);
            TEST_ASSERT_TRUE(e->lid_tilt >= -1.0f && e->lid_tilt <= 1.0f);
            TEST_ASSERT_TRUE(e->squint >= 0.0f && e->squint <= 1.0f);
            TEST_ASSERT_TRUE(e->pupil >= 0.5f && e->pupil <= 1.5f);
            TEST_ASSERT_TRUE(e->brow_raise >= -1.0f && e->brow_raise <= 1.0f);
            TEST_ASSERT_TRUE(e->brow_tilt >= -1.0f && e->brow_tilt <= 1.0f);
        }
        TEST_ASSERT_TRUE(f.mouth_smile >= -1.0f && f.mouth_smile <= 1.0f);
        TEST_ASSERT_TRUE(f.mouth_open >= 0.0f && f.mouth_open <= 1.0f);
    }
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

static void test_brows_express_the_mood()
{
    TEST_ASSERT_TRUE(moodTarget(Mood::Angry).left.brow_tilt > 0.5f);      // inner ends down
    TEST_ASSERT_TRUE(moodTarget(Mood::Sad).left.brow_tilt < -0.5f);       // inner ends up
    TEST_ASSERT_TRUE(moodTarget(Mood::Surprised).left.brow_raise > 0.8f); // raised high
    const FaceParams c = moodTarget(Mood::Curious);
    TEST_ASSERT_TRUE(c.left.brow_raise - c.right.brow_raise > 0.5f);      // one brow up
    ExpressionMixer m;
    uint32_t now = 0;
    m.update(now);
    m.setMood(Mood::Surprised, 1.0f);
    run(m, now, 200);  // brows go up as fast as the eyes open
    TEST_ASSERT_TRUE(m.params().left.brow_raise > 0.9f);
}

// ---------------------------------------------------------------- idle gaze

static void test_idle_gaze_glances_and_returns()
{
    IdleGaze g(42);
    uint32_t now   = 0;
    int glances    = 0;
    bool was_away  = false;
    for (int i = 0; i < 3000; ++i) {  // 60 s
        now += 20;
        g.update(now, true);
        TEST_ASSERT_TRUE(std::fabs(g.x()) <= 0.31f && std::fabs(g.y()) <= 0.21f);
        const bool away = g.x() != 0.0f || g.y() != 0.0f;
        if (away && !was_away) ++glances;
        was_away = away;
    }
    TEST_ASSERT_TRUE(glances >= 8 && glances <= 25);  // every few seconds, not constantly
}

static void test_idle_gaze_off_when_steered()
{
    IdleGaze g(7);
    uint32_t now = 0;
    for (int i = 0; i < 1000; ++i) {
        now += 20;
        g.update(now, false);
        TEST_ASSERT_EQUAL_FLOAT(0.0f, g.x());
    }
}

// ---------------------------------------------------------------- blinks

static void test_blink_rate_awake_and_sleepy()
{
    BlinkEngine awake(1);
    BlinkEngine sleepy(1);
    sleepy.setSleepy(true);
    uint32_t now = 0;
    for (int i = 0; i < 6000; ++i) {  // 60 s at 100 Hz
        now += 10;
        awake.update(now);
        sleepy.update(now);
        TEST_ASSERT_TRUE(awake.closure() >= 0.0f && awake.closure() <= 1.0f);
    }
    TEST_ASSERT_TRUE(awake.blinks() >= 10 && awake.blinks() <= 35);  // ~every 4 s, some doubles
    TEST_ASSERT_TRUE(sleepy.blinks() > awake.blinks() * 8 / 10);
}

static void test_blink_shape()
{
    BlinkEngine b(3);
    b.update(0);
    b.trigger(1000);
    float peak = 0.0f;
    uint32_t shut_at = 0;
    for (uint32_t t = 1000; t < 1200; t += 5) {
        b.update(t);
        if (b.closure() > peak) {
            peak    = b.closure();
            shut_at = t - 1000;
        }
    }
    TEST_ASSERT_TRUE(peak > 0.95f);
    TEST_ASSERT_TRUE(shut_at < 80);  // closes fast, opens slower
    TEST_ASSERT_EQUAL_FLOAT(0.0f, b.closure());
}

static void test_blink_clock_wrap()
{
    BlinkEngine b(9);
    uint32_t now = 0xFFFFF000u;
    for (int i = 0; i < 2000; ++i) {  // 20 s across the wrap
        now += 10;
        b.update(now);
    }
    TEST_ASSERT_TRUE(b.blinks() >= 2);
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_starts_neutral_at_rest);
    RUN_TEST(test_mood_eases_not_jumps);
    RUN_TEST(test_intensity_blends_from_neutral);
    RUN_TEST(test_surprise_opens_fast_sleep_closes_slowly);
    RUN_TEST(test_gaze_follows_and_is_clamped);
    RUN_TEST(test_thinking_looks_up_and_away);
    RUN_TEST(test_all_moods_in_range);
    RUN_TEST(test_mood_order_matches_protocol);
    RUN_TEST(test_brows_express_the_mood);
    RUN_TEST(test_idle_gaze_glances_and_returns);
    RUN_TEST(test_idle_gaze_off_when_steered);
    RUN_TEST(test_blink_rate_awake_and_sleepy);
    RUN_TEST(test_blink_shape);
    RUN_TEST(test_blink_clock_wrap);
    return UNITY_END();
}
