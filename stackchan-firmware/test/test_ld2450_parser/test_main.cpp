// Host tests for the LD2450 byte-stream parser and radar helpers.
//   pio test -e native -f test_ld2450_parser
#include <unity.h>

#include <cstdint>
#include <vector>

#include "LD2450Parser.h"
#include "RadarAnalysis.h"

using namespace ld2450;
using Bytes = std::vector<uint8_t>;

namespace {

struct T {
    int16_t x, y, speed;
    uint16_t res;
};

uint16_t encodeSM(int16_t v)
{
    return v >= 0 ? static_cast<uint16_t>(v | 0x8000) : static_cast<uint16_t>(-v);
}

void put16(Bytes& b, uint16_t v)
{
    b.push_back(v & 0xFF);
    b.push_back(v >> 8);
}

// Build a frame; a nullptr slot is an empty (all-zero) target.
Bytes frame(const T* t0 = nullptr, const T* t1 = nullptr, const T* t2 = nullptr)
{
    Bytes b = {0xAA, 0xFF, 0x03, 0x00};
    for (const T* t : {t0, t1, t2}) {
        if (t == nullptr) {
            for (int i = 0; i < 8; ++i) b.push_back(0);
            continue;
        }
        put16(b, encodeSM(t->x));
        put16(b, encodeSM(t->y));
        put16(b, encodeSM(t->speed));
        put16(b, t->res);
    }
    b.push_back(0x55);
    b.push_back(0xCC);
    return b;
}

Bytes cat(std::initializer_list<Bytes> parts)
{
    Bytes out;
    for (const auto& p : parts) out.insert(out.end(), p.begin(), p.end());
    return out;
}

const T kA{-420, 1830, 4, 360};
const T kB{250, 900, -12, 320};
const T kC{1200, 3100, 0, 360};

}  // namespace

void setUp() {}
void tearDown() {}

void test_decode_sign_magnitude()
{
    TEST_ASSERT_EQUAL_INT16(420, decodeSignMagnitude(0x8000 | 420));
    TEST_ASSERT_EQUAL_INT16(-420, decodeSignMagnitude(420));
    TEST_ASSERT_EQUAL_INT16(0, decodeSignMagnitude(0x8000));
    TEST_ASSERT_EQUAL_INT16(32767, decodeSignMagnitude(0xFFFF));
    TEST_ASSERT_EQUAL_INT16(-32767, decodeSignMagnitude(0x7FFF));
}

void test_single_valid_frame()
{
    LD2450Parser p;
    Bytes f = frame(&kA);
    TEST_ASSERT_EQUAL_size_t(30, f.size());
    TEST_ASSERT_EQUAL_size_t(1, p.feed(f.data(), f.size()));
    TEST_ASSERT_EQUAL_UINT32(1, p.stats().valid_frames);
    TEST_ASSERT_EQUAL_UINT32(0, p.stats().invalid_frames);
    TEST_ASSERT_EQUAL_UINT32(0, p.stats().resync_count);
    TEST_ASSERT_EQUAL_UINT32(30, p.stats().bytes_received);
    TEST_ASSERT_EQUAL_UINT8(1, p.lastFrame().count());
}

void test_fragmented_byte_by_byte()
{
    LD2450Parser p;
    Bytes f = frame(&kA, &kB);
    for (size_t i = 0; i + 1 < f.size(); ++i) {
        TEST_ASSERT_FALSE(p.push(f[i]));
    }
    TEST_ASSERT_TRUE(p.push(f.back()));
    TEST_ASSERT_EQUAL_UINT8(2, p.lastFrame().count());
    TEST_ASSERT_EQUAL_INT16(250, p.lastFrame().targets[1].x_mm);
}

void test_multiple_frames_in_one_buffer()
{
    LD2450Parser p;
    Bytes buf = cat({frame(&kA), frame(&kB), frame(&kC)});
    TEST_ASSERT_EQUAL_size_t(3, p.feed(buf.data(), buf.size()));
    TEST_ASSERT_EQUAL_UINT32(3, p.stats().valid_frames);
    TEST_ASSERT_EQUAL_INT16(1200, p.lastFrame().targets[0].x_mm);
}

