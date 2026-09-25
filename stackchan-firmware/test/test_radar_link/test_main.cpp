// RadarLink: the UDP link that carries LD2450 frames from the body display to
// the head (shared/firmware/RadarLink). pio test -e native -f test_radar_link
#include <unity.h>

#include <cstring>

#include "LD2450Parser.h"
#include "RadarLink.h"

using namespace radarlink;

void setUp() {}
void tearDown() {}

// A valid LD2450 frame: one target at x=+100 mm, y=+1500 mm.
static void makeFrame(uint8_t f[30])
{
    const uint8_t frame[30] = {0xAA, 0xFF, 0x03, 0x00, 0x64, 0x80, 0xDC, 0x85, 0x00, 0x00, 0x68, 0x01,
                               0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,
                               0,    0,    0,    0,    0x55, 0xCC};
    std::memcpy(f, frame, 30);
}

static void test_frame_round_trip()
{
    uint8_t f[30];
    makeFrame(f);
    uint8_t dgram[kFrameDatagramSize];
    TEST_ASSERT_EQUAL(kFrameDatagramSize, encodeFrame(dgram, sizeof(dgram), 0x01020304u, f));
    TEST_ASSERT_EQUAL_MEMORY("LD24", dgram, 4);
    uint32_t seq = 0;
    const uint8_t* out = nullptr;
    TEST_ASSERT_TRUE(decodeFrame(dgram, sizeof(dgram), seq, out));
    TEST_ASSERT_EQUAL_HEX32(0x01020304u, seq);
    TEST_ASSERT_EQUAL_MEMORY(f, out, 30);
}

static void test_forwarded_frame_parses_like_the_uart()
{
    // The head feeds the forwarded bytes to the same parser as before.
    uint8_t f[30];
    makeFrame(f);
    uint8_t dgram[kFrameDatagramSize];
    encodeFrame(dgram, sizeof(dgram), 7, f);
    uint32_t seq;
    const uint8_t* frame;
    TEST_ASSERT_TRUE(decodeFrame(dgram, sizeof(dgram), seq, frame));
    ld2450::LD2450Parser p;
    TEST_ASSERT_EQUAL(1, p.feed(frame, kFrameBytes));
    TEST_ASSERT_EQUAL(1, p.lastFrame().count());
    TEST_ASSERT_EQUAL(100, p.lastFrame().targets[0].x_mm);
    TEST_ASSERT_EQUAL(1500, p.lastFrame().targets[0].y_mm);
    TEST_ASSERT_EQUAL_MEMORY(f, p.lastRawFrame(), 30);  // what the body forwards
}

static void test_bad_frames_rejected()
{
    uint8_t f[30];
    makeFrame(f);
    uint8_t d[kFrameDatagramSize + 1];
    encodeFrame(d, sizeof(d), 1, f);
    uint32_t seq;
    const uint8_t* frame;
    TEST_ASSERT_FALSE(decodeFrame(d, kFrameDatagramSize - 1, seq, frame));  // short
    TEST_ASSERT_FALSE(decodeFrame(d, kFrameDatagramSize + 1, seq, frame));  // long
    d[0] = 'X';
    TEST_ASSERT_FALSE(decodeFrame(d, kFrameDatagramSize, seq, frame));      // tag
    encodeFrame(d, sizeof(d), 1, f);
    d[kFrameDatagramSize - 1] = 0x00;
    TEST_ASSERT_FALSE(decodeFrame(d, kFrameDatagramSize, seq, frame));      // LD2450 footer
    TEST_ASSERT_EQUAL(0, encodeFrame(d, kFrameDatagramSize - 1, 1, f));     // no room
}

static void test_subscribe_round_trip()
{
    uint8_t d[kSubscribeMaxSize];
    const size_t n = encodeSubscribe(d, sizeof(d), 8767, "stackchan-d4d44d");
    TEST_ASSERT_EQUAL(4 + 2 + 1 + 16, n);
    uint16_t port = 0;
    char id[24];
    TEST_ASSERT_TRUE(decodeSubscribe(d, n, port, id, sizeof(id)));
    TEST_ASSERT_EQUAL(8767, port);
    TEST_ASSERT_EQUAL_STRING("stackchan-d4d44d", id);
}

