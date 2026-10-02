// SpatialAttention: who the head attends to, with the LD2450's quirks
// (dropouts for people who stand still, steady ghosts) as seen on the unit.
#include <unity.h>

#include <cmath>
#include <initializer_list>

#include "SpatialAttention.h"

using namespace attention;

void setUp() {}
void tearDown() {}

namespace {
constexpr uint32_t kFrameMs = 90;  // ~11 Hz

struct Sim {
    SpatialAttention att;
    uint32_t now = 1000;

    void frame(std::initializer_list<Detection> dets)
    {
        Detection d[3];
        size_t n = 0;
        for (const Detection& x : dets) {
            if (n < 3) d[n++] = x;
        }
        att.update(now, d, n);
        now += kFrameMs;
    }
    // `ms` of frames, each built by `make(t_ms since the start of this run)`.
    template <typename F>
    void run(uint32_t ms, F make)
    {
        for (uint32_t t = 0; t < ms; t += kFrameMs) {
            Detection d[3];
            const size_t n = make(t, d);
            att.update(now, d, n);
            now += kFrameMs;
        }
    }
    const Output& out() const { return att.output(); }
};

Detection at(float x, float y, int8_t slot = 0)
{
    return {static_cast<int16_t>(x), static_cast<int16_t>(y), slot};
}
}  // namespace

void test_nobody_is_no_target()
{
    Sim s;
    s.run(2000, [](uint32_t, Detection*) { return size_t{0}; });
    TEST_ASSERT_EQUAL(State::NoTarget, s.out().state);
    TEST_ASSERT_FALSE(s.out().has_target);
}

void test_walking_person_is_followed_smoothly()
{
    Sim s;
    // Walks from the robot's left to its right at 0.5 m/s, 1.5 m away.
    s.run(4000, [](uint32_t t, Detection* d) {
        d[0] = at(-1000.0f + 0.5f * t, 1500.0f);
        return size_t{1};
    });
    TEST_ASSERT_EQUAL(State::Following, s.out().state);
    TEST_ASSERT_TRUE(s.out().has_target);
    // Close to where the person is now (slightly ahead: prediction), not lagging far behind.
    const float truth = -1000.0f + 0.5f * 4000.0f;
    TEST_ASSERT_FLOAT_WITHIN(200.0f, truth, s.out().x_mm);
    TEST_ASSERT_FLOAT_WITHIN(100.0f, 1500.0f, s.out().y_mm);
    TEST_ASSERT_FLOAT_WITHIN(150.0f, 500.0f, s.out().vx_mm_s);
    TEST_ASSERT_EQUAL_UINT8(1, s.out().tracks);
}

void test_single_frame_does_not_acquire()
{
    Sim s;
    s.frame({at(0, 1000)});
    TEST_ASSERT_FALSE(s.out().has_target);  // needs confirm_hits
    s.frame({});
    s.frame({});
    TEST_ASSERT_FALSE(s.out().has_target);
}

void test_standing_still_with_dropouts_coasts()
{
    Sim s;
    s.run(1500, [](uint32_t t, Detection* d) {  // arrives
        d[0] = at(-600.0f + 0.4f * t, 1200.0f);
        return size_t{1};
    });
    const uint8_t id = s.out().track_id;
    // Stands still; the radar drops them for 2 s out of every 2.5 s.
    s.run(10000, [](uint32_t t, Detection* d) {
        if (t % 2500 < 500) {
            d[0] = at(0, 1200);
            return size_t{1};
        }
        return size_t{0};
    });
    TEST_ASSERT_TRUE(s.out().has_target);
    TEST_ASSERT_EQUAL_UINT8(id, s.out().track_id);  // the same person all along
    TEST_ASSERT_FLOAT_WITHIN(150.0f, 0.0f, s.out().x_mm);  // and the gaze stays on them
    TEST_ASSERT_TRUE(s.out().state == State::TemporarilyLost || s.out().state == State::Following ||
                     s.out().state == State::Reacquiring);
}

