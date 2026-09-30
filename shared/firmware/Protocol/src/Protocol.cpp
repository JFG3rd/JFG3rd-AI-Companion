#include "Protocol.h"

#include <ArduinoJson.h>

#include <cmath>
#include <cstring>

namespace proto {
namespace {

struct TypeEntry {
    const char* name;
    InType type;
};

constexpr TypeEntry kInboundTypes[] = {
    {"hello_ack", InType::HelloAck}, {"ping", InType::Ping},         {"pong", InType::Pong},
    {"look", InType::Look},          {"head", InType::Head},         {"auto", InType::Auto},
    {"selftest", InType::SelfTest},  {"get_diag", InType::GetDiag},  {"emotion", InType::Emotion},
    {"display_show", InType::DisplayShow}, {"display_clear", InType::DisplayClear},
    {"gesture", InType::Gesture},    {"face_style", InType::FaceStyle}, {"body_style", InType::BodyStyle},
    // Reserved for later milestones: accepted and ignored by current firmware.
    {"speech", InType::Reserved},    {"mouth", InType::Reserved},
};

// Indexed by the enum value; order must match Protocol.h.
constexpr const char* kEmotionNames[] = {"neutral", "happy",    "sad",    "surprised", "curious",
                                         "thinking", "sleepy",  "excited", "angry"};
constexpr const char* kPlayGestureNames[] = {"tantrum", "thinking"};  // `gesture` message (touch gestures below)
constexpr const char* kScreenNames[]  = {"body", "card", "setup"};
constexpr const char* kNetNames[]     = {nullptr, "wifi", "eth", "ap"};
constexpr const char* kGestureNames[] = {"tap", "long_press", "swipe_left", "swipe_right"};
constexpr const char* kRegionNames[]  = {"heart", "torso", "arm_left", "arm_right", "card", "none"};
constexpr const char* kKeyNames[]     = {"talk", "privacy"};
constexpr const char* kActionNames[]  = {"click", "long_press"};

InType lookupType(const char* name)
{
    for (const auto& e : kInboundTypes) {
        if (std::strcmp(e.name, name) == 0) {
            return e.type;
        }
    }
    if (std::strncmp(name, "audio_", 6) == 0) {
        return InType::Reserved;
    }
    return InType::Unknown;
}

void copyString(char* dst, size_t cap, const char* src)
{
    if (src == nullptr) {
        dst[0] = '\0';
        return;
    }
    std::strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
}

// Copies an optional string field. False when it is present but not a string
// or does not fit (the Pi enforces the same limits, so this means a bad sender).
bool copyOptionalString(JsonVariantConst v, char* dst, size_t cap)
{
    dst[0] = '\0';
    if (v.isNull()) {
        return true;
    }
    const char* s = v.as<const char*>();
    if (s == nullptr || std::strlen(s) >= cap) {
        return false;
    }
    std::memcpy(dst, s, std::strlen(s) + 1);
    return true;
}

float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}
bool readFiniteFloat(JsonVariantConst v, float& out)
{
    if (!v.is<float>()) {
        return false;
    }
    const float f = v.as<float>();
    if (!std::isfinite(f)) {
        return false;
    }
    out = f;
    return true;
}

float round1(float v)
{
    return std::round(v * 10.0f) / 10.0f;
}

void envelope(JsonDocument& doc, const char* type, uint32_t seq, uint32_t t_ms)
{
    doc["v"]    = kVersion;
    doc["type"] = type;
    doc["seq"]  = seq;
    doc["t_ms"] = t_ms;
}

size_t finish(const JsonDocument& doc, char* buf, size_t cap)
{
    if (doc.overflowed() || cap == 0) {
        return 0;
    }
    const size_t needed = measureJson(doc);
    if (needed + 1 > cap) {
        return 0;
    }
    return serializeJson(doc, buf, cap);
}

}  // namespace