static void test_subscribe_rejects_garbage()
{
    uint8_t d[kSubscribeMaxSize];
    size_t n = encodeSubscribe(d, sizeof(d), 8767, "head");
    uint16_t port;
    char id[8];
    TEST_ASSERT_FALSE(decodeSubscribe(d, n - 1, port, id, sizeof(id)));  // id length mismatch
    d[4] = 0;
    d[5] = 0;
    TEST_ASSERT_FALSE(decodeSubscribe(d, n, port, id, sizeof(id)));      // port 0
    n = encodeSubscribe(d, sizeof(d), 1, "this-device-id-is-far-too-long-for-the-link");
    TEST_ASSERT_EQUAL(4 + 2 + 1 + kIdMax, n);                             // truncated, still valid
    TEST_ASSERT_TRUE(decodeSubscribe(d, n, port, id, sizeof(id)));
    TEST_ASSERT_EQUAL(7, std::strlen(id));                                // and truncated to id_cap
    const uint8_t frame_tag[] = {'L', 'D', '2', '4', 1, 0, 0};
    TEST_ASSERT_FALSE(decodeSubscribe(frame_tag, sizeof(frame_tag), port, id, sizeof(id)));
}

static void test_seq_tracker()
{
    SeqTracker t;
    t.onPacket(100);  // first packet: no loss counted
    t.onPacket(101);
    t.onPacket(104);  // 102, 103 lost
    TEST_ASSERT_EQUAL(3, t.received());
    TEST_ASSERT_EQUAL(2, t.lost());
    t.onPacket(103);  // late: overtaken
    TEST_ASSERT_TRUE(t.lastWasLate());
    TEST_ASSERT_EQUAL(1, t.late());
    TEST_ASSERT_EQUAL(3, t.received());
    t.onPacket(105);
    TEST_ASSERT_FALSE(t.lastWasLate());
    t.onPacket(0);    // body restarted
    TEST_ASSERT_EQUAL(1, t.restarts());
    t.onPacket(1);
    TEST_ASSERT_EQUAL(2, t.lost());
    TEST_ASSERT_EQUAL(6, t.received());
}

static void test_seq_tracker_wraps()
{
    SeqTracker t;
    t.onPacket(0xFFFFFFFEu);
    t.onPacket(0xFFFFFFFFu);
    t.onPacket(0);
    t.onPacket(1);
    TEST_ASSERT_EQUAL(0, t.lost());
    TEST_ASSERT_EQUAL(0, t.restarts());
    TEST_ASSERT_EQUAL(4, t.received());
}

static void test_subscription_expires()
{
    Subscription s;
    TEST_ASSERT_FALSE(s.active(0));
    s.onSubscribe(0x2F0AA8C0u, 8767, "stackchan-d4d44d", 1000);
    TEST_ASSERT_TRUE(s.active(1000 + kSubscriptionTtlMs - 1));
    TEST_ASSERT_FALSE(s.active(1000 + kSubscriptionTtlMs));
    s.onSubscribe(0x2F0AA8C0u, 8767, "stackchan-d4d44d", 0xFFFFFF00u);
    TEST_ASSERT_TRUE(s.active(0x00000100u));  // across the millis() wrap
    TEST_ASSERT_EQUAL(8767, s.port());
    TEST_ASSERT_EQUAL_STRING("stackchan-d4d44d", s.deviceId());
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_frame_round_trip);
    RUN_TEST(test_forwarded_frame_parses_like_the_uart);
    RUN_TEST(test_bad_frames_rejected);
    RUN_TEST(test_subscribe_round_trip);
    RUN_TEST(test_subscribe_rejects_garbage);
    RUN_TEST(test_seq_tracker);
    RUN_TEST(test_seq_tracker_wraps);
    RUN_TEST(test_subscription_expires);
    return UNITY_END();
}