void test_leading_garbage()
{
    LD2450Parser p;
    Bytes buf = cat({{0x00, 0x13, 0x55, 0xCC, 0xFF, 0x03}, frame(&kA)});
    TEST_ASSERT_EQUAL_size_t(1, p.feed(buf.data(), buf.size()));
    TEST_ASSERT_EQUAL_UINT32(1, p.stats().resync_count);
    TEST_ASSERT_EQUAL_INT16(-420, p.lastFrame().targets[0].x_mm);
}

void test_inter_frame_garbage()
{
    LD2450Parser p;
    Bytes buf = cat({frame(&kA), {0x12, 0x34, 0xAA, 0x00, 0x99}, frame(&kB)});
    TEST_ASSERT_EQUAL_size_t(2, p.feed(buf.data(), buf.size()));
    TEST_ASSERT_EQUAL_UINT32(1, p.stats().resync_count);
    TEST_ASSERT_EQUAL_UINT32(0, p.stats().invalid_frames);
    TEST_ASSERT_EQUAL_INT16(250, p.lastFrame().targets[0].x_mm);
}

void test_repeated_header_byte()
{
    LD2450Parser p;
    Bytes buf = cat({{0xAA, 0xAA}, frame(&kA)});
    TEST_ASSERT_EQUAL_size_t(1, p.feed(buf.data(), buf.size()));
}

void test_corrupt_footer()
{
    LD2450Parser p;
    Bytes bad = frame(&kA);
    bad[28]   = 0x00;
    Bytes buf = cat({bad, frame(&kB)});
    TEST_ASSERT_EQUAL_size_t(1, p.feed(buf.data(), buf.size()));
    TEST_ASSERT_EQUAL_UINT32(1, p.stats().invalid_frames);
    TEST_ASSERT_EQUAL_UINT32(1, p.stats().valid_frames);
    TEST_ASSERT_EQUAL_INT16(250, p.lastFrame().targets[0].x_mm);
}

void test_truncated_frame()
{
    // First frame is cut after 15 bytes; the next complete frame must still decode.
    LD2450Parser p;
    Bytes first = frame(&kA);
    first.resize(15);
    Bytes buf = cat({first, frame(&kB)});
    TEST_ASSERT_EQUAL_size_t(1, p.feed(buf.data(), buf.size()));
    TEST_ASSERT_EQUAL_UINT32(1, p.stats().invalid_frames);
    TEST_ASSERT_EQUAL_INT16(250, p.lastFrame().targets[0].x_mm);
}

void test_recovery_after_corrupt_data()
{
    LD2450Parser p;
    Bytes noise = {0xAA, 0xFF, 0x03, 0x01, 0xAA, 0xFF, 0x7E, 0x55, 0xCC, 0xAA};
    Bytes buf   = cat({frame(&kA), noise, frame(&kB), frame(&kC)});
    TEST_ASSERT_EQUAL_size_t(3, p.feed(buf.data(), buf.size()));
    TEST_ASSERT_EQUAL_INT16(1200, p.lastFrame().targets[0].x_mm);
    TEST_ASSERT_TRUE(p.stats().resync_count >= 1);

    // After a long run of garbage the parser keeps working.
    LD2450Parser q;
    Bytes junk(500, 0x5A);
    Bytes buf2 = cat({junk, frame(&kC)});
    TEST_ASSERT_EQUAL_size_t(1, q.feed(buf2.data(), buf2.size()));
}

void test_positive_coordinates()
{
    LD2450Parser p;
    const T t{1500, 2500, 30, 360};
    Bytes f = frame(&t);
    p.feed(f.data(), f.size());
    const Target& d = p.lastFrame().targets[0];
    TEST_ASSERT_TRUE(d.valid);
    TEST_ASSERT_EQUAL_INT16(1500, d.x_mm);
    TEST_ASSERT_EQUAL_INT16(2500, d.y_mm);
    TEST_ASSERT_EQUAL_INT16(30, d.speed_cm_s);
    TEST_ASSERT_EQUAL_UINT16(360, d.resolution_mm);
}