const char* toString(InType t)
{
    switch (t) {
        case InType::HelloAck:
            return "hello_ack";
        case InType::Ping:
            return "ping";
        case InType::Pong:
            return "pong";
        case InType::Look:
            return "look";
        case InType::Head:
            return "head";
        case InType::Auto:
            return "auto";
        case InType::SelfTest:
            return "selftest";
        case InType::GetDiag:
            return "get_diag";
        case InType::Emotion:
            return "emotion";
        case InType::Gesture:
            return "gesture";
        case InType::FaceStyle:
            return "face_style";
        case InType::BodyStyle:
            return "body_style";
        case InType::DisplayShow:
            return "display_show";
        case InType::DisplayClear:
            return "display_clear";
        case InType::Reserved:
            return "reserved";
        case InType::Unknown:
        default:
            return "unknown";
    }
}

const char* toString(Emotion e)
{
    const auto i = static_cast<size_t>(e);
    return i < sizeof(kEmotionNames) / sizeof(kEmotionNames[0]) ? kEmotionNames[i] : "neutral";
}

const char* toString(Gesture g)
{
    const size_t i = static_cast<size_t>(g);
    return i < sizeof(kPlayGestureNames) / sizeof(kPlayGestureNames[0]) ? kPlayGestureNames[i] : "tantrum";
}

bool gestureFromString(const char* name, Gesture& out)
{
    if (name == nullptr) {
        return false;
    }
    for (size_t i = 0; i < sizeof(kPlayGestureNames) / sizeof(kPlayGestureNames[0]); ++i) {
        if (std::strcmp(kPlayGestureNames[i], name) == 0) {
            out = static_cast<Gesture>(i);
            return true;
        }
    }
    return false;
}

bool emotionFromString(const char* name, Emotion& out)
{
    if (name == nullptr) {
        return false;
    }
    for (size_t i = 0; i < sizeof(kEmotionNames) / sizeof(kEmotionNames[0]); ++i) {
        if (std::strcmp(kEmotionNames[i], name) == 0) {
            out = static_cast<Emotion>(i);
            return true;
        }
    }
    return false;
}

ParseResult parse(const char* json, size_t len, Inbound& out)
{
    out = Inbound{};

    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return ParseResult::Malformed;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();

    const char* type = obj["type"].as<const char*>();
    if (type == nullptr) {
        return ParseResult::MissingType;
    }
    copyString(out.type_name, sizeof(out.type_name), type);
    out.type = lookupType(type);
    out.v    = obj["v"] | 0;
    out.seq  = obj["seq"] | 0u;
    out.t_ms = obj["t_ms"] | 0u;
    copyString(out.request_id, sizeof(out.request_id), obj["request_id"].as<const char*>());

    switch (out.type) {
        case InType::HelloAck:
            out.accepted = obj["accepted"] | false;
            out.proto    = obj["proto"] | 0;
            break;
        case InType::Pong:
            out.echo_t_ms = obj["echo_t_ms"] | 0u;
            break;
        case InType::Look:
            out.valid = readFiniteFloat(obj["x"], out.x) && readFiniteFloat(obj["y"], out.y);
            break;
        case InType::Head: {
            out.valid = readFiniteFloat(obj["yaw_deg"], out.yaw_deg) && readFiniteFloat(obj["pitch_deg"], out.pitch_deg);
            float speed = 0.5f;
            if (readFiniteFloat(obj["speed"], speed)) {
                out.speed = speed < 0.0f ? 0.0f : (speed > 1.0f ? 1.0f : speed);
            }
            break;
        }
        case InType::Emotion: {
            out.valid = emotionFromString(obj["name"].as<const char*>(), out.emotion);
            float f   = 0.0f;
            if (readFiniteFloat(obj["intensity"], f)) {
                out.intensity = clampf(f, 0.0f, 1.0f);
            }
            if (readFiniteFloat(obj["valence"], f)) {
                out.has_valence = true;
                out.valence     = clampf(f, -1.0f, 1.0f);
            }
            if (readFiniteFloat(obj["arousal"], f)) {
                out.has_arousal = true;
                out.arousal     = clampf(f, 0.0f, 1.0f);
            }
            break;
        }
        case InType::Gesture: {
            // An unknown gesture name is not an error for the link: valid = false,
            // and the device acks "invalid_fields" if the sender asked.
            out.valid = gestureFromString(obj["name"].as<const char*>(), out.gesture);
            float f   = 0.0f;
            if (readFiniteFloat(obj["intensity"], f)) {
                out.intensity = clampf(f, 0.0f, 1.0f);
            }
            break;
        }
        case InType::DisplayShow:
        case InType::DisplayClear:
            out.valid = copyOptionalString(obj["id"], out.card_id, sizeof(out.card_id));
            break;
        default:
            break;
    }
    return ParseResult::Ok;
}

