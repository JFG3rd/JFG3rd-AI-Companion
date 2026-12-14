// Host tests for the WebSocket protocol encoder/decoder.
//   pio test -e native -f test_protocol
#include <ArduinoJson.h>
#include <unity.h>

#include <climits>
#include <cstdio>
#include <cstring>
#include <string>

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
    parseStr(R"({"v":1,"type":"audio_chunk"})", in);
    TEST_ASSERT_EQUAL(InType::Reserved, in.type);
}

void test_parse_speech()  // M5 slice E: the robot speaks, a new sentence, it stops
{
    Inbound in;
    parseStr(R"({"v":1,"type":"speech","state":"start"})", in);
    TEST_ASSERT_EQUAL(InType::Speech, in.type);
    TEST_ASSERT_TRUE(in.valid);
    TEST_ASSERT_EQUAL(SpeechState::Start, in.speech);
    parseStr(R"({"v":1,"type":"speech","state":"phrase"})", in);
    TEST_ASSERT_EQUAL(SpeechState::Phrase, in.speech);
    parseStr(R"({"v":1,"type":"speech","state":"stop"})", in);
    TEST_ASSERT_EQUAL(SpeechState::Stop, in.speech);
    parseStr(R"({"v":1,"type":"speech","state":"sing"})", in);
    TEST_ASSERT_FALSE(in.valid);
    parseStr(R"({"v":1,"type":"speech"})", in);
    TEST_ASSERT_FALSE(in.valid);
}

void test_parse_mouth()
{
    Inbound in;
    parseStr(R"({"v":1,"type":"mouth","open":0.62})", in);
    TEST_ASSERT_EQUAL(InType::Mouth, in.type);
    TEST_ASSERT_TRUE(in.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.62f, in.mouth_open);
    parseStr(R"({"v":1,"type":"mouth","open":3})", in);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f, in.mouth_open);  // clamped
    parseStr(R"({"v":1,"type":"mouth"})", in);
    TEST_ASSERT_FALSE(in.valid);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, in.mouth_open);
}

void test_parse_gesture()
{
    Inbound in;
    parseStr(R"({"v":1,"type":"gesture","name":"tantrum","intensity":0.9,"request_id":"pi-3"})", in);
    TEST_ASSERT_EQUAL(InType::Gesture, in.type);
    TEST_ASSERT_TRUE(in.valid);
    TEST_ASSERT_EQUAL(static_cast<int>(Gesture::Tantrum), static_cast<int>(in.gesture));
    TEST_ASSERT_EQUAL_FLOAT(0.9f, in.intensity);
    TEST_ASSERT_EQUAL_STRING("gesture", toString(in.type));

    // Unknown names are not a link error, just invalid (the device acks invalid_fields).
    parseStr(R"({"v":1,"type":"gesture","name":"wave"})", in);
    TEST_ASSERT_EQUAL(InType::Gesture, in.type);
    TEST_ASSERT_FALSE(in.valid);
    parseStr(R"({"v":1,"type":"gesture","name":"tantrum","intensity":7})", in);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, in.intensity);  // clamped

    Gesture g;
    TEST_ASSERT_TRUE(gestureFromString("tantrum", g));
    TEST_ASSERT_EQUAL_STRING("tantrum", toString(g));
    TEST_ASSERT_TRUE(gestureFromString("thinking", g));
    TEST_ASSERT_EQUAL(static_cast<int>(Gesture::Thinking), static_cast<int>(g));
    TEST_ASSERT_EQUAL_STRING("thinking", toString(g));
    TEST_ASSERT_TRUE(gestureFromString("nod", g));
    TEST_ASSERT_TRUE(g == Gesture::Nod);
    TEST_ASSERT_TRUE(gestureFromString("shake", g));
    TEST_ASSERT_EQUAL_STRING("shake", toString(g));
    for (const char* name : {"tilt", "recoil", "lean_in", "look_away"}) {
        TEST_ASSERT_TRUE(gestureFromString(name, g));
        TEST_ASSERT_EQUAL_STRING(name, toString(g));
    }
    TEST_ASSERT_TRUE(g == Gesture::LookAway);
    TEST_ASSERT_FALSE(gestureFromString("wave", g));
    TEST_ASSERT_FALSE(gestureFromString(nullptr, g));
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

// ---------------------------------------------------------------- body display (role "body")

void test_parse_emotion()
{
    Inbound in;
    parseStr(R"({"v":1,"type":"emotion","name":"happy","intensity":0.8,"valence":2,"arousal":0.4})", in);
    TEST_ASSERT_EQUAL(InType::Emotion, in.type);
    TEST_ASSERT_TRUE(in.valid);
    TEST_ASSERT_EQUAL(Emotion::Happy, in.emotion);
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 0.8f, in.intensity);
    TEST_ASSERT_TRUE(in.has_valence);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, in.valence);  // clamped
    TEST_ASSERT_TRUE(in.has_arousal);
    TEST_ASSERT_FLOAT_WITHIN(1e-6, 0.4f, in.arousal);
}

void test_parse_emotion_defaults_and_unknown_name()
{
    Inbound in;
    parseStr(R"({"v":1,"type":"emotion","name":"sleepy"})", in);
    TEST_ASSERT_TRUE(in.valid);
    TEST_ASSERT_EQUAL(Emotion::Sleepy, in.emotion);
    TEST_ASSERT_EQUAL_FLOAT(kDefaultIntensity, in.intensity);
    TEST_ASSERT_FALSE(in.has_valence);
    TEST_ASSERT_FALSE(in.has_arousal);

    parseStr(R"({"v":1,"type":"emotion","name":"furious","intensity":-3})", in);
    TEST_ASSERT_EQUAL(InType::Emotion, in.type);
    TEST_ASSERT_FALSE(in.valid);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, in.intensity);
}

void test_emotion_names_round_trip()
{
    const char* names[] = {"neutral", "happy",  "sad",     "surprised", "curious",
                           "thinking", "sleepy", "excited", "angry"};
    for (const char* n : names) {
        Emotion e;
        TEST_ASSERT_TRUE(emotionFromString(n, e));
        TEST_ASSERT_EQUAL_STRING(n, toString(e));
    }
    Emotion e;
    TEST_ASSERT_FALSE(emotionFromString(nullptr, e));
}

void test_parse_display_clear()
{
    Inbound in;
    parseStr(R"({"v":1,"type":"display_clear","request_id":"pi-3"})", in);
    TEST_ASSERT_EQUAL(InType::DisplayClear, in.type);
    TEST_ASSERT_TRUE(in.valid);
    TEST_ASSERT_EQUAL_STRING("", in.card_id);

    parseStr(R"({"v":1,"type":"display_clear","id":"hello"})", in);
    TEST_ASSERT_EQUAL_STRING("hello", in.card_id);

    parseStr(R"({"v":1,"type":"display_clear","id":"this-id-is-far-too-long-for-a-card"})", in);
    TEST_ASSERT_FALSE(in.valid);
}

void test_parse_display_card()
{
    const char* msg = R"({"v":1,"type":"display_show","seq":52,"t_ms":90500,"request_id":"pi-17",)"
                      R"("card":"text","id":"hello","title":"Hello","text":"Nice to see you again!","ttl_s":30})";
    Inbound in;
    parseStr(msg, in);
    TEST_ASSERT_EQUAL(InType::DisplayShow, in.type);
    TEST_ASSERT_EQUAL_STRING("hello", in.card_id);
    TEST_ASSERT_EQUAL_STRING("pi-17", in.request_id);

    DisplayCard card;
    TEST_ASSERT_EQUAL(CardResult::Ok, parseDisplayCard(msg, std::strlen(msg), card));
    TEST_ASSERT_EQUAL(CardKind::Text, card.kind);
    TEST_ASSERT_EQUAL_STRING("hello", card.id);
    TEST_ASSERT_EQUAL_STRING("Hello", card.title);
    TEST_ASSERT_EQUAL_STRING("Nice to see you again!", card.text);
    TEST_ASSERT_EQUAL_UINT32(30, card.ttl_s);
    TEST_ASSERT_NULL(ackError(CardResult::Ok));
}

void test_parse_display_card_minimal()
{
    const char* msg = R"({"v":1,"type":"display_show","card":"text","text":"Hi"})";
    DisplayCard card;
    TEST_ASSERT_EQUAL(CardResult::Ok, parseDisplayCard(msg, std::strlen(msg), card));
    TEST_ASSERT_EQUAL_STRING("", card.id);
    TEST_ASSERT_EQUAL_STRING("", card.title);
    TEST_ASSERT_EQUAL_UINT32(0, card.ttl_s);
    TEST_ASSERT_FALSE(card.radar);
}

