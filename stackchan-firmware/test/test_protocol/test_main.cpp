// Host tests for the WebSocket protocol encoder/decoder.
//   pio test -e native -f test_protocol
#include <ArduinoJson.h>
#include <unity.h>

#include <cstring>

#include "Protocol.h"

using namespace proto;

namespace {

ParseResult parseStr(const char* s, Inbound& in)
{
    return parse(s, std::strlen(s), in);
}

JsonDocument reparse(const char* buf)
{
    JsonDocument doc;
    TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(doc, buf).code());
    return doc;
}

}  // namespace

void setUp() {}
void tearDown() {}

void test_parse_look()
{
    Inbound in;
    TEST_ASSERT_EQUAL(ParseResult::Ok, parseStr(R"({"v":1,"type":"look","seq":7,"t_ms":100,"x":-0.35,"y":0.1})", in));
    TEST_ASSERT_EQUAL(InType::Look, in.type);
    TEST_ASSERT_TRUE(in.valid);
    TEST_ASSERT_FLOAT_WITHIN(1e-6, -0.35f, in.x);
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 0.1f, in.y);
    TEST_ASSERT_EQUAL_UINT32(7, in.seq);
    TEST_ASSERT_FALSE(in.hasRequestId());
}

void test_parse_look_missing_field_is_invalid()
{
    Inbound in;
    TEST_ASSERT_EQUAL(ParseResult::Ok, parseStr(R"({"v":1,"type":"look","x":0.2})", in));
    TEST_ASSERT_EQUAL(InType::Look, in.type);
    TEST_ASSERT_FALSE(in.valid);
}

void test_parse_head_with_request_id_and_speed_clamp()
{
    Inbound in;
    parseStr(R"({"v":1,"type":"head","yaw_deg":15.0,"pitch_deg":8,"speed":3,"request_id":"cli-4"})", in);
    TEST_ASSERT_EQUAL(InType::Head, in.type);
    TEST_ASSERT_TRUE(in.valid);
    TEST_ASSERT_EQUAL_FLOAT(15.0f, in.yaw_deg);
    TEST_ASSERT_EQUAL_FLOAT(8.0f, in.pitch_deg);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, in.speed);
    TEST_ASSERT_EQUAL_STRING("cli-4", in.request_id);
}

void test_parse_head_default_speed()
{
    Inbound in;
    parseStr(R"({"v":1,"type":"head","yaw_deg":-5,"pitch_deg":2})", in);
    TEST_ASSERT_EQUAL_FLOAT(0.5f, in.speed);
}

void test_unknown_fields_ignored()
{
    Inbound in;
    TEST_ASSERT_EQUAL(ParseResult::Ok,
                      parseStr(R"({"v":1,"type":"auto","future_field":{"a":[1,2]},"request_id":"r1"})", in));
    TEST_ASSERT_EQUAL(InType::Auto, in.type);
    TEST_ASSERT_EQUAL_STRING("r1", in.request_id);
}

void test_unknown_type_is_not_an_error()
{
    Inbound in;
    TEST_ASSERT_EQUAL(ParseResult::Ok, parseStr(R"({"v":2,"type":"teleport","where":"moon"})", in));
    TEST_ASSERT_EQUAL(InType::Unknown, in.type);
    TEST_ASSERT_EQUAL_STRING("teleport", in.type_name);
    TEST_ASSERT_EQUAL_INT(2, in.v);
}

void test_reserved_types()
{
    Inbound in;
    parseStr(R"({"v":1,"type":"emotion","valence":0.7})", in);
    TEST_ASSERT_EQUAL(InType::Reserved, in.type);
    parseStr(R"({"v":1,"type":"audio_chunk"})", in);
    TEST_ASSERT_EQUAL(InType::Reserved, in.type);
}

void test_malformed_and_missing_type()
{
    Inbound in;
    TEST_ASSERT_EQUAL(ParseResult::Malformed, parseStr("{not json", in));
    TEST_ASSERT_EQUAL(ParseResult::Malformed, parseStr("[1,2,3]", in));
    TEST_ASSERT_EQUAL(ParseResult::MissingType, parseStr(R"({"v":1})", in));
    TEST_ASSERT_EQUAL(ParseResult::MissingType, parseStr(R"({"v":1,"type":5})", in));
}

void test_parse_hello_ack_and_pong()
{
    Inbound in;
    parseStr(R"({"v":1,"type":"hello_ack","accepted":true,"proto":1,"server":"pi-companion"})", in);
    TEST_ASSERT_EQUAL(InType::HelloAck, in.type);
    TEST_ASSERT_TRUE(in.accepted);
    TEST_ASSERT_EQUAL_INT(1, in.proto);
    parseStr(R"({"v":1,"type":"pong","request_id":"sc-3","echo_t_ms":12345})", in);
    TEST_ASSERT_EQUAL(InType::Pong, in.type);
    TEST_ASSERT_EQUAL_UINT32(12345, in.echo_t_ms);
}

void test_encode_hello()
{
    char buf[kMaxMessage];
    const char* caps[] = {"radar_ld2450", "head_scs0009"};
    HelloInfo info{"stackchan-01", "0.1.0", caps, 2};
    TEST_ASSERT_TRUE(encodeHello(buf, sizeof(buf), info, 1, 42) > 0);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_EQUAL_INT(1, d["v"].as<int>());
    TEST_ASSERT_EQUAL_STRING("hello", d["type"]);
    TEST_ASSERT_EQUAL_INT(kMinVersion, d["proto_min"].as<int>());
    TEST_ASSERT_EQUAL_INT(kMaxVersion, d["proto_max"].as<int>());
    TEST_ASSERT_EQUAL_STRING("head_scs0009", d["caps"][1]);
}