CardResult parseDisplayCard(const char* json, size_t len, DisplayCard& out)
{
    out = DisplayCard{};

    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return CardResult::Malformed;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    const char* type    = obj["type"].as<const char*>();
    if (type == nullptr || std::strcmp(type, "display_show") != 0) {
        return CardResult::Malformed;
    }

    const char* kind = obj["card"].as<const char*>();
    if (kind == nullptr || std::strcmp(kind, "text") != 0) {
        return CardResult::Unsupported;
    }
    out.kind = CardKind::Text;

    // Text is required; id, title and ttl_s are optional. Nothing is truncated:
    // a field that does not fit is refused, like the Pi refuses to send it.
    if (!obj["text"].is<const char*>() || !copyOptionalString(obj["text"], out.text, sizeof(out.text)) ||
        !copyOptionalString(obj["id"], out.id, sizeof(out.id)) ||
        !copyOptionalString(obj["title"], out.title, sizeof(out.title))) {
        return CardResult::Invalid;
    }
    JsonVariantConst ttl = obj["ttl_s"];
    if (!ttl.isNull()) {
        if (!ttl.is<int64_t>() || ttl.as<int64_t>() < 0 || ttl.as<int64_t>() > kCardTtlMaxS) {
            return CardResult::Invalid;
        }
        out.ttl_s = static_cast<uint32_t>(ttl.as<int64_t>());
    }
    return CardResult::Ok;
}

bool parseHexColor(const char* s, uint32_t& out)
{
    if (s == nullptr || s[0] != '#' || std::strlen(s) != 7) {
        return false;
    }
    uint32_t v = 0;
    for (int i = 1; i < 7; ++i) {
        const char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
        else return false;
        v = (v << 4) | d;
    }
    out = v;
    return true;
}

namespace {
constexpr const char* kFaceShapeNames[] = {"full", "oval", "round", "square"};
constexpr const char* kHairNames[]      = {"none", "short", "bangs", "long", "bun", "spiky"};
constexpr const char* kNoseNames[]      = {"none", "button", "dot", "triangle", "round"};

template <size_t N>
bool nameIndex(JsonVariantConst v, const char* const (&names)[N], uint8_t& out)
{
    const char* s = v.as<const char*>();
    if (!v.is<const char*>() || s == nullptr) return false;
    for (size_t i = 0; i < N; ++i) {
        if (std::strcmp(names[i], s) == 0) {
            out = static_cast<uint8_t>(i);
            return true;
        }
    }
    return false;
}
}  // namespace