void test_parse_display_card_radar()
{
    DisplayCard card;
    const char* on = R"({"v":1,"type":"display_show","card":"prompt","id":"radar-cal","text":"Walk",)"
                     R"("actions":[{"id":"cancel","label":"Cancel"}],"radar":true})";
    TEST_ASSERT_EQUAL(CardResult::Ok, parseDisplayCard(on, std::strlen(on), card));
    TEST_ASSERT_TRUE(card.radar);
    const char* bad = R"({"v":1,"type":"display_show","card":"text","text":"x","radar":1})";
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseDisplayCard(bad, std::strlen(bad), card));
}

void test_parse_radar_view()
{
    RadarViewUpdate u;
    const char* msg = R"({"v":1,"type":"radar_view","path":[[-700,1000],[-650,1010],[0,990]],)"
                      R"("you":[0,990],"line":[[-800,1000],[800,1000]]})";
    TEST_ASSERT_TRUE(parseRadarView(msg, std::strlen(msg), u));
    TEST_ASSERT_EQUAL_UINT8(3, u.path_count);
    TEST_ASSERT_EQUAL_INT16(-650, u.path[1][0]);
    TEST_ASSERT_TRUE(u.has_you);
    TEST_ASSERT_EQUAL_INT16(990, u.you[1]);
    TEST_ASSERT_TRUE(u.has_line);
    TEST_ASSERT_EQUAL_INT16(800, u.line[1][0]);

    Inbound in;
    parseStr(msg, in);
    TEST_ASSERT_EQUAL(InType::RadarView, in.type);

    const char* empty = R"({"v":1,"type":"radar_view"})";  // clears every mark
    TEST_ASSERT_TRUE(parseRadarView(empty, std::strlen(empty), u));
    TEST_ASSERT_EQUAL_UINT8(0, u.path_count);
    TEST_ASSERT_FALSE(u.has_you);
    TEST_ASSERT_FALSE(u.has_line);

    const char* behind = R"({"type":"radar_view","you":[0,-5]})";  // the radar sees nothing behind it
    TEST_ASSERT_FALSE(parseRadarView(behind, std::strlen(behind), u));
    const char* odd = R"({"type":"radar_view","line":[[0,100]]})";
    TEST_ASSERT_FALSE(parseRadarView(odd, std::strlen(odd), u));
}

void test_parse_listen_state()
{
    ListenStateUpdate u;
    const char* msg = R"({"v":1,"type":"listen_state","state":"waiting","mode":"wake","phrase":"hey robot"})";
    TEST_ASSERT_TRUE(parseListenState(msg, std::strlen(msg), u));
    TEST_ASSERT_EQUAL(ListenActivity::Waiting, u.state);
    TEST_ASSERT_EQUAL(ListenMode::Wake, u.mode);
    TEST_ASSERT_EQUAL_STRING("hey robot", u.phrase);
    Inbound in;
    parseStr(msg, in);
    TEST_ASSERT_EQUAL(InType::ListenState, in.type);
    const char* tap = R"({"type":"listen_state","state":"thinking","mode":"tap"})";
    TEST_ASSERT_TRUE(parseListenState(tap, std::strlen(tap), u));
    TEST_ASSERT_EQUAL(ListenActivity::Thinking, u.state);
    TEST_ASSERT_EQUAL_STRING("", u.phrase);
    const char* bad = R"({"type":"listen_state","state":"dreaming","mode":"tap"})";
    TEST_ASSERT_FALSE(parseListenState(bad, std::strlen(bad), u));
}

void test_parse_top_touch()
{
    int sens = 0;
    const char* msg = R"({"v":1,"type":"top_touch","request_id":"pi-3","sensitivity":12})";
    TEST_ASSERT_TRUE(parseTopTouch(msg, std::strlen(msg), sens));
    TEST_ASSERT_EQUAL_INT(12, sens);
    Inbound in;
    parseStr(msg, in);
    TEST_ASSERT_EQUAL(InType::TopTouch, in.type);
    for (const char* bad : {R"({"type":"top_touch","sensitivity":0})", R"({"type":"top_touch","sensitivity":17})",
                            R"({"type":"top_touch"})"}) {
        TEST_ASSERT_FALSE(parseTopTouch(bad, std::strlen(bad), sens));
    }
}

void test_parse_camera_key()
{
    const char* ok = R"({"type":"camera_key","seq":1,"t_ms":0,"id":"r1","key":"0123456789abcdef0123456789abcdef"})";
    Inbound in;
    TEST_ASSERT_EQUAL(ParseResult::Ok, parseStr(ok, in));
    TEST_ASSERT_EQUAL(InType::CameraKey, in.type);
    char key[kCameraKeyLen + 1];
    TEST_ASSERT_TRUE(parseCameraKey(ok, std::strlen(ok), key, sizeof(key)));
    TEST_ASSERT_EQUAL_STRING("0123456789abcdef0123456789abcdef", key);
    const char* bad[] = {
        R"({"type":"camera_key","key":"0123456789ABCDEF0123456789abcdef"})",   // upper case
        R"({"type":"camera_key","key":"0123456789abcdef"})",                    // short
        R"({"type":"camera_key","key":"0123456789abcdef0123456789abcdefg"})",  // long
        R"({"type":"camera_key","key":"0123456789abcdef0123456789abcdez"})",   // not hex
        R"({"type":"camera_key"})",
        R"({"type":"camera_key","key":7})",
    };
    for (const char* b : bad) {
        TEST_ASSERT_FALSE(parseCameraKey(b, std::strlen(b), key, sizeof(key)));
        TEST_ASSERT_EQUAL_STRING("", key);
    }
    TEST_ASSERT_FALSE(parseCameraKey(ok, std::strlen(ok), key, 8));  // no room
}

