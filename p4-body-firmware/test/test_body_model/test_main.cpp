// Host-side tests for lib/BodyModel: pio test -e native
#include <unity.h>

#include <cmath>
#include <cstring>

#include "BodyLayout.h"
#include "BodyModel.h"
#include "CardModel.h"
#include "Protocol.h"
#include "StatusLeds.h"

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
    m.setMood(Mood::Excited, 1.0f);
    m.update(now + 5000);  // a 5 s stall moves the arms by one capped step only
    const float step = moodTarget(Mood::Neutral).arm_left_deg +
                       (moodTarget(Mood::Excited).arm_left_deg - moodTarget(Mood::Neutral).arm_left_deg) *
                           (1.0f - std::exp(-kMaxStepS / kArmEaseTauS));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, step, m.pose().arm_left_deg);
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

static void test_mood_order_matches_protocol()
{
    const char* names[kMoodCount] = {"neutral", "happy", "sad", "surprised",
                                     "curious", "thinking", "sleepy", "excited"};
    for (int i = 0; i < kMoodCount; ++i) {
        proto::Emotion e;
        TEST_ASSERT_TRUE(proto::emotionFromString(names[i], e));
        TEST_ASSERT_EQUAL(i, static_cast<int>(e));
    }
}

// ---------------------------------------------------------------- BodyLayout

static void check_layout_sane(int32_t w, int32_t h)
{
    const BodyLayout l = makeLayout(w, h);
    TEST_ASSERT_EQUAL(h > w, l.portrait);
    // Everything on screen and below the status bar.
    TEST_ASSERT_TRUE(l.torso.x >= 0 && l.torso.right() <= w && l.torso.bottom() <= h);
    TEST_ASSERT_TRUE(l.torso.y >= kStatusBarHeight);
    TEST_ASSERT_TRUE(l.card.x >= 0 && l.card.right() <= w && l.card.bottom() <= h);
    TEST_ASSERT_TRUE(l.card.y >= kStatusBarHeight);
    TEST_ASSERT_TRUE(l.card.w > 200 && l.card.h > 150);
    // The heart sits inside the torso.
    TEST_ASSERT_TRUE(l.torso.contains(l.heart_center.x, l.heart_center.y));
    TEST_ASSERT_TRUE(l.heart_center.x - l.heart_radius >= l.torso.x);
    // The card never covers the figure.
    const bool overlap = l.card.x < l.torso.right() && l.torso.x < l.card.right() &&
                         l.card.y < l.torso.bottom() && l.torso.y < l.card.bottom();
    TEST_ASSERT_FALSE(overlap);
    // The highest arm any mood uses, and a horizontal arm, stay on screen.
    float highest = 0.0f;
    for (int mood = 0; mood < kMoodCount; ++mood) {
        const MoodTarget t = moodTarget(static_cast<Mood>(mood));
        highest = std::fmax(highest, std::fmax(t.arm_left_deg, t.arm_right_deg));
    }
    const Point up = armEnd(l.shoulder_left, highest, l.arm_length, true);
    TEST_ASSERT_TRUE(up.y - l.arm_width / 2 >= kStatusBarHeight);
    const Point out_l = armEnd(l.shoulder_left, 90.0f, l.arm_length, true);
    TEST_ASSERT_TRUE(out_l.x - l.arm_width / 2 >= 0);
    const Point out_r = armEnd(l.shoulder_right, 90.0f, l.arm_length, false);
    TEST_ASSERT_TRUE(out_r.x + l.arm_width / 2 <= l.body_area.right());
}

static void test_layout_landscape() { check_layout_sane(1024, 600); }
static void test_layout_portrait() { check_layout_sane(600, 1024); }

static void test_landscape_card_is_right_of_body_portrait_below()
{
    const BodyLayout land = makeLayout(1024, 600);
    TEST_ASSERT_TRUE(land.card.x >= land.torso.right());
    const BodyLayout port = makeLayout(600, 1024);
    TEST_ASSERT_TRUE(port.card.y >= port.torso.bottom());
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
    TEST_ASSERT_EQUAL(static_cast<int>(Region::Heart),
                      static_cast<int>(hitTest(l, l.heart_center.x, l.heart_center.y, false)));
    TEST_ASSERT_EQUAL(static_cast<int>(Region::Torso),
                      static_cast<int>(hitTest(l, l.torso.x + 2, l.torso.bottom() - 2, false)));
    const Point hand_l = armEnd(l.shoulder_left, 45.0f, l.arm_length, true);
    TEST_ASSERT_EQUAL(static_cast<int>(Region::ArmLeft), static_cast<int>(hitTest(l, hand_l.x, hand_l.y, false)));
    const Point hand_r = armEnd(l.shoulder_right, 45.0f, l.arm_length, false);
    TEST_ASSERT_EQUAL(static_cast<int>(Region::ArmRight), static_cast<int>(hitTest(l, hand_r.x, hand_r.y, false)));
    const int32_t cx = l.card.x + l.card.w / 2;
    const int32_t cy = l.card.y + l.card.h / 2;
    TEST_ASSERT_EQUAL(static_cast<int>(Region::Card), static_cast<int>(hitTest(l, cx, cy, true)));
    TEST_ASSERT_EQUAL(static_cast<int>(Region::None), static_cast<int>(hitTest(l, cx, cy, false)));
    TEST_ASSERT_EQUAL(static_cast<int>(Region::None), static_cast<int>(hitTest(l, 1023, 599, false)));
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
    TEST_ASSERT_TRUE((ledColors(LinkState::PiConnected, false).talk == Rgb{0, 255, 0}));
    TEST_ASSERT_TRUE((ledColors(LinkState::Joining, false).talk == ledColors(LinkState::WifiUp, false).talk));
    TEST_ASSERT_TRUE((ledColors(LinkState::SetupAp, false).privacy == ledColors(LinkState::SetupAp, false).talk));
    // Privacy turns key 2 red whatever the link does, and leaves key 1 alone.
    for (int s = 0; s <= static_cast<int>(LinkState::PiConnected); ++s) {
        const LedColors c = ledColors(static_cast<LinkState>(s), true);
        TEST_ASSERT_TRUE((c.privacy == Rgb{255, 0, 0}));
        TEST_ASSERT_TRUE((c.talk == statusColor(static_cast<LinkState>(s))));
    }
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
    RUN_TEST(test_mood_order_matches_protocol);
    RUN_TEST(test_layout_landscape);
    RUN_TEST(test_layout_portrait);
    RUN_TEST(test_landscape_card_is_right_of_body_portrait_below);
    RUN_TEST(test_arm_end_geometry);
    RUN_TEST(test_hit_test);
    RUN_TEST(test_region_order_matches_protocol);
    RUN_TEST(test_card_show_and_ttl);
    RUN_TEST(test_card_ttl_zero_stays);
    RUN_TEST(test_card_replace_restarts_ttl);
    RUN_TEST(test_card_clear_by_id);
    RUN_TEST(test_card_ttl_wraps);
    RUN_TEST(test_card_long_id_is_truncated);
    RUN_TEST(test_led_colors);
    return UNITY_END();
}