bool parseFaceStyle(const char* json, size_t len, FaceStyleUpdate& out)
{
    out = FaceStyleUpdate{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    const char* type    = obj["type"].as<const char*>();
    if (type == nullptr || std::strcmp(type, "face_style") != 0) {
        return false;
    }
    struct ColorField {
        const char* key;
        bool* has;
        uint32_t* value;
    };
    const ColorField colors[] = {{"face", &out.has_face, &out.face},
                                 {"background", &out.has_background, &out.background},
                                 {"eyes", &out.has_eyes, &out.eyes},
                                 {"pupils", &out.has_pupils, &out.pupils},
                                 {"features", &out.has_features, &out.features},
                                 {"hair_color", &out.has_hair_color, &out.hair_color},
                                 {"lips", &out.has_lips, &out.lips}};
    bool any = false;
    for (const ColorField& f : colors) {
        JsonVariantConst v = obj[f.key];
        if (v.isNull()) continue;
        if (!v.is<const char*>() || !parseHexColor(v.as<const char*>(), *f.value)) return false;
        *f.has = true;
        any    = true;
    }
    uint8_t idx = 0;
    if (!obj["shape"].isNull()) {
        if (!nameIndex(obj["shape"], kFaceShapeNames, idx)) return false;
        out.has_shape = true;
        out.shape     = static_cast<FaceShape>(idx);
        any           = true;
    }
    if (!obj["hair"].isNull()) {
        if (!nameIndex(obj["hair"], kHairNames, idx)) return false;
        out.has_hair = true;
        out.hair     = static_cast<HairStyle>(idx);
        any          = true;
    }
    JsonVariantConst nose = obj["nose"];
    if (!nose.isNull()) {
        if (nose.is<bool>()) {
            out.nose = nose.as<bool>() ? NoseShape::Button : NoseShape::None;
        } else if (nameIndex(nose, kNoseNames, idx)) {
            out.nose = static_cast<NoseShape>(idx);
        } else {
            return false;
        }
        out.has_nose = true;
        any          = true;
    }
    JsonVariantConst brows = obj["brows"];
    if (!brows.isNull()) {
        if (!brows.is<bool>()) return false;
        out.has_brows = true;
        out.brows     = brows.as<bool>();
        any           = true;
    }
    JsonVariantConst lashes = obj["lashes"];
    if (!lashes.isNull()) {
        if (!lashes.is<bool>()) return false;
        out.has_lashes = true;
        out.lashes     = lashes.as<bool>();
        any            = true;
    }
    JsonVariantConst r = obj["reset"];
    if (!r.isNull()) {
        if (!r.is<bool>()) return false;
        out.reset = r.as<bool>();
        any       = any || out.reset;
    }
    return any;
}

namespace {
constexpr const char* kFigureNames[] = {"neutral", "masculine", "feminine"};
constexpr const char* kOutfitNames[] = {"pants", "skirt", "dress"};
}  // namespace

bool parseBodyStyle(const char* json, size_t len, BodyStyleUpdate& out)
{
    out = BodyStyleUpdate{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    const char* type    = obj["type"].as<const char*>();
    if (type == nullptr || std::strcmp(type, "body_style") != 0) {
        return false;
    }
    bool any    = false;
    uint8_t idx = 0;
    if (!obj["figure"].isNull()) {
        if (!nameIndex(obj["figure"], kFigureNames, idx)) return false;
        out.has_figure = true;
        out.figure     = static_cast<Figure>(idx);
        any            = true;
    }
    if (!obj["outfit"].isNull()) {
        if (!nameIndex(obj["outfit"], kOutfitNames, idx)) return false;
        out.has_outfit = true;
        out.outfit     = static_cast<Outfit>(idx);
        any            = true;
    }
    struct ColorField {
        const char* key;
        bool* has;
        uint32_t* value;
    };
    const ColorField colors[] = {{"top", &out.has_top, &out.top}, {"bottom", &out.has_bottom, &out.bottom}};
    for (const ColorField& f : colors) {
        JsonVariantConst v = obj[f.key];
        if (v.isNull()) continue;
        if (!v.is<const char*>() || !parseHexColor(v.as<const char*>(), *f.value)) return false;
        *f.has = true;
        any    = true;
    }
    JsonVariantConst r = obj["reset"];
    if (!r.isNull()) {
        if (!r.is<bool>()) return false;
        out.reset = r.as<bool>();
        any       = any || out.reset;
    }
    return any;
}

const char* ackError(CardResult r)
{
    switch (r) {
        case CardResult::Ok:
            return nullptr;
        case CardResult::Unsupported:
            return "unsupported_card";
        case CardResult::Malformed:
        case CardResult::Invalid:
        default:
            return "invalid_fields";
    }
}

size_t encodeHello(char* buf, size_t cap, const HelloInfo& info, uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "hello", seq, t_ms);
    doc["device_id"] = info.device_id;
    doc["fw"]        = info.firmware;
    doc["proto_min"] = kMinVersion;
    doc["proto_max"] = kMaxVersion;
    JsonArray caps   = doc["caps"].to<JsonArray>();
    for (size_t i = 0; i < info.caps_count; ++i) {
        caps.add(info.caps[i]);
    }
    if (info.role != nullptr) {
        doc["role"] = info.role;
    }
    return finish(doc, buf, cap);
}

size_t encodePresence(char* buf, size_t cap, const PresenceReport& p, uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "presence", seq, t_ms);
    doc["targets"]       = p.count;
    doc["active_target"] = p.active;
    doc["provisional"]   = p.provisional;
    if (p.active >= 0 && p.active < 3 && p.targets[p.active].valid) {
        const TargetReport& a = p.targets[p.active];
        doc["x_mm"]           = a.x_mm;
        doc["y_mm"]           = a.y_mm;
        doc["speed_cm_s"]     = a.speed_cm_s;
    }
    JsonArray list = doc["list"].to<JsonArray>();
    for (int i = 0; i < 3; ++i) {
        const TargetReport& t = p.targets[i];
        if (!t.valid) {
            continue;
        }
        JsonObject o    = list.add<JsonObject>();
        o["id"]         = i;
        o["x_mm"]       = t.x_mm;
        o["y_mm"]       = t.y_mm;
        o["speed_cm_s"] = t.speed_cm_s;
        o["res_mm"]     = t.resolution_mm;
    }
    return finish(doc, buf, cap);
}