void test_pairing_and_login_messages()
{
    // base64 both ways
    uint8_t der[kDerMax];
    for (size_t i = 0; i < 100; ++i) der[i] = static_cast<uint8_t>(i == 0 ? 0x30 : i * 7);
    char b64[200];
    TEST_ASSERT_TRUE(base64Encode(der, 100, b64, sizeof(b64)));
    TEST_ASSERT_EQUAL(136, std::strlen(b64));
    uint8_t back[kDerMax];
    size_t n = 0;
    TEST_ASSERT_TRUE(base64Decode(b64, std::strlen(b64), back, sizeof(back), n));
    TEST_ASSERT_EQUAL(100, n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(der, back, 100);
    TEST_ASSERT_FALSE(base64Decode("ab$c", 4, back, sizeof(back), n));
    TEST_ASSERT_FALSE(base64Encode(der, 100, b64, 100));

    // hello_ack: pairing, with the CA
    char msg[700];
    std::snprintf(msg, sizeof(msg), R"({"type":"hello_ack","accepted":false,"error":"pairing","ca":"%s"})", b64);
    Inbound in;
    TEST_ASSERT_EQUAL(ParseResult::Ok, parseStr(msg, in));
    TEST_ASSERT_TRUE(in.pairing);
    TEST_ASSERT_TRUE(parsePairingCa(msg, std::strlen(msg), back, sizeof(back), n));
    TEST_ASSERT_EQUAL(100, n);
    TEST_ASSERT_FALSE(parsePairingCa(msg, std::strlen(msg), back, 50, n));  // no room
    TEST_ASSERT_EQUAL(ParseResult::Ok, parseStr(R"({"type":"hello_ack","accepted":false,"error":"x"})", in));
    TEST_ASSERT_FALSE(in.pairing);

    // cert
    std::snprintf(msg, sizeof(msg), R"({"type":"cert","id":"pi-1","kind":"device","der":"%s"})", b64);
    TEST_ASSERT_EQUAL(ParseResult::Ok, parseStr(msg, in));
    TEST_ASSERT_EQUAL(InType::Cert, in.type);
    TEST_ASSERT_TRUE(parseCert(msg, std::strlen(msg), back, sizeof(back), n));
    std::snprintf(msg, sizeof(msg), R"({"type":"cert","kind":"ca","der":"%s"})", b64);
    TEST_ASSERT_FALSE(parseCert(msg, std::strlen(msg), back, sizeof(back), n));
    const char* not_der = R"({"type":"cert","kind":"device","der":"aGVsbG8="})";
    TEST_ASSERT_FALSE(parseCert(not_der, std::strlen(not_der), back, sizeof(back), n));

    // auth_config
    const char* ok =
        R"({"type":"auth_config","id":"pi-2","gen":3,"rounds":10000,)"
        R"("key":"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f",)"
        R"("salt":"000102030405060708090a0b0c0d0e0f",)"
        R"("hash":"e515070e0353a7db013961984b87babb9edccff4aadff4d081a0cfffc316e8bf",)"
        R"("peers":{"panel":"https://192.168.1.10:8443","body":"https://192.168.1.12","head":"javascript:x"},)"
        R"("now":1800000000})";
    TEST_ASSERT_EQUAL(ParseResult::Ok, parseStr(ok, in));
    TEST_ASSERT_EQUAL(InType::AuthConfig, in.type);
    AuthConfig cfg;
    TEST_ASSERT_TRUE(parseAuthConfig(ok, std::strlen(ok), cfg));
    TEST_ASSERT_EQUAL_UINT32(3, cfg.gen);
    TEST_ASSERT_EQUAL_UINT32(10000, cfg.rounds);
    TEST_ASSERT_EQUAL_STRING("000102030405060708090a0b0c0d0e0f", cfg.salt);
    TEST_ASSERT_EQUAL_STRING("https://192.168.1.10:8443", cfg.peer_panel);
    TEST_ASSERT_EQUAL_STRING("https://192.168.1.12", cfg.peer_body);
    TEST_ASSERT_EQUAL_STRING("", cfg.peer_head);  // not an https address: dropped
    TEST_ASSERT_EQUAL_INT64(1800000000, cfg.now);
    const char* bad[] = {
        R"({"type":"auth_config","gen":0,"rounds":10000,"key":"00","salt":"00","hash":"00"})",
        R"({"type":"auth_config","gen":1,"rounds":10000,"key":"zz","salt":"0011223344556677","hash":"00"})",
        R"({"type":"auth_config","gen":1,"rounds":10})",
    };
    for (const char* b : bad) TEST_ASSERT_FALSE(parseAuthConfig(b, std::strlen(b), cfg));
}

void test_encode_hello_pairing_fields()
{
    const char* caps[] = {"face"};
    HelloInfo info;
    info.device_id  = "body-1";
    info.firmware   = "t";
    info.caps       = caps;
    info.caps_count = 1;
    info.role       = "body";
    info.name       = "JFGRobotBody";
    info.csr        = "MIIBCDEF";
    char buf[512];
    TEST_ASSERT_GREATER_THAN(0, encodeHello(buf, sizeof(buf), info, 1, 0));
    TEST_ASSERT_NOT_NULL(std::strstr(buf, R"("name":"JFGRobotBody")"));
    TEST_ASSERT_NOT_NULL(std::strstr(buf, R"("csr":"MIIBCDEF")"));
}

void test_parse_privacy_request()
{
    const char* on = R"({"v":1,"type":"privacy","request_id":"pi-4","on":true})";
    TEST_ASSERT_TRUE(parsePrivacyRequest(on, std::strlen(on)));
    Inbound in;
    parseStr(on, in);
    TEST_ASSERT_EQUAL(InType::Privacy, in.type);
    for (const char* bad : {R"({"type":"privacy","on":false})", R"({"type":"privacy"})",
                            R"({"type":"privacy","on":1})"}) {
        TEST_ASSERT_FALSE(parsePrivacyRequest(bad, std::strlen(bad)));  // the Pi can't switch it off
    }
}

void test_parse_caption()
{
    CaptionUpdate c;
    const char* msg = R"({"v":1,"type":"caption","text":"Grüße","who":"you","ttl_s":6})";
    TEST_ASSERT_TRUE(parseCaption(msg, std::strlen(msg), c));
    TEST_ASSERT_EQUAL_STRING("Grüße", c.text);
    TEST_ASSERT_TRUE(c.you);
    TEST_ASSERT_EQUAL_UINT16(6, c.ttl_s);
    TEST_ASSERT_FALSE(c.comic);
    const char* comic = R"({"type":"caption","text":"Hi","style":"comic"})";
    TEST_ASSERT_TRUE(parseCaption(comic, std::strlen(comic), c));
    TEST_ASSERT_TRUE(c.comic);
    const char* clear = R"({"type":"caption","text":""})";
    TEST_ASSERT_TRUE(parseCaption(clear, std::strlen(clear), c));
    TEST_ASSERT_FALSE(c.you);
    TEST_ASSERT_EQUAL_UINT16(8, c.ttl_s);
    Inbound in;
    parseStr(msg, in);
    TEST_ASSERT_EQUAL(InType::Caption, in.type);
    std::string longText = R"({"type":"caption","text":")" + std::string(201, 'a') + R"("})";
    for (const char* bad : {R"({"type":"caption"})", R"({"type":"caption","text":"x","who":"cat"})",
                            R"({"type":"caption","text":"x","ttl_s":0})",
                            R"({"type":"caption","text":"x","style":"neon"})", longText.c_str()}) {
        TEST_ASSERT_FALSE(parseCaption(bad, std::strlen(bad), c));
    }
}

void test_still()
{
    bool on = false;
    const char* yes = R"({"type":"still","on":true})";
    TEST_ASSERT_TRUE(parseStill(yes, std::strlen(yes), on));
    TEST_ASSERT_TRUE(on);
    const char* no = R"({"type":"still","on":false,"request_id":"r1"})";
    TEST_ASSERT_TRUE(parseStill(no, std::strlen(no), on));
    TEST_ASSERT_FALSE(on);
    for (const char* bad : {R"({"type":"still"})", R"({"type":"still","on":1})", R"({"type":"track","on":true})"}) {
        TEST_ASSERT_FALSE(parseStill(bad, std::strlen(bad), on));
    }
    Inbound in;
    TEST_ASSERT_EQUAL(ParseResult::Ok, parseStr(R"({"v":1,"type":"still","on":true})", in));
    TEST_ASSERT_TRUE(in.type == InType::Still);
}

void test_listen_state_small_talk()
{
    ListenStateUpdate u;
    const char* on = R"({"type":"listen_state","state":"idle","mode":"tap","small_talk":true})";
    TEST_ASSERT_TRUE(parseListenState(on, std::strlen(on), u));
    TEST_ASSERT_EQUAL_INT8(1, u.small_talk);
    const char* plain = R"({"type":"listen_state","state":"idle","mode":"tap"})";
    TEST_ASSERT_TRUE(parseListenState(plain, std::strlen(plain), u));
    TEST_ASSERT_EQUAL_INT8(-1, u.small_talk);
    const char* bad = R"({"type":"listen_state","state":"idle","mode":"tap","small_talk":"yes")";
    TEST_ASSERT_FALSE(parseListenState(bad, std::strlen(bad), u));
    TEST_ASSERT_EQUAL_INT8(-1, u.muted);  // the body's mute (the head's symbol): not said
    TEST_ASSERT_EQUAL_INT8(-1, u.follow);  // follow people (the body's menu switch): not said
    const char* follow = R"({"type":"listen_state","state":"idle","mode":"tap","follow":false})";
    TEST_ASSERT_TRUE(parseListenState(follow, std::strlen(follow), u));
    TEST_ASSERT_EQUAL_INT8(0, u.follow);
    TEST_ASSERT_EQUAL_INT8(-1, u.still);
    const char* still = R"({"type":"listen_state","state":"idle","mode":"tap","still":true})";
    TEST_ASSERT_TRUE(parseListenState(still, std::strlen(still), u));
    TEST_ASSERT_EQUAL_INT8(1, u.still);
    const char* follow_bad = R"({"type":"listen_state","state":"idle","mode":"tap","follow":1})";
    TEST_ASSERT_FALSE(parseListenState(follow_bad, std::strlen(follow_bad), u));
    const char* muted = R"({"type":"listen_state","state":"idle","mode":"tap","muted":true})";
    TEST_ASSERT_TRUE(parseListenState(muted, std::strlen(muted), u));
    TEST_ASSERT_EQUAL_INT8(1, u.muted);
    const char* odd = R"({"type":"listen_state","state":"idle","mode":"tap","muted":1})";
    TEST_ASSERT_FALSE(parseListenState(odd, std::strlen(odd), u));
}

void test_parse_cost()
{
    CostUpdate c;
    const char* msg = R"({"type":"cost","text":"$18.40","level":"near"})";
    TEST_ASSERT_TRUE(parseCost(msg, std::strlen(msg), c));
    TEST_ASSERT_EQUAL_STRING("$18.40", c.text);
    TEST_ASSERT_TRUE(c.level == CostLevel::Near);
    const char* plain = R"({"type":"cost","text":""})";
    TEST_ASSERT_TRUE(parseCost(plain, std::strlen(plain), c));
    TEST_ASSERT_TRUE(c.level == CostLevel::Ok);
    Inbound in;
    parseStr(msg, in);
    TEST_ASSERT_EQUAL(InType::Cost, in.type);
    for (const char* bad : {R"({"type":"cost"})", R"({"type":"cost","text":"x","level":"red"})",
                            R"({"type":"cost","text":"0123456789abcdef"})"}) {
        TEST_ASSERT_FALSE(parseCost(bad, std::strlen(bad), c));
    }
}

void test_parse_image_card()
{
    DisplayCard card;
    const char* ok = R"({"type":"display_show","card":"image","id":"weather","path":"/card/Xk3vQ9mT2pLa","title":"Weather","ttl_s":60,"full":true})";
    TEST_ASSERT_EQUAL(CardResult::Ok, parseDisplayCard(ok, std::strlen(ok), card));
    TEST_ASSERT_TRUE(card.kind == CardKind::Image);
    TEST_ASSERT_EQUAL_STRING("/card/Xk3vQ9mT2pLa", card.path);
    TEST_ASSERT_TRUE(card.full);
    TEST_ASSERT_EQUAL_UINT32(60, card.ttl_s);
    for (const char* bad : {R"({"type":"display_show","card":"image"})",
                            R"({"type":"display_show","card":"image","path":"/etc/passwd"})",
                            R"({"type":"display_show","card":"image","path":"/card/short"})",
                            R"({"type":"display_show","card":"image","path":"/card/../../secret1"})",
                            R"({"type":"display_show","card":"image","path":"/card/Xk3vQ9mT2pLa","radar":true})"}) {
        TEST_ASSERT_EQUAL(CardResult::Invalid, parseDisplayCard(bad, std::strlen(bad), card));
    }
}

void test_parse_status_bar()
{
    StatusBarUpdate u;
    const char* both = R"({"type":"status_bar","layout":"clock","tz":"CET-1CEST,M3.5.0,M10.5.0/3"})";
    TEST_ASSERT_TRUE(parseStatusBar(both, std::strlen(both), u));
    TEST_ASSERT_EQUAL_INT8(static_cast<int8_t>(StatusLayout::Clock), u.layout);
    TEST_ASSERT_EQUAL_STRING("CET-1CEST,M3.5.0,M10.5.0/3", u.tz);
    const char* layout = R"({"type":"status_bar","layout":"minimal"})";
    TEST_ASSERT_TRUE(parseStatusBar(layout, std::strlen(layout), u));
    TEST_ASSERT_EQUAL_STRING("", u.tz);
    Inbound in;
    parseStr(both, in);
    TEST_ASSERT_EQUAL(InType::StatusBar, in.type);
    for (const char* bad : {R"({"type":"status_bar"})", R"({"type":"status_bar","layout":"huge"})",
                            R"({"type":"status_bar","tz":"x; rm"})", R"({"type":"status_bar","tz":""})"}) {
        TEST_ASSERT_FALSE(parseStatusBar(bad, std::strlen(bad), u));
    }
    BodyStateReport r;
    r.status_bar = static_cast<int8_t>(StatusLayout::Simple);
    char buf[kMaxMessage];
    TEST_ASSERT_TRUE(encodeBodyState(buf, sizeof(buf), r, 1, 0) > 0);
    TEST_ASSERT_NOT_NULL(std::strstr(buf, "\"status_bar\":\"simple\""));
}

void test_parse_display_card_refusals()
{
    DisplayCard card;
    auto parseCard = [&card](const char* s) { return parseDisplayCard(s, std::strlen(s), card); };

    TEST_ASSERT_EQUAL(CardResult::Unsupported, parseCard(R"({"type":"display_show","card":"weather","text":"x"})"));
    TEST_ASSERT_EQUAL(CardResult::Unsupported, parseCard(R"({"type":"display_show","text":"x"})"));
    TEST_ASSERT_EQUAL_STRING("unsupported_card", ackError(CardResult::Unsupported));

    TEST_ASSERT_EQUAL(CardResult::Invalid, parseCard(R"({"type":"display_show","card":"text"})"));
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseCard(R"({"type":"display_show","card":"text","text":5})"));
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseCard(R"({"type":"display_show","card":"text","text":"x","ttl_s":-1})"));
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseCard(R"({"type":"display_show","card":"text","text":"x","ttl_s":3601})"));
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseCard(R"({"type":"display_show","card":"text","text":"x","ttl_s":1.5})"));
    TEST_ASSERT_EQUAL_STRING("invalid_fields", ackError(CardResult::Invalid));

    TEST_ASSERT_EQUAL(CardResult::Malformed, parseCard("{nope"));
    TEST_ASSERT_EQUAL(CardResult::Malformed, parseCard(R"({"type":"look","card":"text","text":"x"})"));
}