void test_gone_then_released_then_no_target()
{
    Sim s;
    s.run(2000, [](uint32_t t, Detection* d) {
        d[0] = at(-300.0f + 0.3f * t, 1000.0f);
        return size_t{1};
    });
    const float last_x = s.out().x_mm;
    s.run(1000, [](uint32_t, Detection*) { return size_t{0}; });
    TEST_ASSERT_EQUAL(State::TemporarilyLost, s.out().state);
    s.run(3000, [](uint32_t, Detection*) { return size_t{0}; });
    TEST_ASSERT_EQUAL(State::Released, s.out().state);
    TEST_ASSERT_TRUE(s.out().has_target);                    // still looking where they were
    TEST_ASSERT_FLOAT_WITHIN(250.0f, last_x, s.out().x_mm);
    s.run(11000, [](uint32_t, Detection*) { return size_t{0}; });
    TEST_ASSERT_EQUAL(State::NoTarget, s.out().state);
    TEST_ASSERT_FALSE(s.out().has_target);
    // Someone comes back.
    s.run(1500, [](uint32_t t, Detection* d) {
        d[0] = at(500.0f - 0.2f * t, 1300.0f);
        return size_t{1};
    });
    TEST_ASSERT_EQUAL(State::Following, s.out().state);
}

void test_steady_ghost_is_never_chosen_when_the_person_leaves()
{
    Sim s;
    // A person at 1 m moving a little, and a reflection at (1650, 2600) that never moves.
    s.run(40000, [](uint32_t t, Detection* d) {
        d[0] = at(300.0f * std::sin(t / 1500.0f), 1000.0f, 0);
        d[1] = at(1650.0f + (t % 180 < 90 ? 15.0f : -15.0f), 2600.0f, 1);
        return size_t{2};
    });
    TEST_ASSERT_TRUE(s.out().has_target);
    TEST_ASSERT_FLOAT_WITHIN(400.0f, 0.0f, s.out().x_mm);  // the person, not the ghost
    TEST_ASSERT_TRUE(s.out().ghosts >= 1);
    // The person leaves; only the ghost remains.
    s.run(20000, [](uint32_t t, Detection* d) {
        d[0] = at(1650.0f + (t % 180 < 90 ? 15.0f : -15.0f), 2600.0f, 0);
        return size_t{1};
    });
    TEST_ASSERT_EQUAL(State::NoTarget, s.out().state);  // released, then nobody: not the ghost
    // The ghost flickers away and comes back at its spot: still ignored at once.
    s.run(5000, [](uint32_t, Detection*) { return size_t{0}; });
    s.run(3000, [](uint32_t, Detection* d) {
        d[0] = at(1660, 2590, 2);
        return size_t{1};
    });
    TEST_ASSERT_EQUAL(State::NoTarget, s.out().state);
}

void test_person_sitting_still_from_the_start_stays_followed()
{
    Sim s;
    // Tracking starts with someone already at the desk, barely moving (the unit: ~15 cm in 36 s).
    s.run(120000, [](uint32_t t, Detection* d) {
        d[0] = at(-130.0f + 40.0f * std::sin(t / 4000.0f), 800.0f + 20.0f * std::sin(t / 2500.0f));
        return size_t{1};
    });
    TEST_ASSERT_EQUAL(State::Following, s.out().state);
    TEST_ASSERT_EQUAL_UINT8(0, s.out().ghosts);
}

void test_nearer_person_takes_over_after_the_hold_only()
{
    Sim s;
    s.run(2000, [](uint32_t t, Detection* d) {
        d[0] = at(-400.0f + 0.1f * t, 1500.0f, 0);
        return size_t{1};
    });
    const uint8_t first = s.out().track_id;
    // A second person walks in and stops 0.9 m away (0.6 m nearer).
    s.run(360, [](uint32_t t, Detection* d) {
        d[0] = at(-200, 1500, 0);
        d[1] = at(600.0f - 0.5f * t, 850.0f, 1);
        return size_t{2};
    });
    TEST_ASSERT_EQUAL_UINT8(first, s.out().track_id);  // not on the first frames
    s.run(1500, [](uint32_t, Detection* d) {
        d[0] = at(-200, 1500, 0);
        d[1] = at(420, 850, 1);
        return size_t{2};
    });
    TEST_ASSERT_NOT_EQUAL(first, s.out().track_id);
    TEST_ASSERT_FLOAT_WITHIN(150.0f, 420.0f, s.out().x_mm);
    TEST_ASSERT_EQUAL_INT8(1, s.out().slot);
}