size_t encodeState(char* buf, size_t cap, const StateReport& s, uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "state", seq, t_ms);
    doc["tracking"]        = s.tracking;
    doc["speaking"]        = s.speaking;
    doc["owner"]           = s.owner;
    doc["selftest"]        = s.selftest_active;
    doc["ota"]             = s.ota_active;
    doc["torque"]          = s.torque_enabled;
    JsonObject head        = doc["head"].to<JsonObject>();
    head["yaw_deg"]        = round1(s.head_yaw_deg);
    head["pitch_deg"]      = round1(s.head_pitch_deg);
    doc["wifi_rssi"]       = s.wifi_rssi;
    doc["uptime_ms"]       = s.uptime_ms;
    doc["free_heap"]       = s.free_heap;
    return finish(doc, buf, cap);
}

size_t encodeDiag(char* buf, size_t cap, const RadarDiagReport& radar, const LinkDiagReport& link,
                  const char* request_id, uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "diag", seq, t_ms);
    if (request_id != nullptr && request_id[0] != '\0') {
        doc["request_id"] = request_id;
    }
    JsonObject r               = doc["radar"].to<JsonObject>();
    r["status"]                = radar.status;
    r["bytes_received"]        = radar.bytes_received;
    r["valid_frames"]          = radar.valid_frames;
    r["invalid_frames"]        = radar.invalid_frames;
    r["resync_count"]          = radar.resync_count;
    if (radar.last_frame_age_ms == UINT32_MAX) {
        r["last_frame_age_ms"] = nullptr;
    } else {
        r["last_frame_age_ms"] = radar.last_frame_age_ms;
    }
    r["frame_rate_hz"]         = round1(radar.frame_rate_hz);
    r["detected_target_count"] = radar.detected_target_count;

    JsonObject l      = doc["link"].to<JsonObject>();
    l["ws_connects"]  = link.ws_connects;
    if (link.rtt_ms >= 0) {
        l["rtt_ms"] = link.rtt_ms;
    } else {
        l["rtt_ms"] = nullptr;
    }
    l["tx_dropped"]   = link.tx_dropped;
    l["rx_dropped"]   = link.rx_dropped;
    return finish(doc, buf, cap);
}