void test_parse_display_card_length_limits()
{
    // Text of exactly 480 bytes fits; 481 is refused, never truncated.
    char msg[kMaxMessage];
    char text[kCardTextLen + 1];
    std::memset(text, 'a', kCardTextLen - 1);
    text[kCardTextLen - 1] = '\0';
    std::snprintf(msg, sizeof(msg), R"({"type":"display_show","card":"text","text":"%s"})", text);
    DisplayCard card;
    TEST_ASSERT_EQUAL(CardResult::Ok, parseDisplayCard(msg, std::strlen(msg), card));
    TEST_ASSERT_EQUAL_size_t(kCardTextLen - 1, std::strlen(card.text));

    text[kCardTextLen - 1] = 'a';
    text[kCardTextLen]     = '\0';
    std::snprintf(msg, sizeof(msg), R"({"type":"display_show","card":"text","text":"%s"})", text);
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseDisplayCard(msg, std::strlen(msg), card));

    const char* long_title = R"({"type":"display_show","card":"text","text":"x",)"
                             R"("title":"0123456789012345678901234567890123456789012345678"})";  // 49 bytes
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseDisplayCard(long_title, std::strlen(long_title), card));
}

void test_encode_hello_role()
{
    char buf[kMaxMessage];
    const char* caps[] = {"display_1024x600"};
    HelloInfo info{"stackchan-body-01", "0.1.0", caps, 1, "body"};
    encodeHello(buf, sizeof(buf), info, 1, 0);
    TEST_ASSERT_EQUAL_STRING("body", reparse(buf)["role"]);

    // The head sends no role, so its hello bytes are unchanged.
    HelloInfo head{"stackchan-01", "0.1.0", nullptr, 0};
    encodeHello(buf, sizeof(buf), head, 1, 0);
    TEST_ASSERT_TRUE(reparse(buf)["role"].isNull());
}

void test_encode_body_state()
{
    char buf[kMaxMessage];
    BodyStateReport s;
    s.screen      = BodyScreen::Card;
    s.emotion     = Emotion::Curious;
    s.card_id     = "hello";
    s.fps         = 58.46f;
    s.free_heap   = 245120;
    s.free_psram  = 30112000;
    s.uptime_ms   = 15010;
    s.net         = BodyNet::Wifi;
    s.wifi_rssi   = -48;
    s.ip          = "192.0.2.47";
    s.touches     = 3;
    s.link.rtt_ms = 6;
    s.volume      = 60;
    s.muted       = true;
    TEST_ASSERT_TRUE(encodeBodyState(buf, sizeof(buf), s, 12, 15010) > 0);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("body_state", d["type"]);
    TEST_ASSERT_EQUAL_STRING("card", d["screen"]);
    TEST_ASSERT_EQUAL_STRING("curious", d["emotion"]);
    TEST_ASSERT_EQUAL_STRING("hello", d["card_id"]);
    TEST_ASSERT_FALSE(d["privacy"].as<bool>());
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 58.5f, d["fps"].as<float>());
    TEST_ASSERT_EQUAL_UINT32(30112000, d["free_psram"].as<uint32_t>());
    TEST_ASSERT_EQUAL_STRING("wifi", d["net"]);
    TEST_ASSERT_EQUAL_INT(-48, d["wifi_rssi"].as<int>());
    TEST_ASSERT_EQUAL_STRING("192.0.2.47", d["ip"]);
    TEST_ASSERT_EQUAL_INT(6, d["link"]["rtt_ms"].as<int>());
    TEST_ASSERT_EQUAL_INT(60, d["volume"].as<int>());
    TEST_ASSERT_TRUE(d["muted"].as<bool>());
}

