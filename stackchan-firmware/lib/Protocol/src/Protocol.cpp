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
    {"selftest", InType::SelfTest},  {"get_diag", InType::GetDiag},
    // Reserved for later milestones: accepted and ignored by M1 firmware.
    {"emotion", InType::Reserved},   {"gesture", InType::Reserved},  {"speech", InType::Reserved},
    {"mouth", InType::Reserved},
};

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
        case InType::Reserved:
            return "reserved";
        case InType::Unknown:
        default:
            return "unknown";
    }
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
        default:
            break;
    }
    return ParseResult::Ok;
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

}  // namespace proto