size_t encodePing(char* buf, size_t cap, const char* request_id, uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "ping", seq, t_ms);
    doc["request_id"] = request_id;
    return finish(doc, buf, cap);
}

size_t encodePong(char* buf, size_t cap, const char* request_id, uint32_t echo_t_ms, uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "pong", seq, t_ms);
    if (request_id != nullptr && request_id[0] != '\0') {
        doc["request_id"] = request_id;
    }
    doc["echo_t_ms"] = echo_t_ms;
    return finish(doc, buf, cap);
}

size_t encodeAck(char* buf, size_t cap, const char* request_id, const char* for_type, bool ok, const char* error,
                 uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "ack", seq, t_ms);
    doc["request_id"] = request_id;
    doc["for"]        = for_type;
    doc["ok"]         = ok;
    if (!ok && error != nullptr) {
        doc["error"] = error;
    }
    return finish(doc, buf, cap);
}

size_t encodeBodyState(char* buf, size_t cap, const BodyStateReport& s, uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "body_state", seq, t_ms);
    doc["screen"]  = kScreenNames[static_cast<size_t>(s.screen)];
    doc["emotion"] = toString(s.emotion);
    if (s.card_id != nullptr && s.card_id[0] != '\0') {
        doc["card_id"] = s.card_id;
    }
    doc["privacy"]    = s.privacy;
    doc["fps"]        = round1(s.fps < 0.0f ? 0.0f : s.fps);
    doc["free_heap"]  = s.free_heap;
    doc["free_psram"] = s.free_psram;
    doc["uptime_ms"]  = s.uptime_ms;
    if (s.net != BodyNet::None) {
        doc["net"] = kNetNames[static_cast<size_t>(s.net)];
        if (s.net == BodyNet::Wifi) {
            doc["wifi_rssi"] = s.wifi_rssi;
        }
        if (s.ip != nullptr && s.ip[0] != '\0') {
            doc["ip"] = s.ip;
        }
    }
    doc["touches"] = s.touches;

    JsonObject l     = doc["link"].to<JsonObject>();
    l["ws_connects"] = s.link.ws_connects;
    if (s.link.rtt_ms >= 0) {
        l["rtt_ms"] = s.link.rtt_ms;
    } else {
        l["rtt_ms"] = nullptr;
    }
    l["tx_dropped"] = s.link.tx_dropped;
    l["rx_dropped"] = s.link.rx_dropped;
    return finish(doc, buf, cap);
}

size_t encodeTouch(char* buf, size_t cap, TouchGesture gesture, TouchRegion region, int32_t x, int32_t y,
                   uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "touch", seq, t_ms);
    doc["gesture"] = kGestureNames[static_cast<size_t>(gesture)];
    doc["region"]  = kRegionNames[static_cast<size_t>(region)];
    if (x >= 0 && y >= 0) {
        doc["x"] = x;
        doc["y"] = y;
    }
    return finish(doc, buf, cap);
}

size_t encodeButton(char* buf, size_t cap, ButtonKey key, ButtonAction action, uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "button", seq, t_ms);
    doc["key"]    = kKeyNames[static_cast<size_t>(key)];
    doc["action"] = kActionNames[static_cast<size_t>(action)];
    return finish(doc, buf, cap);
}

size_t encodePrivacy(char* buf, size_t cap, bool on, uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "privacy", seq, t_ms);
    doc["on"] = on;
    return finish(doc, buf, cap);
}

}  // namespace proto