void test_encode_body_state_minimal()
{
    char buf[kMaxMessage];
    BodyStateReport s;
    s.net = BodyNet::None;
    s.ip  = "10.0.0.1";  // ignored without a network
    encodeBodyState(buf, sizeof(buf), s, 1, 0);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("body", d["screen"]);
    TEST_ASSERT_EQUAL_STRING("neutral", d["emotion"]);
    TEST_ASSERT_TRUE(d["card_id"].isNull());
    TEST_ASSERT_TRUE(d["net"].isNull());
    TEST_ASSERT_TRUE(d["ip"].isNull());
    TEST_ASSERT_TRUE(d["wifi_rssi"].isNull());
    TEST_ASSERT_TRUE(d["link"]["rtt_ms"].isNull());
    TEST_ASSERT_TRUE(d["volume"].isNull());  // no audio: neither volume nor muted
    TEST_ASSERT_TRUE(d["muted"].isNull());

    s.net = BodyNet::Ap;
    encodeBodyState(buf, sizeof(buf), s, 2, 0);
    d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("ap", d["net"]);
    TEST_ASSERT_TRUE(d["wifi_rssi"].isNull());
    TEST_ASSERT_EQUAL_STRING("10.0.0.1", d["ip"]);
}

void test_encode_body_events()
{
    char buf[kMaxMessage];
    encodeTouch(buf, sizeof(buf), TouchGesture::Tap, TouchRegion::Heart, 512, 330, 13, 0);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("touch", d["type"]);
    TEST_ASSERT_EQUAL_STRING("tap", d["gesture"]);
    TEST_ASSERT_EQUAL_STRING("heart", d["region"]);
    TEST_ASSERT_EQUAL_INT(330, d["y"].as<int>());

    encodeTouch(buf, sizeof(buf), TouchGesture::SwipeLeft, TouchRegion::None, -1, -1, 14, 0);
    d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("swipe_left", d["gesture"]);
    TEST_ASSERT_EQUAL_STRING("none", d["region"]);
    TEST_ASSERT_TRUE(d["x"].isNull());

    encodeTouch(buf, sizeof(buf), TouchGesture::Tap, TouchRegion::Face, 160, 120, 15, 0);  // a poke on the head
    d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("face", d["region"]);

    encodeButton(buf, sizeof(buf), ButtonKey::Talk, ButtonAction::LongPress, 15, 0);
    d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("button", d["type"]);
    TEST_ASSERT_EQUAL_STRING("talk", d["key"]);
    TEST_ASSERT_EQUAL_STRING("long_press", d["action"]);

    encodePrivacy(buf, sizeof(buf), true, 16, 0);
    d = reparse(buf);
    TEST_ASSERT_EQUAL_STRING("privacy", d["type"]);
    TEST_ASSERT_TRUE(d["on"].as<bool>());
}

void test_body_state_worst_case_fits_one_frame()
{
    char buf[kMaxMessage];
    BodyStateReport s;
    s.screen      = BodyScreen::Setup;
    s.emotion     = Emotion::Surprised;
    s.card_id     = "abcdefghijklmnopqrstuvw";  // 23 characters
    s.privacy     = true;
    s.fps         = 999.9f;
    s.free_heap   = UINT32_MAX;
    s.free_psram  = UINT32_MAX;
    s.uptime_ms   = UINT32_MAX;
    s.net         = BodyNet::Wifi;
    s.wifi_rssi   = INT32_MIN;
    s.ip          = "255.255.255.255";
    s.touches     = UINT32_MAX;
    s.link        = {UINT32_MAX, INT32_MAX, UINT32_MAX, UINT32_MAX};
    s.figure      = 4;
    s.scale_pct   = 110;
    s.volume      = 100;
    s.volume_max  = 100;
    s.status_bar  = 0;
    s.shift_mm    = 40;
    s.has_shape   = true;
    s.reset_reason = "brownout";
    TEST_ASSERT_TRUE(encodeBodyState(buf, sizeof(buf), s, UINT32_MAX, UINT32_MAX) > 0);
}

void test_parse_face_style()
{
    const char* j = R"({"v":1,"type":"face_style","request_id":"pi-8","face":"#F2c9a0","features":"#3A2A20","brows":false})";
    Inbound in;
    parseStr(j, in);
    TEST_ASSERT_EQUAL(InType::FaceStyle, in.type);
    FaceStyleUpdate f;
    TEST_ASSERT_TRUE(parseFaceStyle(j, std::strlen(j), f));
    TEST_ASSERT_TRUE(f.has_face && f.has_features && f.has_brows);
    TEST_ASSERT_FALSE(f.has_eyes || f.has_pupils || f.has_nose || f.reset);
    TEST_ASSERT_EQUAL_HEX32(0xF2C9A0, f.face);
    TEST_ASSERT_EQUAL_HEX32(0x3A2A20, f.features);
    TEST_ASSERT_FALSE(f.brows);

    const char* shaped =
        R"({"v":1,"type":"face_style","shape":"oval","hair":"long","hair_color":"#3a2a20","background":"#102030","nose":"triangle"})";
    TEST_ASSERT_TRUE(parseFaceStyle(shaped, std::strlen(shaped), f));
    TEST_ASSERT_TRUE(f.has_shape && f.has_hair && f.has_hair_color && f.has_background && f.has_nose);
    TEST_ASSERT_EQUAL(static_cast<int>(FaceShape::Oval), static_cast<int>(f.shape));
    TEST_ASSERT_EQUAL(static_cast<int>(HairStyle::Long), static_cast<int>(f.hair));
    TEST_ASSERT_EQUAL(static_cast<int>(NoseShape::Triangle), static_cast<int>(f.nose));
    TEST_ASSERT_EQUAL_HEX32(0x3A2A20, f.hair_color);
    const char* legacy = R"({"v":1,"type":"face_style","nose":false})";  // booleans still work
    TEST_ASSERT_TRUE(parseFaceStyle(legacy, std::strlen(legacy), f));
    TEST_ASSERT_EQUAL(static_cast<int>(NoseShape::None), static_cast<int>(f.nose));

    const char* reset = R"({"v":1,"type":"face_style","reset":true})";
    TEST_ASSERT_TRUE(parseFaceStyle(reset, std::strlen(reset), f));
    TEST_ASSERT_TRUE(f.reset);
}

void test_face_style_refuses_bad_input()
{
    const char* bad[] = {
        R"({"v":1,"type":"face_style"})",                     // nothing to change
        R"({"v":1,"type":"face_style","face":"red"})",        // not #RRGGBB
        R"({"v":1,"type":"face_style","face":"#12345"})",     // too short
        R"({"v":1,"type":"face_style","face":"#12345G"})",    // not hex
        R"({"v":1,"type":"face_style","face":123456})",       // not a string
        R"({"v":1,"type":"face_style","nose":"yes"})",        // no such nose
        R"({"v":1,"type":"face_style","shape":"triangle"})",  // no such shape
        R"({"v":1,"type":"face_style","hair":"mohawk"})",     // no such hair
        R"({"v":1,"type":"face_style","brows":"on"})",        // not a boolean
        R"({"v":1,"type":"face_style","nose_size":49})",     // below 50 %
        R"({"v":1,"type":"face_style","nose_size":251})",    // above 250 %
        R"({"v":1,"type":"face_style","nose_size":"big"})",  // not a number
        R"({"v":1,"type":"face_style","face":"#000000","eyes":"#zz0000"})",  // one bad field spoils all
        R"({"v":1,"type":"display_show","face":"#000000"})",  // wrong type
    };
    for (const char* j : bad) {
        FaceStyleUpdate f;
        TEST_ASSERT_FALSE_MESSAGE(parseFaceStyle(j, std::strlen(j), f), j);
    }
    const char* nose = R"({"v":1,"type":"face_style","nose_size":180})";
    FaceStyleUpdate n;
    TEST_ASSERT_TRUE(parseFaceStyle(nose, std::strlen(nose), n));
    TEST_ASSERT_TRUE(n.has_nose_size);
    TEST_ASSERT_EQUAL(180, n.nose_size);
    TEST_ASSERT_FALSE(n.has_nose);
    uint32_t c = 0;
    TEST_ASSERT_TRUE(parseHexColor("#00ff7F", c));
    TEST_ASSERT_EQUAL_HEX32(0x00FF7F, c);
    TEST_ASSERT_FALSE(parseHexColor(nullptr, c));
}