void test_negative_coordinates()
{
    LD2450Parser p;
    const T t{-1500, 800, -25, 320};
    Bytes f = frame(&t);
    p.feed(f.data(), f.size());
    const Target& d = p.lastFrame().targets[0];
    TEST_ASSERT_EQUAL_INT16(-1500, d.x_mm);
    TEST_ASSERT_EQUAL_INT16(800, d.y_mm);
    TEST_ASSERT_EQUAL_INT16(-25, d.speed_cm_s);
}

void test_empty_targets()
{
    LD2450Parser p;
    Bytes f = frame();
    TEST_ASSERT_EQUAL_size_t(1, p.feed(f.data(), f.size()));
    TEST_ASSERT_EQUAL_UINT8(0, p.lastFrame().count());
    for (const auto& t : p.lastFrame().targets) TEST_ASSERT_FALSE(t.valid);
}

void test_all_three_targets()
{
    LD2450Parser p;
    Bytes f = frame(&kA, &kB, &kC);
    p.feed(f.data(), f.size());
    const Frame& fr = p.lastFrame();
    TEST_ASSERT_EQUAL_UINT8(3, fr.count());
    TEST_ASSERT_EQUAL_INT16(-420, fr.targets[0].x_mm);
    TEST_ASSERT_EQUAL_INT16(1830, fr.targets[0].y_mm);
    TEST_ASSERT_EQUAL_INT16(-12, fr.targets[1].speed_cm_s);
    TEST_ASSERT_EQUAL_INT16(3100, fr.targets[2].y_mm);
}

void test_target_slot_cleared_on_next_frame()
{
    LD2450Parser p;
    Bytes buf = cat({frame(&kA, &kB, &kC), frame(&kA)});
    p.feed(buf.data(), buf.size());
    TEST_ASSERT_EQUAL_UINT8(1, p.lastFrame().count());
    TEST_ASSERT_FALSE(p.lastFrame().targets[2].valid);
}

void test_select_nearest()
{
    Frame f;
    TEST_ASSERT_EQUAL_INT(-1, selectNearest(f));
    f.targets[0] = {true, 1200, 3100, 0, 360};
    f.targets[2] = {true, -300, 900, 0, 360};
    TEST_ASSERT_EQUAL_INT(2, selectNearest(f));
}

void test_classify_status()
{
    TEST_ASSERT_EQUAL(RadarStatus::NoData, classifyStatus(0, 0, 500));
    TEST_ASSERT_EQUAL(RadarStatus::Ok, classifyStatus(10, 100, 500));
    TEST_ASSERT_EQUAL(RadarStatus::Stale, classifyStatus(10, 900, 500));
    TEST_ASSERT_EQUAL_STRING("STALE", toString(RadarStatus::Stale));
}

void test_frame_rate_meter()
{
    FrameRateMeter m(1000);
    m.update(0);
    for (int i = 0; i < 10; ++i) m.onFrame();
    m.update(500);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.hz());
    m.update(1000);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.0f, m.hz());
    m.update(2000);  // no frames in the next window
    TEST_ASSERT_EQUAL_FLOAT(0.0f, m.hz());
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_decode_sign_magnitude);
    RUN_TEST(test_single_valid_frame);
    RUN_TEST(test_fragmented_byte_by_byte);
    RUN_TEST(test_multiple_frames_in_one_buffer);
    RUN_TEST(test_leading_garbage);
    RUN_TEST(test_inter_frame_garbage);
    RUN_TEST(test_repeated_header_byte);
    RUN_TEST(test_corrupt_footer);
    RUN_TEST(test_truncated_frame);
    RUN_TEST(test_recovery_after_corrupt_data);
    RUN_TEST(test_positive_coordinates);
    RUN_TEST(test_negative_coordinates);
    RUN_TEST(test_empty_targets);
    RUN_TEST(test_all_three_targets);
    RUN_TEST(test_target_slot_cleared_on_next_frame);
    RUN_TEST(test_select_nearest);
    RUN_TEST(test_classify_status);
    RUN_TEST(test_frame_rate_meter);
    return UNITY_END();
}