void test_encode_presence_with_active_target()
{
    char buf[kMaxMessage];
    PresenceReport p;
    p.count      = 2;
    p.active     = 1;
    p.targets[0] = {true, 1200, 3100, 0, 360};
    p.targets[1] = {true, -420, 1830, 4, 360};
    TEST_ASSERT_TRUE(encodePresence(buf, sizeof(buf), p, 9, 1000) > 0);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("presence", d["type"]);
    TEST_ASSERT_EQUAL_INT(2, d["targets"].as<int>());
    TEST_ASSERT_EQUAL_INT(1, d["active_target"].as<int>());
    TEST_ASSERT_EQUAL_INT(-420, d["x_mm"].as<int>());
    TEST_ASSERT_EQUAL_INT(1830, d["y_mm"].as<int>());
    TEST_ASSERT_EQUAL_INT(2, d["list"].size());
    TEST_ASSERT_EQUAL_INT(1, d["list"][1]["id"].as<int>());
    TEST_ASSERT_TRUE(d["provisional"].as<bool>());
    TEST_ASSERT_FALSE(d["seq"].isNull());
}

void test_encode_presence_empty()
{
    char buf[kMaxMessage];
    PresenceReport p;
    encodePresence(buf, sizeof(buf), p, 1, 0);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_EQUAL_INT(0, d["targets"].as<int>());
    TEST_ASSERT_EQUAL_INT(-1, d["active_target"].as<int>());
    TEST_ASSERT_TRUE(d["x_mm"].isNull());
    TEST_ASSERT_EQUAL_INT(0, d["list"].size());
}

void test_encode_diag()
{
    char buf[kMaxMessage];
    RadarDiagReport r;
    r.status            = "OK";
    r.bytes_received    = 3000;
    r.valid_frames      = 100;
    r.invalid_frames    = 1;
    r.resync_count      = 2;
    r.last_frame_age_ms = 40;
    r.frame_rate_hz     = 9.96f;
    r.detected_target_count = 1;
    LinkDiagReport l;
    l.rtt_ms = 14;
    TEST_ASSERT_TRUE(encodeDiag(buf, sizeof(buf), r, l, "cli-9", 3, 0) > 0);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("cli-9", d["request_id"]);
    TEST_ASSERT_EQUAL_STRING("OK", d["radar"]["status"]);
    TEST_ASSERT_EQUAL_UINT32(3000, d["radar"]["bytes_received"].as<uint32_t>());
    TEST_ASSERT_EQUAL_UINT32(40, d["radar"]["last_frame_age_ms"].as<uint32_t>());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.0f, d["radar"]["frame_rate_hz"].as<float>());
    TEST_ASSERT_EQUAL_INT(14, d["link"]["rtt_ms"].as<int>());

    r.last_frame_age_ms = UINT32_MAX;
    encodeDiag(buf, sizeof(buf), r, LinkDiagReport{}, nullptr, 4, 0);
    d = reparse(buf);
    TEST_ASSERT_TRUE(d["radar"]["last_frame_age_ms"].isNull());
    TEST_ASSERT_TRUE(d["link"]["rtt_ms"].isNull());
    TEST_ASSERT_FALSE(d["request_id"].is<const char*>());
}

void test_encode_ack_and_pong()
{
    char buf[kMaxMessage];
    encodeAck(buf, sizeof(buf), "cli-1", "selftest", false, "busy", 5, 0);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("ack", d["type"]);
    TEST_ASSERT_EQUAL_STRING("selftest", d["for"]);
    TEST_ASSERT_FALSE(d["ok"].as<bool>());
    TEST_ASSERT_EQUAL_STRING("busy", d["error"]);

    encodePong(buf, sizeof(buf), "p-1", 777, 6, 0);
    d = reparse(buf);
    TEST_ASSERT_EQUAL_UINT32(777, d["echo_t_ms"].as<uint32_t>());
}

void test_encode_state()
{
    char buf[kMaxMessage];
    StateReport s;
    s.owner          = "MANUAL_HEAD";
    s.head_yaw_deg   = 12.345f;
    s.head_pitch_deg = 4.0f;
    encodeState(buf, sizeof(buf), s, 1, 0);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("MANUAL_HEAD", d["owner"]);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 12.3f, d["head"]["yaw_deg"].as<float>());
    TEST_ASSERT_FALSE(d["speaking"].as<bool>());
}

void test_buffer_too_small_returns_zero()
{
    char tiny[16];
    PresenceReport p;
    TEST_ASSERT_EQUAL_size_t(0, encodePresence(tiny, sizeof(tiny), p, 1, 0));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_parse_look);
    RUN_TEST(test_parse_look_missing_field_is_invalid);
    RUN_TEST(test_parse_head_with_request_id_and_speed_clamp);
    RUN_TEST(test_parse_head_default_speed);
    RUN_TEST(test_unknown_fields_ignored);
    RUN_TEST(test_unknown_type_is_not_an_error);
    RUN_TEST(test_reserved_types);
    RUN_TEST(test_malformed_and_missing_type);
    RUN_TEST(test_parse_hello_ack_and_pong);
    RUN_TEST(test_encode_hello);
    RUN_TEST(test_encode_presence_with_active_target);
    RUN_TEST(test_encode_presence_empty);
    RUN_TEST(test_encode_diag);
    RUN_TEST(test_encode_ack_and_pong);
    RUN_TEST(test_encode_state);
    RUN_TEST(test_buffer_too_small_returns_zero);
    return UNITY_END();
}