void test_parse_body_style_and_face_extras()
{
    const char* b = R"({"v":1,"type":"body_style","figure":"feminine","outfit":"dress","top":"#1FA59A","request_id":"pi-9"})";
    Inbound in;
    parseStr(b, in);
    TEST_ASSERT_EQUAL(InType::BodyStyle, in.type);
    BodyStyleUpdate u;
    TEST_ASSERT_TRUE(parseBodyStyle(b, std::strlen(b), u));
    TEST_ASSERT_EQUAL(static_cast<int>(Figure::Feminine), static_cast<int>(u.figure));
    TEST_ASSERT_EQUAL(static_cast<int>(Outfit::Dress), static_cast<int>(u.outfit));
    TEST_ASSERT_TRUE(u.has_top && !u.has_bottom);
    TEST_ASSERT_EQUAL_HEX32(0x1FA59A, u.top);
    const char* bad[] = {R"({"v":1,"type":"body_style"})", R"({"v":1,"type":"body_style","figure":"alien"})",
                         R"({"v":1,"type":"body_style","outfit":"cape"})", R"({"v":1,"type":"body_style","top":"teal"})"};
    for (const char* j : bad) {
        TEST_ASSERT_FALSE_MESSAGE(parseBodyStyle(j, std::strlen(j), u), j);
    }
    // The body's position (landscape), alone: mm left of the arm-fit place, 0..40.
    const char* shift = R"({"v":1,"type":"body_style","shift":31})";
    TEST_ASSERT_TRUE(parseBodyStyle(shift, std::strlen(shift), u));
    TEST_ASSERT_TRUE(u.has_shift && !u.has_figure);
    TEST_ASSERT_EQUAL_UINT8(31, u.shift_mm);
    for (const char* j : {R"({"v":1,"type":"body_style","shift":41})", R"({"v":1,"type":"body_style","shift":-1})",
                          R"({"v":1,"type":"body_style","shift":"26"})"}) {
        TEST_ASSERT_FALSE_MESSAGE(parseBodyStyle(j, std::strlen(j), u), j);
    }
    BodyStateReport report;
    report.shift_mm = 26;
    char out[kMaxMessage];
    TEST_ASSERT_TRUE(encodeBodyState(out, sizeof(out), report, 1, 0) > 0);
    TEST_ASSERT_NOT_NULL(std::strstr(out, "\"shift\":26"));
    const char* f = R"({"v":1,"type":"face_style","lashes":true,"lips":"#D0506A"})";
    FaceStyleUpdate fs;
    TEST_ASSERT_TRUE(parseFaceStyle(f, std::strlen(f), fs));
    TEST_ASSERT_TRUE(fs.has_lashes && fs.lashes && fs.has_lips);
    TEST_ASSERT_EQUAL_HEX32(0xD0506A, fs.lips);
    const char* sized = R"({"v":1,"type":"face_style","size":90})";
    TEST_ASSERT_TRUE(parseFaceStyle(sized, std::strlen(sized), fs));
    TEST_ASSERT_TRUE(fs.has_size);
    TEST_ASSERT_EQUAL_UINT8(90, fs.size_pct);
    const char* helmet = R"({"v":1,"type":"face_style","shape":"helmet","shell":"#F2F4F5","accent":"#5FD3CC"})";
    TEST_ASSERT_TRUE(parseFaceStyle(helmet, std::strlen(helmet), fs));
    TEST_ASSERT_EQUAL(static_cast<int>(FaceShape::Helmet), static_cast<int>(fs.shape));
    TEST_ASSERT_TRUE(fs.has_shell && fs.has_accent);
    TEST_ASSERT_EQUAL_HEX32(0x5FD3CC, fs.accent);
    const char* wh = R"({"v":1,"type":"face_style","width":100,"height":80})";
    TEST_ASSERT_TRUE(parseFaceStyle(wh, std::strlen(wh), fs));
    TEST_ASSERT_TRUE(fs.has_width && fs.has_height && !fs.has_size);
    TEST_ASSERT_EQUAL_UINT8(100, fs.width_pct);
    TEST_ASSERT_EQUAL_UINT8(80, fs.height_pct);
    const char* flat = R"({"v":1,"type":"face_style","height":59})";
    TEST_ASSERT_FALSE(parseFaceStyle(flat, std::strlen(flat), fs));
    const char* tiny = R"({"v":1,"type":"face_style","size":40})";
    TEST_ASSERT_FALSE(parseFaceStyle(tiny, std::strlen(tiny), fs));
    const char* robot = R"({"v":1,"type":"body_style","figure":"robot"})";
    TEST_ASSERT_TRUE(parseBodyStyle(robot, std::strlen(robot), u));
    TEST_ASSERT_EQUAL(static_cast<int>(Figure::Robot), static_cast<int>(u.figure));
    const char* modern = R"({"v":1,"type":"body_style","figure":"modern"})";
    TEST_ASSERT_TRUE(parseBodyStyle(modern, std::strlen(modern), u));
    TEST_ASSERT_EQUAL(static_cast<int>(Figure::Modern), static_cast<int>(u.figure));
    const char* scaled = R"({"v":1,"type":"body_style","scale":105})";
    TEST_ASSERT_TRUE(parseBodyStyle(scaled, std::strlen(scaled), u));
    TEST_ASSERT_TRUE(u.has_scale);
    TEST_ASSERT_EQUAL_UINT8(105, u.scale_pct);
    const char* huge = R"({"v":1,"type":"body_style","scale":150})";
    TEST_ASSERT_FALSE(parseBodyStyle(huge, std::strlen(huge), u));
    // The proportions (2026-12-12): each in its own range, anything outside refuses the message.
    BodyStyleUpdate sh;
    const char* shaped = R"({"v":1,"type":"body_style","torso_length":110,"hip_width":125})";
    TEST_ASSERT_TRUE(parseBodyStyle(shaped, std::strlen(shaped), sh));
    TEST_ASSERT_TRUE(sh.has_shape[kTorsoLength] && sh.has_shape[kHipWidth]);
    TEST_ASSERT_FALSE(sh.has_shape[kTorsoWidth] || sh.has_shape[kLegLength] || sh.has_shape[kLegWidth]);
    TEST_ASSERT_EQUAL_UINT8(110, sh.shape[kTorsoLength]);
    TEST_ASSERT_EQUAL_UINT8(125, sh.shape[kHipWidth]);
    const char* legs = R"({"v":1,"type":"body_style","leg_width":131})";
    TEST_ASSERT_FALSE(parseBodyStyle(legs, std::strlen(legs), u));
    const char* stub = R"({"v":1,"type":"body_style","torso_width":79})";
    TEST_ASSERT_FALSE(parseBodyStyle(stub, std::strlen(stub), u));
    const char* text = R"({"v":1,"type":"body_style","leg_length":"long"})";
    TEST_ASSERT_FALSE(parseBodyStyle(text, std::strlen(text), u));
    // body_state reports them back (the panel's sliders), only when set.
    char sbuf[kMaxMessage];
    BodyStateReport r;
    TEST_ASSERT_TRUE(encodeBodyState(sbuf, sizeof(sbuf), r, 1, 0) > 0);
    TEST_ASSERT_TRUE(reparse(sbuf)["hip_width"].isNull());
    r.has_shape            = true;
    r.shape[kLegLength]    = 115;
    TEST_ASSERT_TRUE(encodeBodyState(sbuf, sizeof(sbuf), r, 2, 0) > 0);
    JsonDocument sd = reparse(sbuf);
    TEST_ASSERT_EQUAL(115, sd["leg_length"].as<int>());
    TEST_ASSERT_EQUAL(100, sd["torso_width"].as<int>());
    TEST_ASSERT_TRUE(sd["heart"].isNull());
    // The shirt and the heart switch (2026-12-14).
    BodyStyleUpdate sw;
    const char* shirt = R"({"v":1,"type":"body_style","shirt":"tie","heart":false})";
    TEST_ASSERT_TRUE(parseBodyStyle(shirt, std::strlen(shirt), sw));
    TEST_ASSERT_TRUE(sw.has_shirt && sw.has_heart);
    TEST_ASSERT_EQUAL(static_cast<int>(Shirt::Tie), static_cast<int>(sw.shirt));
    TEST_ASSERT_FALSE(sw.heart);
    const char* tee = R"({"v":1,"type":"body_style","shirt":"tshirt"})";
    TEST_ASSERT_TRUE(parseBodyStyle(tee, std::strlen(tee), sw));
    TEST_ASSERT_EQUAL(static_cast<int>(Shirt::TShirt), static_cast<int>(sw.shirt));
    TEST_ASSERT_FALSE(sw.has_heart);
    const char* vest = R"({"v":1,"type":"body_style","shirt":"vest"})";
    TEST_ASSERT_FALSE(parseBodyStyle(vest, std::strlen(vest), u));
    const char* beat = R"({"v":1,"type":"body_style","heart":"on"})";
    TEST_ASSERT_FALSE(parseBodyStyle(beat, std::strlen(beat), u));
    r.heart = 0;
    TEST_ASSERT_TRUE(encodeBodyState(sbuf, sizeof(sbuf), r, 3, 0) > 0);
    TEST_ASSERT_FALSE(reparse(sbuf)["heart"].as<bool>());
    TEST_ASSERT_FALSE(reparse(sbuf)["heart"].isNull());
    const char* nolash = R"({"v":1,"type":"face_style","lashes":"yes"})";
    TEST_ASSERT_FALSE(parseFaceStyle(nolash, std::strlen(nolash), fs));
}

