// IdleBehaviour: awake -> drowsy -> asleep, and waking up on any interaction.
#include <unity.h>

#include "IdleBehaviour.h"

using namespace face;

void setUp() {}
void tearDown() {}

namespace {
IdleConfig quick()
{
    IdleConfig c;
    c.drowsy_after_ms = 10000;
    c.asleep_after_ms = 30000;
    c.drowsy_ramp_ms  = 5000;
    c.waking_ms       = 1000;
    c.breath_ms       = 4000;
    return c;
}
void run(IdleBehaviour& b, uint32_t& now, uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 50) {
        now += 50;
        b.update(now);
    }
}
}  // namespace

void test_stays_awake_while_people_interact()
{
    IdleBehaviour b(quick());
    uint32_t now = 1000;
    for (int i = 0; i < 20; ++i) {
        run(b, now, 8000);
        b.interact(now);
    }
    TEST_ASSERT_EQUAL(IdleState::Awake, b.state());
    TEST_ASSERT_EQUAL_FLOAT(0.0f, b.sleepiness());
}

void test_drowsy_then_asleep()
{
    IdleBehaviour b(quick());
    uint32_t now = 0;
    run(b, now, 10500);
    TEST_ASSERT_EQUAL(IdleState::Drowsy, b.state());
    TEST_ASSERT_TRUE(b.sleepiness() < 0.2f);  // sets in slowly
    run(b, now, 6000);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.7f, b.sleepiness());
    TEST_ASSERT_EQUAL_FLOAT(0.0f, b.sleepClosure());
    run(b, now, 14000);
    TEST_ASSERT_EQUAL(IdleState::Asleep, b.state());
    TEST_ASSERT_EQUAL_FLOAT(1.0f, b.sleepiness());
    // The lids breathe between nearly shut and a crack open.
    float lo = 2.0f, hi = -1.0f;
    for (int i = 0; i < 100; ++i) {
        run(b, now, 50);
        lo = b.sleepClosure() < lo ? b.sleepClosure() : lo;
        hi = b.sleepClosure() > hi ? b.sleepClosure() : hi;
    }
    TEST_ASSERT_TRUE(lo < 0.6f && hi > 0.9f && hi <= 1.0f);
}

void test_waking_up_and_back_to_awake()
{
    IdleBehaviour b(quick());
    uint32_t now = 0;
    run(b, now, 40000);
    TEST_ASSERT_EQUAL(IdleState::Asleep, b.state());
    b.interact(now);
    TEST_ASSERT_EQUAL(IdleState::Waking, b.state());
    TEST_ASSERT_TRUE(b.takeWakeUp());
    TEST_ASSERT_FALSE(b.takeWakeUp());  // once
    run(b, now, 200);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, b.sleepiness());  // eyes open at once
    TEST_ASSERT_EQUAL_FLOAT(0.0f, b.sleepClosure());
    TEST_ASSERT_FALSE(b.takeAwake());
    run(b, now, 1000);
    TEST_ASSERT_EQUAL(IdleState::Awake, b.state());
    TEST_ASSERT_TRUE(b.takeAwake());
    // And the timers start over (from the interaction: 1.2 s ago).
    run(b, now, 8000);
    TEST_ASSERT_EQUAL(IdleState::Awake, b.state());
}

void test_interaction_while_awake_is_not_a_wake_up()
{
    IdleBehaviour b(quick());
    uint32_t now = 0;
    run(b, now, 3000);
    b.interact(now);
    TEST_ASSERT_FALSE(b.takeWakeUp());
    TEST_ASSERT_EQUAL(IdleState::Awake, b.state());
}

void test_sleep_now_and_clock_wrap()
{
    IdleBehaviour b(quick());
    uint32_t now = UINT32_MAX - 2000;  // millis() wraps after ~49 days
    b.update(now);
    b.sleepNow(now);
    run(b, now, 5000);
    TEST_ASSERT_EQUAL(IdleState::Asleep, b.state());
    b.interact(now);
    TEST_ASSERT_EQUAL(IdleState::Waking, b.state());
    TEST_ASSERT_EQUAL_STRING("waking", toString(b.state()));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_stays_awake_while_people_interact);
    RUN_TEST(test_drowsy_then_asleep);
    RUN_TEST(test_waking_up_and_back_to_awake);
    RUN_TEST(test_interaction_while_awake_is_not_a_wake_up);
    RUN_TEST(test_sleep_now_and_clock_wrap);
    return UNITY_END();
}