void test_two_at_the_same_distance_do_not_ping_pong()
{
    Sim s;
    s.run(1500, [](uint32_t t, Detection* d) {
        d[0] = at(-500.0f, 1300.0f - 0.2f * t, 0);
        return size_t{1};
    });
    const uint8_t first = s.out().track_id;
    int switches = 0;
    uint8_t last = first;
    // A second person at about the same range; both sway +/- 8 cm in range, out of phase.
    for (int i = 0; i < 300; ++i) {
        const float sway = 80.0f * std::sin(i / 6.0f);
        s.frame({at(-500, 1000.0f + sway, 0), at(500, 1000.0f - sway, 1)});
        if (s.out().track_id != last) {
            ++switches;
            last = s.out().track_id;
        }
    }
    TEST_ASSERT_EQUAL_INT(0, switches);
    TEST_ASSERT_EQUAL_UINT8(first, s.out().track_id);
}

void test_crossing_people_keep_their_tracks()
{
    Sim s;
    // A (target, nearer) walks right; B, further back, walks left; they cross in x.
    s.run(5000, [](uint32_t t, Detection* d) {
        d[0] = at(-800.0f + 0.32f * t, 1000.0f, 0);
        d[1] = at(800.0f - 0.32f * t, 1900.0f, 1);
        return size_t{2};
    });
    TEST_ASSERT_TRUE(s.out().has_target);
    TEST_ASSERT_FLOAT_WITHIN(150.0f, 1000.0f, s.out().y_mm);      // still the near one
    TEST_ASSERT_FLOAT_WITHIN(250.0f, -800.0f + 0.32f * 5000.0f, s.out().x_mm);
    TEST_ASSERT_EQUAL_UINT8(2, s.out().tracks);
}

void test_jitter_keeps_the_output_calm()
{
    Sim s;
    s.run(1500, [](uint32_t t, Detection* d) {
        d[0] = at(-300.0f + 0.2f * t, 1000.0f);
        return size_t{1};
    });
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < 200; ++i) {
        const float jitter = (i * 7919 % 200) - 100.0f;  // +/- 10 cm, pseudo-random
        s.frame({at(jitter, 1000.0f + (i * 104729 % 200) - 100.0f)});
        if (i > 20) {
            lo = std::fmin(lo, s.out().x_mm);
            hi = std::fmax(hi, s.out().x_mm);
        }
    }
    TEST_ASSERT_TRUE(hi - lo < 260.0f);  // the filter keeps most of the jitter out
    TEST_ASSERT_EQUAL(State::Following, s.out().state);
}

void test_tick_without_frames_times_out()
{
    Sim s;
    s.run(1500, [](uint32_t t, Detection* d) {
        d[0] = at(-200.0f + 0.2f * t, 1000.0f);
        return size_t{1};
    });
    // The radar link dies: no frames at all, only tick().
    for (int i = 0; i < 60; ++i) {
        s.now += 100;
        s.att.tick(s.now);
    }
    TEST_ASSERT_EQUAL(State::Released, s.out().state);
    TEST_ASSERT_EQUAL_STRING("released", toString(s.out().state));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_nobody_is_no_target);
    RUN_TEST(test_walking_person_is_followed_smoothly);
    RUN_TEST(test_single_frame_does_not_acquire);
    RUN_TEST(test_standing_still_with_dropouts_coasts);
    RUN_TEST(test_gone_then_released_then_no_target);
    RUN_TEST(test_steady_ghost_is_never_chosen_when_the_person_leaves);
    RUN_TEST(test_person_sitting_still_from_the_start_stays_followed);
    RUN_TEST(test_nearer_person_takes_over_after_the_hold_only);
    RUN_TEST(test_two_at_the_same_distance_do_not_ping_pong);
    RUN_TEST(test_crossing_people_keep_their_tracks);
    RUN_TEST(test_jitter_keeps_the_output_calm);
    RUN_TEST(test_tick_without_frames_times_out);
    return UNITY_END();
}