void test_parse_radar_cal()
{
    const char* m = R"({"v":1,"type":"radar_cal","x_sign":-1,"aim_deg":12.5,"offset_x_mm":-150,"offset_y_mm":40,"height_mm":120,"request_id":"pi-3"})";
    Inbound in;
    parseStr(m, in);
    TEST_ASSERT_EQUAL(InType::RadarCal, in.type);
    RadarCalUpdate u;
    TEST_ASSERT_TRUE(parseRadarCal(m, std::strlen(m), u));
    TEST_ASSERT_TRUE(u.has_x_sign && u.has_aim_deg && u.has_offset_x && u.has_offset_y && u.has_height);
    TEST_ASSERT_EQUAL_INT(-1, u.x_sign);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 12.5f, u.aim_deg);
    TEST_ASSERT_EQUAL_INT(-150, u.offset_x_mm);
    TEST_ASSERT_EQUAL_INT(40, u.offset_y_mm);
    TEST_ASSERT_EQUAL_INT(120, u.height_mm);
    TEST_ASSERT_FALSE(u.reset);

    const char* part = R"({"v":1,"type":"radar_cal","aim_deg":-3})";
    TEST_ASSERT_TRUE(parseRadarCal(part, std::strlen(part), u));
    TEST_ASSERT_TRUE(u.has_aim_deg && !u.has_x_sign && !u.has_offset_x);
    const char* reset = R"({"v":1,"type":"radar_cal","reset":true})";
    TEST_ASSERT_TRUE(parseRadarCal(reset, std::strlen(reset), u));
    TEST_ASSERT_TRUE(u.reset);

    const char* bad[] = {R"({"v":1,"type":"radar_cal"})", R"({"v":1,"type":"radar_cal","x_sign":0})",
                         R"({"v":1,"type":"radar_cal","x_sign":2})", R"({"v":1,"type":"radar_cal","aim_deg":60})",
                         R"({"v":1,"type":"radar_cal","aim_deg":"5"})", R"({"v":1,"type":"radar_cal","offset_x_mm":2500})",
                         R"({"v":1,"type":"radar_cal","offset_y_mm":1.5})", R"({"v":1,"type":"radar_cal","reset":1})"};
    for (const char* j : bad) {
        TEST_ASSERT_FALSE_MESSAGE(parseRadarCal(j, std::strlen(j), u), j);
    }
}

void test_parse_prompt_card()
{
    const char* m = R"({"type":"display_show","card":"prompt","id":"radar-cal","title":"Radar","text":"Stand in front","actions":[{"id":"next","label":"Ready"},{"id":"cancel"}]})";
    DisplayCard card;
    TEST_ASSERT_EQUAL(CardResult::Ok, parseDisplayCard(m, std::strlen(m), card));
    TEST_ASSERT_EQUAL(static_cast<int>(CardKind::Prompt), static_cast<int>(card.kind));
    TEST_ASSERT_EQUAL_UINT8(2, card.action_count);
    TEST_ASSERT_EQUAL_STRING("next", card.actions[0].id);
    TEST_ASSERT_EQUAL_STRING("Ready", card.actions[0].label);
    TEST_ASSERT_EQUAL_STRING("cancel", card.actions[1].label);  // the id stands in for a missing label

    auto parseCard = [&card](const char* s) { return parseDisplayCard(s, std::strlen(s), card); };
    // no id, no actions, too many actions, a bad action id, actions on a text card
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseCard(R"({"type":"display_show","card":"prompt","text":"x","actions":[{"id":"a"}]})"));
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseCard(R"({"type":"display_show","card":"prompt","id":"p","text":"x"})"));
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseCard(R"({"type":"display_show","card":"prompt","id":"p","text":"x","actions":[{"id":"a"},{"id":"b"},{"id":"c"},{"id":"d"}]})"));
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseCard(R"({"type":"display_show","card":"prompt","id":"p","text":"x","actions":[{"id":"Next!"}]})"));
    TEST_ASSERT_EQUAL(CardResult::Invalid, parseCard(R"({"type":"display_show","card":"text","text":"x","actions":[{"id":"a"}]})"));

    char buf[256];
    TEST_ASSERT_TRUE(encodeCardAction(buf, sizeof(buf), "radar-cal", "next", 4, 100) > 0);
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, buf));
    TEST_ASSERT_EQUAL_STRING("card_action", doc["type"]);
    TEST_ASSERT_EQUAL_STRING("radar-cal", doc["card_id"]);
    TEST_ASSERT_EQUAL_STRING("next", doc["action"]);
}

void test_presence_raw_and_state_radar_cal()
{
    PresenceReport p;
    p.count = 3;
    p.active = 0;
    p.calibrated = true;
    for (int i = 0; i < 3; ++i) {
        p.targets[i] = {true, static_cast<int16_t>(-32000 + i), static_cast<int16_t>(32000 - i), -32000, 65535,
                        static_cast<int16_t>(-32000 + i), static_cast<int16_t>(32000 - i)};
    }
    char buf[kMaxMessage];
    const size_t n = encodePresence(buf, sizeof(buf), p, UINT32_MAX, UINT32_MAX);
    TEST_ASSERT_TRUE(n > 0 && n < kMaxMessage);  // worst case still fits one frame
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, buf));
    TEST_ASSERT_TRUE(doc["calibrated"].as<bool>());
    TEST_ASSERT_EQUAL_INT(-32000, doc["list"][0]["rx_mm"].as<int>());

    StateReport st;
    st.radar_cal = {true, true, -1, 7.25f, -120, 30, 90};
    TEST_ASSERT_TRUE(encodeState(buf, sizeof(buf), st, 1, 2) > 0);
    doc.clear();
    TEST_ASSERT_FALSE(deserializeJson(doc, buf));
    TEST_ASSERT_EQUAL_INT(-1, doc["radar_cal"]["x_sign"].as<int>());
    TEST_ASSERT_FLOAT_WITHIN(0.06f, 7.3f, doc["radar_cal"]["aim_deg"].as<float>());
    TEST_ASSERT_EQUAL_INT(-120, doc["radar_cal"]["offset_x_mm"].as<int>());
    StateReport none;
    TEST_ASSERT_TRUE(encodeState(buf, sizeof(buf), none, 1, 2) > 0);
    TEST_ASSERT_NULL(std::strstr(buf, "radar_cal"));
    TEST_ASSERT_NULL(std::strstr(buf, "power"));
}

void test_privacy_state_and_report()
{
    bool on = false;
    const char* yes = R"({"v":1,"type":"privacy","on":true,"request_id":"pi-3"})";
    TEST_ASSERT_TRUE(parsePrivacyState(yes, std::strlen(yes), on));
    TEST_ASSERT_TRUE(on);
    const char* no = R"({"v":1,"type":"privacy","on":false})";
    TEST_ASSERT_TRUE(parsePrivacyState(no, std::strlen(no), on));
    TEST_ASSERT_FALSE(on);
    const char* bad = R"({"v":1,"type":"privacy","on":"yes"})";
    TEST_ASSERT_FALSE(parsePrivacyState(bad, std::strlen(bad), on));
    Inbound in;
    parseStr(yes, in);
    TEST_ASSERT_EQUAL(InType::Privacy, in.type);

    char buf[1024];
    StateReport st;
    encodeState(buf, sizeof(buf), st, 1, 2);
    TEST_ASSERT_NULL(std::strstr(buf, "privacy"));  // not heard yet: left out
    st.privacy = 1;
    encodeState(buf, sizeof(buf), st, 1, 2);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_TRUE(d["privacy"].as<bool>());
}

