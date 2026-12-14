#include "Protocol.h"

#include <ArduinoJson.h>

#include <cctype>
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
    {"radar_cal", InType::RadarCal}, {"track", InType::Track},       {"mouth", InType::Mouth},
    {"radar_view", InType::RadarView}, {"listen_state", InType::ListenState},
    {"top_touch", InType::TopTouch}, {"privacy", InType::Privacy},
    {"caption", InType::Caption},    {"cost", InType::Cost},         {"status_bar", InType::StatusBar},
    {"speech", InType::Speech},      {"camera_key", InType::CameraKey},
    {"cert", InType::Cert},          {"auth_config", InType::AuthConfig},
    {"face", InType::Face},          {"still", InType::Still},
};

// Indexed by the enum value; order must match Protocol.h.
constexpr const char* kEmotionNames[] = {"neutral", "happy",    "sad",    "surprised", "curious",
                                         "thinking", "sleepy",  "excited", "angry"};
constexpr const char* kPlayGestureNames[] = {"tantrum", "thinking", "nod",    "shake",
                                             "tilt",    "recoil",   "lean_in", "look_away"};  // `gesture` message (touch gestures below)
constexpr const char* kScreenNames[]  = {"body", "card", "setup"};
constexpr const char* kNetNames[]     = {nullptr, "wifi", "eth", "ap"};
constexpr const char* kGestureNames[] = {"tap", "long_press", "swipe_left", "swipe_right"};
constexpr const char* kRegionNames[]  = {"heart", "torso", "arm_left", "arm_right", "card", "none", "face"};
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
        case InType::RadarCal:
            return "radar_cal";
        case InType::Track:
            return "track";
        case InType::Mouth:
            return "mouth";
        case InType::RadarView:
            return "radar_view";
        case InType::ListenState:
            return "listen_state";
        case InType::TopTouch:
            return "top_touch";
        case InType::Privacy:
            return "privacy";
        case InType::Caption:
            return "caption";
        case InType::Cost:
            return "cost";
        case InType::StatusBar:
            return "status_bar";
        case InType::Speech:
            return "speech";
        case InType::CameraKey:
            return "camera_key";
        case InType::Cert:
            return "cert";
        case InType::Face:
            return "face";
        case InType::Still:
            return "still";
        case InType::AuthConfig:
            return "auth_config";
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
            out.pairing  = !out.accepted && obj["error"].is<const char*>() &&
                          std::strcmp(obj["error"].as<const char*>(), "pairing") == 0;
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
        case InType::Mouth: {
            float f   = 0.0f;
            out.valid = readFiniteFloat(obj["open"], f);
            out.mouth_open = out.valid ? clampf(f, 0.0f, 1.0f) : 0.0f;
            break;
        }
        case InType::Speech: {
            const char* st = obj["state"].as<const char*>();
            out.valid      = st != nullptr;
            if (out.valid) {
                if (std::strcmp(st, "start") == 0) {
                    out.speech = SpeechState::Start;
                } else if (std::strcmp(st, "phrase") == 0) {
                    out.speech = SpeechState::Phrase;
                } else if (std::strcmp(st, "stop") == 0) {
                    out.speech = SpeechState::Stop;
                } else {
                    out.valid = false;
                }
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
    if (kind != nullptr && std::strcmp(kind, "text") == 0) {
        out.kind = CardKind::Text;
    } else if (kind != nullptr && std::strcmp(kind, "prompt") == 0) {
        out.kind = CardKind::Prompt;
    } else if (kind != nullptr && std::strcmp(kind, "image") == 0) {
        out.kind = CardKind::Image;
    } else {
        return CardResult::Unsupported;
    }

    // Text is required; id, title and ttl_s are optional. Nothing is truncated:
    // a field that does not fit is refused, like the Pi refuses to send it.
    if (out.kind == CardKind::Image) {
        // A path the Pi drew the card at: "/card/" and 8..40 of [A-Za-z0-9_-]; text optional.
        if (!obj["path"].is<const char*>() || !copyOptionalString(obj["path"], out.path, sizeof(out.path)) ||
            std::strncmp(out.path, "/card/", 6) != 0) {
            return CardResult::Invalid;
        }
        const size_t n = std::strlen(out.path + 6);
        if (n < 8 || n > 40) return CardResult::Invalid;
        for (const char* c = out.path + 6; *c; ++c) {
            if (!(std::isalnum(static_cast<unsigned char>(*c)) || *c == '_' || *c == '-')) return CardResult::Invalid;
        }
        JsonVariantConst full = obj["full"];
        if (!full.isNull()) {
            if (!full.is<bool>()) return CardResult::Invalid;
            out.full = full.as<bool>();
        }
        if (!obj["radar"].isNull() || !obj["actions"].isNull()) return CardResult::Invalid;
    } else if (!obj["text"].is<const char*>()) {
        return CardResult::Invalid;
    }
    if (!copyOptionalString(obj["text"], out.text, sizeof(out.text)) ||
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
    if (out.kind == CardKind::Prompt) {
        // A prompt needs an id (card_action names it) and 1..3 actions {id, label}.
        JsonArrayConst actions = obj["actions"].as<JsonArrayConst>();
        if (out.id[0] == '\0' || actions.isNull() || actions.size() == 0 || actions.size() > kCardMaxActions) {
            return CardResult::Invalid;
        }
        for (JsonVariantConst a : actions) {
            CardAction& dst = out.actions[out.action_count];
            if (!a["id"].is<const char*>() || !copyOptionalString(a["id"], dst.id, sizeof(dst.id)) ||
                !copyOptionalString(a["label"], dst.label, sizeof(dst.label)) || dst.id[0] == '\0') {
                return CardResult::Invalid;
            }
            for (const char* c = dst.id; *c; ++c) {
                if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_')) return CardResult::Invalid;
            }
            if (dst.label[0] == '\0') std::memcpy(dst.label, dst.id, std::strlen(dst.id) + 1);
            ++out.action_count;
        }
    } else if (!obj["actions"].isNull()) {
        return CardResult::Invalid;
    }
    JsonVariantConst radar = obj["radar"];
    if (!radar.isNull()) {
        if (!radar.is<bool>()) {
            return CardResult::Invalid;
        }
        out.radar = radar.as<bool>();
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
constexpr const char* kFaceShapeNames[] = {"full", "oval", "round", "square", "helmet"};
constexpr const char* kHairNames[]      = {"none", "short", "bangs", "long", "bun", "spiky"};
constexpr const char* kNoseNames[]      = {"none", "button", "dot", "triangle", "round", "natural"};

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
                                 {"lips", &out.has_lips, &out.lips},
                                 {"shell", &out.has_shell, &out.shell},
                                 {"accent", &out.has_accent, &out.accent}};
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
    struct PctField {
        const char* key;
        bool* has;
        uint8_t* value;
    };
    const PctField pcts[] = {{"size", &out.has_size, &out.size_pct},
                             {"width", &out.has_width, &out.width_pct},
                             {"height", &out.has_height, &out.height_pct}};
    for (const PctField& f : pcts) {
        JsonVariantConst v = obj[f.key];
        if (v.isNull()) continue;
        if (!v.is<int32_t>() || v.as<int32_t>() < 60 || v.as<int32_t>() > 100) return false;
        *f.has   = true;
        *f.value = static_cast<uint8_t>(v.as<int32_t>());
        any      = true;
    }
    JsonVariantConst ns = obj["nose_size"];
    if (!ns.isNull()) {
        if (!ns.is<int32_t>() || ns.as<int32_t>() < kNoseSizeMin || ns.as<int32_t>() > kNoseSizeMax) return false;
        out.has_nose_size = true;
        out.nose_size     = static_cast<uint16_t>(ns.as<int32_t>());
        any               = true;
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
constexpr const char* kFigureNames[] = {"neutral", "masculine", "feminine", "robot", "modern"};
constexpr const char* kOutfitNames[] = {"pants", "skirt", "dress"};
constexpr const char* kShirtNames[]  = {"plain", "longsleeve", "shortsleeve", "tie", "turtleneck", "tshirt"};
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
    if (!obj["shirt"].isNull()) {
        if (!nameIndex(obj["shirt"], kShirtNames, idx)) return false;
        out.has_shirt = true;
        out.shirt     = static_cast<Shirt>(idx);
        any           = true;
    }
    JsonVariantConst ht = obj["heart"];
    if (!ht.isNull()) {
        if (!ht.is<bool>()) return false;
        out.has_heart = true;
        out.heart     = ht.as<bool>();
        any           = true;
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
    JsonVariantConst sc = obj["scale"];
    if (!sc.isNull()) {
        if (!sc.is<int32_t>() || sc.as<int32_t>() < 70 || sc.as<int32_t>() > 110) return false;
        out.has_scale = true;
        out.scale_pct = static_cast<uint8_t>(sc.as<int32_t>());
        any           = true;
    }
    JsonVariantConst sh = obj["shift"];
    if (!sh.isNull()) {
        if (!sh.is<int32_t>() || sh.as<int32_t>() < 0 || sh.as<int32_t>() > kBodyShiftMaxMm) return false;
        out.has_shift = true;
        out.shift_mm  = static_cast<uint8_t>(sh.as<int32_t>());
        any           = true;
    }
    for (int i = 0; i < kBodyShapeCount; ++i) {
        const BodyShapeField& f = kBodyShapeFields[i];
        JsonVariantConst v      = obj[f.name];
        if (v.isNull()) continue;
        if (!v.is<int32_t>() || v.as<int32_t>() < f.min_pct || v.as<int32_t>() > f.max_pct) return false;
        out.has_shape[i] = true;
        out.shape[i]     = static_cast<uint8_t>(v.as<int32_t>());
        any              = true;
    }
    JsonVariantConst r = obj["reset"];
    if (!r.isNull()) {
        if (!r.is<bool>()) return false;
        out.reset = r.as<bool>();
        any       = any || out.reset;
    }
    return any;
}

bool parseRadarCal(const char* json, size_t len, RadarCalUpdate& out)
{
    out = RadarCalUpdate{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    const char* type    = obj["type"].as<const char*>();
    if (type == nullptr || std::strcmp(type, "radar_cal") != 0) {
        return false;
    }
    bool any = false;
    JsonVariantConst v = obj["x_sign"];
    if (!v.isNull()) {
        if (!v.is<int>() || (v.as<int>() != 1 && v.as<int>() != -1)) return false;
        out.has_x_sign = true;
        out.x_sign     = static_cast<int8_t>(v.as<int>());
        any            = true;
    }
    v = obj["aim_deg"];
    if (!v.isNull()) {
        if (!(v.is<float>() || v.is<int>())) return false;
        const float a = v.as<float>();
        if (!std::isfinite(a) || a < -kRadarCalAimMaxDeg || a > kRadarCalAimMaxDeg) return false;
        out.has_aim_deg = true;
        out.aim_deg     = a;
        any             = true;
    }
    struct IntField {
        const char* key;
        int32_t lo, hi;
        bool* has;
        int16_t* value;
    };
    const IntField ints[] = {
        {"offset_x_mm", -kRadarCalOffsetMaxMm, kRadarCalOffsetMaxMm, &out.has_offset_x, &out.offset_x_mm},
        {"offset_y_mm", -kRadarCalOffsetMaxMm, kRadarCalOffsetMaxMm, &out.has_offset_y, &out.offset_y_mm},
        {"height_mm", -kRadarCalHeightMaxMm, kRadarCalHeightMaxMm, &out.has_height, &out.height_mm},
    };
    for (const IntField& f : ints) {
        v = obj[f.key];
        if (v.isNull()) continue;
        if (!v.is<int32_t>() || v.as<int32_t>() < f.lo || v.as<int32_t>() > f.hi) return false;
        *f.has   = true;
        *f.value = static_cast<int16_t>(v.as<int32_t>());
        any      = true;
    }
    v = obj["reset"];
    if (!v.isNull()) {
        if (!v.is<bool>()) return false;
        out.reset = v.as<bool>();
        any       = any || out.reset;
    }
    return any;
}

namespace {
// [x, y] in mm, within the LD2450's reach (|x| <= 8 m, 0 <= y <= 8 m).
bool radarPoint(JsonVariantConst v, int16_t (&out)[2])
{
    JsonArrayConst a = v.as<JsonArrayConst>();
    if (a.isNull() || a.size() != 2 || !a[0].is<int>() || !a[1].is<int>()) return false;
    const int x = a[0].as<int>(), y = a[1].as<int>();
    if (x < -8000 || x > 8000 || y < 0 || y > 8000) return false;
    out[0] = static_cast<int16_t>(x);
    out[1] = static_cast<int16_t>(y);
    return true;
}
}  // namespace

bool parseRadarView(const char* json, size_t len, RadarViewUpdate& out)
{
    out = RadarViewUpdate{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    JsonVariantConst path = obj["path"];
    if (!path.isNull()) {
        JsonArrayConst a = path.as<JsonArrayConst>();
        if (a.isNull() || a.size() > kRadarPathMax) return false;
        for (JsonVariantConst p : a) {
            if (!radarPoint(p, out.path[out.path_count])) return false;
            ++out.path_count;
        }
    }
    if (!obj["you"].isNull()) {
        if (!radarPoint(obj["you"], out.you)) return false;
        out.has_you = true;
    }
    if (!obj["line"].isNull()) {
        JsonArrayConst a = obj["line"].as<JsonArrayConst>();
        if (a.isNull() || a.size() != 2 || !radarPoint(a[0], out.line[0]) || !radarPoint(a[1], out.line[1])) {
            return false;
        }
        out.has_line = true;
    }
    return true;
}

bool parseListenState(const char* json, size_t len, ListenStateUpdate& out)
{
    out = ListenStateUpdate{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    static constexpr const char* kStates[] = {"idle", "waiting", "listening", "thinking"};
    static constexpr const char* kModes[]  = {"tap", "wake", "always"};
    const char* state = obj["state"].as<const char*>();
    const char* mode  = obj["mode"].as<const char*>();
    bool found_state = false, found_mode = false;
    for (size_t i = 0; state && i < 4; ++i) {
        if (std::strcmp(state, kStates[i]) == 0) {
            out.state   = static_cast<ListenActivity>(i);
            found_state = true;
        }
    }
    for (size_t i = 0; mode && i < 3; ++i) {
        if (std::strcmp(mode, kModes[i]) == 0) {
            out.mode   = static_cast<ListenMode>(i);
            found_mode = true;
        }
    }
    if (!found_state || !found_mode) return false;
    JsonVariantConst small_talk = obj["small_talk"];
    if (!small_talk.isNull()) {
        if (!small_talk.is<bool>()) return false;
        out.small_talk = small_talk.as<bool>() ? 1 : 0;
    }
    JsonVariantConst muted = obj["muted"];
    if (!muted.isNull()) {
        if (!muted.is<bool>()) return false;
        out.muted = muted.as<bool>() ? 1 : 0;
    }
    JsonVariantConst follow = obj["follow"];
    if (!follow.isNull()) {
        if (!follow.is<bool>()) return false;
        out.follow = follow.as<bool>() ? 1 : 0;
    }
    JsonVariantConst still = obj["still"];
    if (!still.isNull()) {
        if (!still.is<bool>()) return false;
        out.still = still.as<bool>() ? 1 : 0;
    }
    return copyOptionalString(obj["phrase"], out.phrase, sizeof(out.phrase));
}

bool parseTopTouch(const char* json, size_t len, int& sensitivity)
{
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonVariantConst v = doc["sensitivity"];
    if (!v.is<int>()) return false;
    const int s = v.as<int>();
    if (s < kTopTouchMin || s > kTopTouchMax) return false;
    sensitivity = s;
    return true;
}

bool parsePrivacyRequest(const char* json, size_t len)
{
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonVariantConst on = doc["on"];
    return on.is<bool>() && on.as<bool>();
}

bool parsePrivacyState(const char* json, size_t len, bool& on)
{
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonVariantConst v = doc["on"];
    if (!v.is<bool>()) return false;
    on = v.as<bool>();
    return true;
}

bool parseCameraKey(const char* json, size_t len, char* out, size_t cap)
{
    if (cap < kCameraKeyLen + 1) return false;
    out[0] = '\0';
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonVariantConst key = doc["key"];
    if (!key.is<const char*>()) return false;
    const char* k = key.as<const char*>();
    if (std::strlen(k) != kCameraKeyLen) return false;
    for (size_t i = 0; i < kCameraKeyLen; ++i) {
        const char c = k[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    std::memcpy(out, k, kCameraKeyLen + 1);
    return true;
}

bool base64Decode(const char* in, size_t in_len, uint8_t* out, size_t cap, size_t& out_len)
{
    out_len       = 0;
    uint32_t acc  = 0;
    int bits      = 0;
    bool padding  = false;
    for (size_t i = 0; i < in_len; ++i) {
        const char c = in[i];
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else if (c == '=') { padding = true; continue; }
        else return false;
        if (padding) return false;  // data after padding
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (out_len >= cap) return false;
            out[out_len++] = static_cast<uint8_t>(acc >> bits);
        }
    }
    return true;
}

bool base64Encode(const uint8_t* in, size_t in_len, char* out, size_t cap)
{
    static const char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const size_t need = ((in_len + 2) / 3) * 4 + 1;
    if (cap < need) return false;
    size_t o = 0;
    for (size_t i = 0; i < in_len; i += 3) {
        const uint32_t n = static_cast<uint32_t>(in[i]) << 16 | (i + 1 < in_len ? in[i + 1] << 8 : 0) |
                           (i + 2 < in_len ? in[i + 2] : 0);
        out[o++] = kAlphabet[(n >> 18) & 63];
        out[o++] = kAlphabet[(n >> 12) & 63];
        out[o++] = i + 1 < in_len ? kAlphabet[(n >> 6) & 63] : '=';
        out[o++] = i + 2 < in_len ? kAlphabet[n & 63] : '=';
    }
    out[o] = '\0';
    return true;
}

static bool readDer(JsonVariantConst v, uint8_t* der, size_t cap, size_t& der_len)
{
    der_len = 0;
    if (!v.is<const char*>()) return false;
    const char* text = v.as<const char*>();
    size_t n = 0;
    if (!base64Decode(text, std::strlen(text), der, cap, n) || n < 64 || der[0] != 0x30) return false;
    der_len = n;
    return true;
}

bool parsePairingCa(const char* json, size_t len, uint8_t* der, size_t cap, size_t& der_len)
{
    der_len = 0;
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) return false;
    return readDer(doc["ca"], der, cap, der_len);
}

bool parseCert(const char* json, size_t len, uint8_t* der, size_t cap, size_t& der_len)
{
    der_len = 0;
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) return false;
    JsonVariantConst kind = doc["kind"];
    if (!kind.is<const char*>() || std::strcmp(kind.as<const char*>(), "device") != 0) return false;
    return readDer(doc["der"], der, cap, der_len);
}

static bool copyHex(JsonVariantConst v, char* out, size_t want_min, size_t want_max)
{
    out[0] = '\0';
    if (!v.is<const char*>()) return false;
    const char* t = v.as<const char*>();
    const size_t n = std::strlen(t);
    if (n < want_min || n > want_max || n % 2) return false;
    for (size_t i = 0; i < n; ++i) {
        if (!((t[i] >= '0' && t[i] <= '9') || (t[i] >= 'a' && t[i] <= 'f'))) return false;
    }
    std::memcpy(out, t, n + 1);
    return true;
}

static void copyUrl(JsonVariantConst v, char* out, size_t cap)
{
    out[0] = '\0';
    if (!v.is<const char*>()) return;
    const char* t = v.as<const char*>();
    if (std::strncmp(t, "https://", 8) != 0 || std::strlen(t) >= cap) return;
    for (const char* p = t; *p; ++p) {
        if (*p <= ' ' || *p == '"' || *p == '<' || *p == '>' || *p == '\'' || *p == '\\') return;
    }
    std::strcpy(out, t);
}

bool parseAuthConfig(const char* json, size_t len, AuthConfig& out)
{
    out = AuthConfig{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) return false;
    JsonVariantConst gen = doc["gen"], rounds = doc["rounds"];
    if (!gen.is<uint32_t>() || !rounds.is<uint32_t>()) return false;
    out.gen    = gen.as<uint32_t>();
    out.rounds = rounds.as<uint32_t>();
    if (out.gen == 0 || out.rounds < 1000 || out.rounds > 200000) return false;
    if (!copyHex(doc["key"], out.key, 64, 64) || !copyHex(doc["salt"], out.salt, 16, 64) ||
        !copyHex(doc["hash"], out.hash, 64, 64)) {
        return false;
    }
    JsonVariantConst peers = doc["peers"];
    copyUrl(peers["panel"], out.peer_panel, sizeof(out.peer_panel));
    copyUrl(peers["head"], out.peer_head, sizeof(out.peer_head));
    copyUrl(peers["body"], out.peer_body, sizeof(out.peer_body));
    out.now = doc["now"] | static_cast<int64_t>(0);
    return true;
}

bool parseCaption(const char* json, size_t len, CaptionUpdate& out)
{
    out = CaptionUpdate{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonVariantConst text = doc["text"];
    if (!text.is<const char*>()) return false;
    const char* t = text.as<const char*>();
    if (std::strlen(t) >= kCaptionLen) return false;
    JsonVariantConst who = doc["who"];
    if (!who.isNull()) {
        if (!who.is<const char*>()) return false;
        if (std::strcmp(who.as<const char*>(), "you") == 0) {
            out.you = true;
        } else if (std::strcmp(who.as<const char*>(), "robot") != 0) {
            return false;
        }
    }
    JsonVariantConst ttl = doc["ttl_s"];
    if (!ttl.isNull()) {
        if (!ttl.is<int>() || ttl.as<int>() < 1 || ttl.as<int>() > 60) return false;
        out.ttl_s = static_cast<uint16_t>(ttl.as<int>());
    }
    JsonVariantConst style = doc["style"];
    if (!style.isNull()) {
        if (!style.is<const char*>()) return false;
        if (std::strcmp(style.as<const char*>(), "comic") == 0) {
            out.comic = true;
        } else if (std::strcmp(style.as<const char*>(), "plain") != 0) {
            return false;
        }
    }
    std::strncpy(out.text, t, kCaptionLen - 1);
    return true;
}

const char* const kStatusLayoutNames[kStatusLayouts] = {"full", "standard", "simple", "clock", "network", "minimal"};

bool parseStatusBar(const char* json, size_t len, StatusBarUpdate& out)
{
    out = StatusBarUpdate{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonVariantConst layout = doc["layout"];
    if (!layout.isNull()) {
        if (!layout.is<const char*>()) return false;
        for (size_t i = 0; i < kStatusLayouts; ++i) {
            if (std::strcmp(layout.as<const char*>(), kStatusLayoutNames[i]) == 0) {
                out.layout = static_cast<int8_t>(i);
            }
        }
        if (out.layout < 0) return false;
    }
    JsonVariantConst tz = doc["tz"];
    if (!tz.isNull()) {
        if (!tz.is<const char*>()) return false;
        const char* t = tz.as<const char*>();
        const size_t n = std::strlen(t);
        if (n == 0 || n >= kTzLen) return false;
        for (size_t i = 0; i < n; ++i) {  // a POSIX TZ string: letters, digits, + - , . / : < >
            const char c = t[i];
            if (!(std::isalnum(static_cast<unsigned char>(c)) || std::strchr("+-,./:<>", c))) return false;
        }
        std::strncpy(out.tz, t, kTzLen - 1);
    }
    return out.layout >= 0 || out.tz[0] != '\0';
}

bool parseCost(const char* json, size_t len, CostUpdate& out)
{
    out = CostUpdate{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonVariantConst text = doc["text"];
    if (!text.is<const char*>()) return false;
    const char* t = text.as<const char*>();
    if (std::strlen(t) >= kCostLen) return false;
    JsonVariantConst level = doc["level"];
    if (!level.isNull()) {
        if (!level.is<const char*>()) return false;
        const char* l = level.as<const char*>();
        if (std::strcmp(l, "near") == 0) {
            out.level = CostLevel::Near;
        } else if (std::strcmp(l, "over") == 0) {
            out.level = CostLevel::Over;
        } else if (std::strcmp(l, "ok") != 0) {
            return false;
        }
    }
    std::strncpy(out.text, t, kCostLen - 1);
    return true;
}

bool parseFace(const char* json, size_t len, FaceUpdate& out)
{
    out = FaceUpdate{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    const char* type    = obj["type"].as<const char*>();
    if (type == nullptr || std::strcmp(type, "face") != 0 || !obj["seen"].is<bool>()) {
        return false;
    }
    out.seen = obj["seen"].as<bool>();
    if (!out.seen) return true;
    auto num = [&](const char* key, float lo, float hi, float& dst) {
        JsonVariantConst v = obj[key];
        if (!v.is<float>()) return false;
        const float f = v.as<float>();
        if (!(f >= lo && f <= hi)) return false;  // also refuses NaN
        dst = f;
        return true;
    };
    if (!num("x", -1.0f, 1.0f, out.x) || !num("y", -1.0f, 1.0f, out.y) || !num("size", 0.0f, 1.0f, out.size) ||
        !num("score", 0.0f, 1.0f, out.score) || !num("yaw", -180.0f, 180.0f, out.yaw_deg) ||
        !num("pitch", -90.0f, 90.0f, out.pitch_deg) || !obj["ms"].is<uint32_t>()) {
        return false;
    }
    out.ms = obj["ms"].as<uint32_t>();
    return true;
}

bool parseStill(const char* json, size_t len, bool& on)
{
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    const char* type    = obj["type"].as<const char*>();
    JsonVariantConst v  = obj["on"];
    if (type == nullptr || std::strcmp(type, "still") != 0 || !v.is<bool>()) {
        return false;
    }
    on = v.as<bool>();
    return true;
}

bool parseTrack(const char* json, size_t len, TrackUpdate& out)
{
    out = TrackUpdate{};
    JsonDocument doc;
    if (deserializeJson(doc, json, len) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) {
        return false;
    }
    JsonObjectConst obj = doc.as<JsonObjectConst>();
    const char* type    = obj["type"].as<const char*>();
    if (type == nullptr || std::strcmp(type, "track") != 0) {
        return false;
    }
    JsonVariantConst v = obj["enabled"];
    if (!v.isNull()) {
        if (!v.is<bool>()) return false;
        out.has_enabled = true;
        out.enabled     = v.as<bool>();
    }
    v = obj["face_rise_mm"];
    if (!v.isNull()) {
        if (!v.is<int32_t>() || v.as<int32_t>() < -kFaceRiseMaxMm || v.as<int32_t>() > kFaceRiseMaxMm) return false;
        out.has_face_rise = true;
        out.face_rise_mm  = static_cast<int16_t>(v.as<int32_t>());
    }
    return out.has_enabled || out.has_face_rise;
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
    if (info.name != nullptr) {
        doc["name"] = info.name;
    }
    if (info.csr != nullptr) {
        doc["csr"] = info.csr;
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
    doc["calibrated"]    = p.calibrated;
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
        o["rx_mm"]      = t.raw_x_mm;
        o["ry_mm"]      = t.raw_y_mm;
    }
    return finish(doc, buf, cap);
}

size_t encodeState(char* buf, size_t cap, const StateReport& s, uint32_t seq, uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "state", seq, t_ms);
    doc["tracking"]        = s.tracking;
    if (s.still >= 0) doc["still"] = s.still == 1;
    if (s.top_touch >= kTopTouchMin && s.top_touch <= kTopTouchMax) {
        doc["top_touch"] = s.top_touch;
    }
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
    if (s.radar_cal.present) {
        JsonObject rc      = doc["radar_cal"].to<JsonObject>();
        rc["calibrated"]   = s.radar_cal.calibrated;
        rc["x_sign"]       = s.radar_cal.x_sign;
        rc["aim_deg"]      = round1(s.radar_cal.aim_deg);
        rc["offset_x_mm"]  = s.radar_cal.offset_x_mm;
        rc["offset_y_mm"]  = s.radar_cal.offset_y_mm;
        rc["height_mm"]    = s.radar_cal.height_mm;
    }
    if (s.idle != nullptr) {
        doc["idle"] = s.idle;
    }
    if (s.attention.present) {
        JsonObject a      = doc["attention"].to<JsonObject>();
        a["enabled"]      = s.attention.enabled;
        a["state"]        = s.attention.state;
        a["tracks"]       = s.attention.tracks;
        a["ghosts"]       = s.attention.ghosts;
        a["face_rise_mm"] = s.attention.face_rise_mm;
        if (s.attention.has_target) {
            a["track"]     = s.attention.track;
            a["x_mm"]      = s.attention.x_mm;
            a["y_mm"]      = s.attention.y_mm;
            a["vx_mm_s"]   = s.attention.vx_mm_s;
            a["vy_mm_s"]   = s.attention.vy_mm_s;
            a["yaw_deg"]   = round1(s.attention.yaw_deg);
            a["pitch_deg"] = round1(s.attention.pitch_deg);
        }
    }
    if (s.privacy >= 0) {
        doc["privacy"] = s.privacy == 1;
    }
    if (s.eye_present) {
        JsonObject e = doc["eye_contact"].to<JsonObject>();
        e["active"]  = s.eye_active;
        e["yaw"]     = round1(s.eye_yaw_deg);
        e["pitch"]   = round1(s.eye_pitch_deg);
    }
    if (s.power.present) {
        JsonObject p = doc["power"].to<JsonObject>();
        if (s.power.usb_mv >= 0) p["usb_mv"] = s.power.usb_mv;
        if (s.power.battery_mv >= 0) p["battery_mv"] = s.power.battery_mv;
        if (s.power.battery_pct >= 0 && s.power.battery_pct <= 100) p["battery_pct"] = s.power.battery_pct;
        if (s.power.charging >= 0) p["charging"] = s.power.charging == 1;
        if (s.power.base_mv >= 0) {
            p["base_mv"] = s.power.base_mv;
            p["base_ma"] = s.power.base_ma;
        }
    }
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
    if (s.reset_reason != nullptr && s.reset_reason[0] != '\0') {
        doc["reset_reason"] = s.reset_reason;
    }
    if (s.figure >= 0 && static_cast<size_t>(s.figure) < sizeof(kFigureNames) / sizeof(kFigureNames[0])) {
        doc["figure"] = kFigureNames[s.figure];
        doc["scale"]  = s.scale_pct;
    }
    if (s.volume >= 0 && s.volume <= 100) {
        doc["volume"] = s.volume;
        doc["muted"]  = s.muted;
    }
    if (s.volume_max >= 20 && s.volume_max <= 100) doc["volume_max"] = s.volume_max;
    if (s.status_bar >= 0 && static_cast<size_t>(s.status_bar) < kStatusLayouts) {
        doc["status_bar"] = kStatusLayoutNames[s.status_bar];
    }
    if (s.shift_mm >= 0) {
        doc["shift"] = s.shift_mm;
    }
    if (s.has_shape) {
        for (int i = 0; i < kBodyShapeCount; ++i) doc[kBodyShapeFields[i].name] = s.shape[i];
    }
    if (s.heart >= 0) {
        doc["heart"] = s.heart != 0;
    }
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

size_t encodeCardAction(char* buf, size_t cap, const char* card_id, const char* action, uint32_t seq,
                        uint32_t t_ms)
{
    JsonDocument doc;
    envelope(doc, "card_action", seq, t_ms);
    doc["card_id"] = card_id != nullptr ? card_id : "";
    doc["action"]  = action != nullptr ? action : "";
    return finish(doc, buf, cap);
}

}  // namespace proto