void test_parse_face_and_state_eye_contact()
{
    const char* m = R"({"v":1,"type":"face","seen":true,"x":0.25,"y":-0.1,"size":0.3,"score":0.92,"yaw":5.5,"pitch":-2,"ms":123456})";
    Inbound in;
    parseStr(m, in);
    TEST_ASSERT_EQUAL(InType::Face, in.type);
    FaceUpdate f;
    TEST_ASSERT_TRUE(parseFace(m, std::strlen(m), f));
    TEST_ASSERT_TRUE(f.seen);
    TEST_ASSERT_FLOAT_WITHIN(1e-4, 0.25f, f.x);
    TEST_ASSERT_FLOAT_WITHIN(1e-4, -0.1f, f.y);
    TEST_ASSERT_FLOAT_WITHIN(1e-4, 5.5f, f.yaw_deg);
    TEST_ASSERT_EQUAL_UINT32(123456, f.ms);
    const char* none = R"({"v":1,"type":"face","seen":false})";
    TEST_ASSERT_TRUE(parseFace(none, std::strlen(none), f));
    TEST_ASSERT_FALSE(f.seen);
    const char* bad = R"({"v":1,"type":"face","seen":true,"x":1.5,"y":0,"size":0.3,"score":0.9,"yaw":0,"pitch":0,"ms":1})";
    TEST_ASSERT_FALSE(parseFace(bad, std::strlen(bad), f));  // x out of range
    const char* nostamp = R"({"v":1,"type":"face","seen":true,"x":0,"y":0,"size":0.3,"score":0.9})";
    TEST_ASSERT_FALSE(parseFace(nostamp, std::strlen(nostamp), f));

    char buf[1024];
    StateReport st;
    st.eye_present = true;
    st.eye_active  = true;
    st.eye_yaw_deg = 3.24f;
    encodeState(buf, sizeof(buf), st, 1, 2);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_TRUE(d["eye_contact"]["active"].as<bool>());
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 3.2f, d["eye_contact"]["yaw"].as<float>());
}

void test_state_power()
{
    char buf[1024];
    StateReport st;
    st.power = {true, 5012, 4105, 87, 1, -1, 0};
    TEST_ASSERT_TRUE(encodeState(buf, sizeof(buf), st, 1, 2) > 0);
    JsonDocument d = reparse(buf);
    TEST_ASSERT_EQUAL_INT(5012, d["power"]["usb_mv"].as<int>());
    TEST_ASSERT_EQUAL_INT(4105, d["power"]["battery_mv"].as<int>());
    TEST_ASSERT_EQUAL_INT(87, d["power"]["battery_pct"].as<int>());
    TEST_ASSERT_TRUE(d["power"]["charging"].as<bool>());
    TEST_ASSERT_FALSE(d["power"]["base_mv"].is<int>());  // not known: left out
    st.power = {true, -1, -1, -1, -1, 7400, -120};
    encodeState(buf, sizeof(buf), st, 1, 2);
    d = reparse(buf);
    TEST_ASSERT_FALSE(d["power"]["usb_mv"].is<int>());
    TEST_ASSERT_FALSE(d["power"]["charging"].is<bool>());
    TEST_ASSERT_EQUAL_INT(7400, d["power"]["base_mv"].as<int>());
    TEST_ASSERT_EQUAL_INT(-120, d["power"]["base_ma"].as<int>());
}

void test_parse_track_and_state_attention()
{
    const char* m = R"({"v":1,"type":"track","enabled":true,"face_rise_mm":-350,"request_id":"pi-4"})";
    Inbound in;
    parseStr(m, in);
    TEST_ASSERT_EQUAL(InType::Track, in.type);
    TrackUpdate u;
    TEST_ASSERT_TRUE(parseTrack(m, std::strlen(m), u));
    TEST_ASSERT_TRUE(u.has_enabled && u.enabled && u.has_face_rise);
    TEST_ASSERT_EQUAL_INT(-350, u.face_rise_mm);
    const char* off = R"({"v":1,"type":"track","enabled":false})";
    TEST_ASSERT_TRUE(parseTrack(off, std::strlen(off), u));
    TEST_ASSERT_TRUE(u.has_enabled && !u.enabled && !u.has_face_rise);
    const char* bad[] = {R"({"v":1,"type":"track"})", R"({"v":1,"type":"track","enabled":"yes"})",
                         R"({"v":1,"type":"track","face_rise_mm":5000})", R"({"v":1,"type":"track","face_rise_mm":1.5})"};
    for (const char* j : bad) {
        TEST_ASSERT_FALSE_MESSAGE(parseTrack(j, std::strlen(j), u), j);
    }

    // The fullest state message still fits one frame.
    StateReport st;
    st.owner       = "MANUAL_GAZE";
    st.head_yaw_deg = -59.9f;
    st.head_pitch_deg = 24.9f;
    st.wifi_rssi   = -100;
    st.uptime_ms   = UINT32_MAX;
    st.free_heap   = UINT32_MAX;
    st.radar_cal   = {true, true, -1, -44.9f, -2000, -2000, -2000};
    st.attention   = {true, true, "temporarily_lost", true, 255, -32000, 32000, -2000, -2000, 4, 4, -179.9f, -89.9f, -1000};
    char buf[kMaxMessage];
    const size_t n = encodeState(buf, sizeof(buf), st, UINT32_MAX, UINT32_MAX);
    TEST_ASSERT_TRUE(n > 0 && n < kMaxMessage);
    JsonDocument doc;
    TEST_ASSERT_FALSE(deserializeJson(doc, buf));
    TEST_ASSERT_TRUE(doc["attention"]["enabled"].as<bool>());
    TEST_ASSERT_EQUAL_STRING("temporarily_lost", doc["attention"]["state"]);
    TEST_ASSERT_EQUAL_INT(-32000, doc["attention"]["x_mm"].as<int>());
    TEST_ASSERT_EQUAL_INT(-1000, doc["attention"]["face_rise_mm"].as<int>());
    // No target: the position fields are left out.
    st.attention.has_target = false;
    TEST_ASSERT_TRUE(encodeState(buf, sizeof(buf), st, 1, 2) > 0);
    doc.clear();
    TEST_ASSERT_FALSE(deserializeJson(doc, buf));
    TEST_ASSERT_TRUE(doc["attention"]["x_mm"].isNull());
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
    RUN_TEST(test_parse_speech);
    RUN_TEST(test_parse_mouth);
    RUN_TEST(test_parse_gesture);
    RUN_TEST(test_parse_face_style);
    RUN_TEST(test_face_style_refuses_bad_input);
    RUN_TEST(test_parse_body_style_and_face_extras);
    RUN_TEST(test_parse_radar_cal);
    RUN_TEST(test_parse_prompt_card);
    RUN_TEST(test_presence_raw_and_state_radar_cal);
    RUN_TEST(test_parse_track_and_state_attention);
    RUN_TEST(test_state_power);
    RUN_TEST(test_parse_face_and_state_eye_contact);
    RUN_TEST(test_privacy_state_and_report);
    RUN_TEST(test_malformed_and_missing_type);
    RUN_TEST(test_parse_hello_ack_and_pong);
    RUN_TEST(test_encode_hello);
    RUN_TEST(test_encode_presence_with_active_target);
    RUN_TEST(test_encode_presence_empty);
    RUN_TEST(test_encode_diag);
    RUN_TEST(test_encode_ack_and_pong);
    RUN_TEST(test_encode_state);
    RUN_TEST(test_buffer_too_small_returns_zero);
    RUN_TEST(test_parse_emotion);
    RUN_TEST(test_parse_emotion_defaults_and_unknown_name);
    RUN_TEST(test_emotion_names_round_trip);
    RUN_TEST(test_parse_display_clear);
    RUN_TEST(test_parse_display_card);
    RUN_TEST(test_parse_display_card_minimal);
    RUN_TEST(test_parse_display_card_radar);
    RUN_TEST(test_parse_radar_view);
    RUN_TEST(test_parse_listen_state);
    RUN_TEST(test_parse_top_touch);
    RUN_TEST(test_parse_privacy_request);
    RUN_TEST(test_parse_camera_key);
    RUN_TEST(test_pairing_and_login_messages);
    RUN_TEST(test_encode_hello_pairing_fields);
    RUN_TEST(test_parse_caption);
    RUN_TEST(test_parse_cost);
    RUN_TEST(test_listen_state_small_talk);
    RUN_TEST(test_still);
    RUN_TEST(test_parse_status_bar);
    RUN_TEST(test_parse_image_card);
    RUN_TEST(test_parse_display_card_refusals);
    RUN_TEST(test_parse_display_card_length_limits);
    RUN_TEST(test_encode_hello_role);
    RUN_TEST(test_encode_body_state);
    RUN_TEST(test_encode_body_state_minimal);
    RUN_TEST(test_encode_body_events);
    RUN_TEST(test_body_state_worst_case_fits_one_frame);
    return UNITY_END();
}
