#include "App.h"

#include <M5StackChan.h>
#include <Preferences.h>
#include <esp_log.h>
#include <esp_timer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "Config.h"
#include "LogRing.h"
#include "Credentials.h"
#include "HardwareInit.h"
#include "RunLog.h"
#include "webauth_httpd.h"
#include "esp_heap_caps.h"
#include "mbedtls/platform.h"

static const char* TAG = "App";

namespace {

// More networks and fixed addresses from secrets.h (the same formats as the body
// display's secrets.h); the null entry ends each list.
struct SecretNetwork {
    const char* ssid;
    const char* password;
};
constexpr SecretNetwork kSecretNetworks[] = {WIFI_NETWORKS{nullptr, nullptr}};
struct SecretStaticIp {
    const char* ssid;
    const char* ip;
    const char* gateway;
    const char* netmask;
    const char* dns;
};
constexpr SecretStaticIp kSecretStaticIps[] = {WIFI_STATIC_IPS{nullptr, nullptr, nullptr, nullptr, nullptr}};

// "" ip = DHCP. false for an invalid address (then nothing is applied).
bool secretIp(const char* ip, const char* gateway, const char* netmask, const char* dns, wifi::IpConfig& out)
{
    out = wifi::IpConfig{};
    if (ip == nullptr || ip[0] == '\0') return true;
    out.use_static = true;
    return wifi::parseIp(ip, out.ip) && wifi::parseIp(gateway, out.gateway) && wifi::parseIp(netmask, out.netmask) &&
           (dns == nullptr || dns[0] == '\0' || wifi::parseIp(dns, out.dns));
}

constexpr int kMaxInboundPerTick = 8;
const char* const kCaps[]        = {"radar_ld2450", "head_scs0009", "face_basic", "gestures", "status_view", "ota", "radar_cal", "attention", "touch_top", "camera_gc0308"};

static_assert(static_cast<int>(face::Mood::Angry) == static_cast<int>(proto::Emotion::Angry), "mood order");
static_assert(static_cast<int>(gestures::Gesture::Tantrum) == static_cast<int>(proto::Gesture::Tantrum), "gesture order");
static_assert(static_cast<int>(gestures::Gesture::LookAway) == static_cast<int>(proto::Gesture::LookAway), "gesture order");
static_assert(static_cast<int>(FaceShape::Helmet) == static_cast<int>(proto::FaceShape::Helmet), "face shapes");
static_assert(static_cast<int>(HairStyle::Spiky) == static_cast<int>(proto::HairStyle::Spiky), "hair styles");
static_assert(static_cast<int>(NoseShape::Natural) == static_cast<int>(proto::NoseShape::Natural), "nose shapes");

MotionConfig motionConfig()
{
    MotionConfig c;
    c.limits           = {config::HEAD_YAW_MIN_DEG, config::HEAD_YAW_MAX_DEG, config::HEAD_PITCH_MIN_DEG,
                          config::HEAD_PITCH_MAX_DEG};
    c.gesture_limits   = {config::HEAD_YAW_MIN_DEG, config::HEAD_YAW_MAX_DEG, config::HEAD_PITCH_MIN_DEG,
                          config::HEAD_GESTURE_PITCH_MAX_DEG};
    c.neutral          = {config::HEAD_NEUTRAL_YAW_DEG, config::HEAD_NEUTRAL_PITCH_DEG};
    c.deadzone_deg     = config::HEAD_DEADZONE_DEG;
    c.head_update_hz   = config::HEAD_UPDATE_RATE_HZ;
    c.selftest_speed   = config::SELFTEST_SPEED;
    c.selftest_step_ms = config::SELFTEST_STEP_MS;
    c.smooth           = config::HEAD_SMOOTH;
    c.trajectory.rate_deg_s   = config::GAZE_HEAD_RATE_DEG_S;  // the same speed scale the gaze estimates with
    c.trajectory.accel_deg_s2 = config::HEAD_ACCEL_DEG_S2;
    c.trajectory.jerk_deg_s3  = config::HEAD_JERK_DEG_S3;
    return c;
}

face::IdleConfig idleConfig()
{
    face::IdleConfig c;
    c.drowsy_after_ms = config::IDLE_DROWSY_AFTER_MS;
    c.asleep_after_ms = config::IDLE_ASLEEP_AFTER_MS;
    return c;
}

GazeConfig gazeConfig()
{
    GazeConfig g;
    g.field_yaw_deg   = config::GAZE_FIELD_YAW_DEG;
    g.field_pitch_deg = config::GAZE_FIELD_PITCH_DEG;
    g.field_pitch_down_deg = config::GAZE_FIELD_PITCH_DOWN_DEG;
    g.neutral         = {config::HEAD_NEUTRAL_YAW_DEG, config::HEAD_NEUTRAL_PITCH_DEG};
    g.limits          = {config::HEAD_YAW_MIN_DEG, config::HEAD_YAW_MAX_DEG, config::HEAD_PITCH_MIN_DEG,
                         config::HEAD_PITCH_MAX_DEG};
    g.eye_range_yaw_deg   = config::GAZE_EYE_RANGE_YAW_DEG;
    g.eye_range_pitch_deg = config::GAZE_EYE_RANGE_PITCH_DEG;
    g.head_lag_ms         = config::GAZE_HEAD_LAG_MS;
    g.deadzone_deg        = config::GAZE_DEADZONE_DEG;
    g.deadzone_pitch_deg  = config::GAZE_DEADZONE_PITCH_DEG;
    g.speed_min           = config::GAZE_SPEED_MIN;
    g.speed_max           = config::GAZE_SPEED_MAX;
    g.head_rate_deg_s     = config::GAZE_HEAD_RATE_DEG_S;
    return g;
}

}  // namespace

App::App()
    : _radar_port(config::RADAR_UART_NUM),
      _motion(_actuator, motionConfig()),
      _gaze(gazeConfig()),
      _idle(idleConfig()),
      _rate_radar_read(config::RADAR_READ_RATE_HZ),
      _rate_radar_process(config::RADAR_PROCESS_RATE_HZ),
      _rate_presence_occupied(config::PRESENCE_TELEMETRY_OCCUPIED_RATE_HZ),
      _rate_presence_empty(config::PRESENCE_TELEMETRY_EMPTY_RATE_HZ),
      _rate_gaze(config::GAZE_UPDATE_RATE_HZ),
      _rate_display(config::DISPLAY_UPDATE_RATE_HZ),
      _rate_ws_telemetry(config::WEBSOCKET_TELEMETRY_RATE_HZ),
      _rate_link_ping(1000.0f / config::LINK_PING_INTERVAL_MS),
      _rate_power(1000.0f / config::POWER_READ_INTERVAL_MS),
      _rate_radar_log(1000.0f / config::RADAR_LOG_INTERVAL_MS),
      _rate_face(config::FACE_RATE_HZ),
      _rate_touch(config::TOUCH_POLL_RATE_HZ)
{
}

// mbedtls in PSRAM (M1.4): Arduino's prebuilt framework keeps it in internal RAM, where the TLS link to
// the Pi and the HTTPS page (~20-40 KB each) do not fit beside the face; neither could connect.
static void* tlsCalloc(size_t n, size_t size)
{
    void* p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

// Failed allocations (2026-12-07, the Pi link dropping while the camera streams): counted with the last one's
// size and caps, for /api/status. Called inside malloc from any task: only atomics here.
namespace allocfail {
std::atomic<uint32_t> count{0}, last_size{0}, last_caps{0}, last_ms{0}, internal_count{0};
void onFailed(size_t size, uint32_t caps, const char* fn)
{
    (void)fn;
    count.fetch_add(1);
    if (!(caps & MALLOC_CAP_SPIRAM)) internal_count.fetch_add(1);
    last_size.store(size);
    last_caps.store(caps);
    last_ms.store(static_cast<uint32_t>(esp_timer_get_time() / 1000));
}
}  // namespace allocfail

void App::begin()
{
    runlog::begin();  // why it restarted, before anything else can go wrong
    logring::begin(config::LOG_RING_BYTES);  // the recent log for the panel's Logs page (GET /api/log)
    heap_caps_register_failed_alloc_callback(allocfail::onFailed);
    mbedtls_platform_set_calloc_free(tlsCalloc, heap_caps_free);  // before any TLS
    hw::begin();
    readPower();  // the first state already carries it
    {
        eyecontact::Config ec;
        ec.hfov_deg     = config::CAM_HFOV_DEG;
        ec.vfov_deg     = config::CAM_VFOV_DEG;
        ec.x_sign       = config::CAM_X_SIGN;
        ec.gate_deg     = config::EYE_GATE_DEG;
        ec.max_corr_deg = config::EYE_MAX_CORR_DEG;
        ec.gate_pitch_deg     = config::EYE_GATE_PITCH_DEG;
        ec.max_corr_pitch_deg = config::EYE_MAX_CORR_PITCH_DEG;
        ec.hold_ms      = config::EYE_HOLD_MS;
        _eye.setConfig(ec);
    }

    const uint64_t mac = ESP.getEfuseMac();
    std::snprintf(_device_id, sizeof(_device_id), "%s-%06lx", config::DEVICE_ID_PREFIX,
                  static_cast<unsigned long>((mac >> 24) & 0xFFFFFF));
    ESP_LOGI(TAG, "StackChan firmware %s, device %s", config::FIRMWARE_VERSION, _device_id);

    _view.begin(M5.Display, config::RADAR_PLOT_RANGE_MM);
    _face.begin(M5.Display);
    loadFaceStyle();
    loadRadarCal();
    loadTrackSettings();
    {
        Preferences prefs;  // hold still survives a restart (and then there is no homing either)
        if (prefs.begin("motion", true)) {
            _motion.setHeld(prefs.getBool("still", false));
            prefs.end();
        }
        if (_motion.held()) ESP_LOGI(TAG, "hold still: ON (saved)");
    }
    if (!_screen.begin(_face, _view, config::SCREEN_TASK_CORE, config::SCREEN_TASK_STACK,
                       config::SCREEN_TASK_PRIORITY)) {
        ESP_LOGE(TAG, "no screen task: the display stays as it is");
    }

    RadarSerialConfig rc;
    rc.device_id          = _device_id;  // network source: named in the subscribe
    rc.port               = &_radar_port;
    rc.rx_pin             = config::RADAR_RX_PIN;
    rc.tx_pin             = config::RADAR_TX_PIN;
    rc.baud               = config::RADAR_BAUD;
    rc.serial_config      = SERIAL_8N1;
    rc.rx_buffer_bytes    = config::RADAR_RX_BUFFER_BYTES;
    rc.max_bytes_per_poll = config::RADAR_MAX_BYTES_PER_POLL;
    rc.stale_after_ms     = config::RADAR_STALE_MS;
    _radar.begin(rc);

    // The saved networks: loaded from NVS, seeded from secrets.h (new ones are
    // appended, so an order chosen on the Wi-Fi page stays), fixed addresses
    // from secrets.h applied at every start. Edited on the head's Wi-Fi page.
    _wifi.begin();
    _wifi.seed(WIFI_SSID, WIFI_PASSWORD);
    for (const SecretNetwork& n : kSecretNetworks) {
        if (n.ssid == nullptr) break;
        _wifi.seed(n.ssid, n.password);
    }
    wifi::IpConfig ip;
    if (WIFI_STATIC_IP[0] != '\0') {  // the single-network setting: only a fixed address overrides
        if (secretIp(WIFI_STATIC_IP, WIFI_GATEWAY, WIFI_NETMASK, WIFI_DNS, ip)) {
            _wifi.preset(WIFI_SSID, ip);
        } else {
            ESP_LOGW(TAG, "secrets.h: WIFI_STATIC_IP etc. invalid, ignored");
        }
    }
    for (const SecretStaticIp& s : kSecretStaticIps) {
        if (s.ssid == nullptr) break;
        if (secretIp(s.ip, s.gateway, s.netmask, s.dns, ip)) {
            _wifi.preset(s.ssid, ip);
        } else {
            ESP_LOGW(TAG, "secrets.h: invalid address for '%s', skipped", s.ssid);
        }
    }

    BridgeConfig bc;
    bc.networks              = &_wifi;
    bc.hostname              = config::DEVICE_NAME;
    bc.netbios_name          = config::DEVICE_NAME;
    bc.host                  = PI_HOST;
    bc.port                  = PI_PORT;
    bc.path                  = config::WS_PATH;
    bc.reconnect_min_ms      = config::WS_RECONNECT_MIN_MS;
    bc.reconnect_max_ms      = config::WS_RECONNECT_MAX_MS;
    bc.heartbeat_interval_ms = config::WS_HEARTBEAT_INTERVAL_MS;
    bc.heartbeat_timeout_ms  = config::WS_HEARTBEAT_TIMEOUT_MS;
    bc.heartbeat_failures    = config::WS_HEARTBEAT_FAILURES;
    bc.tx_ring_bytes         = config::WS_TX_RING_BYTES;
    bc.rx_ring_bytes         = config::WS_RX_RING_BYTES;
    bc.max_message_bytes     = proto::kMaxMessage;
    bc.ota_password          = OTA_PASSWORD;
    bc.ota_port              = config::OTA_PORT;
    bc.task_core             = config::NET_TASK_CORE;
    bc.task_stack            = config::NET_TASK_STACK;
    bc.task_priority         = config::NET_TASK_PRIORITY;
    _bridge.begin(bc);
    // M1.4: the head's key, the robot CA and its certificate (NVS "trust"); pairing via the Pi.
    const BlobStore store = {
        [](const char* name, void* buf, size_t len) {
            Preferences p;
            if (!p.begin("trust", true)) return false;
            const bool ok = p.getBytesLength(name) == len && p.getBytes(name, buf, len) == len;
            p.end();
            return ok;
        },
        [](const char* name, const void* buf, size_t len) {
            Preferences p;
            if (!p.begin("trust", false)) return false;
            const bool ok = len ? p.putBytes(name, buf, len) == len : p.remove(name);
            p.end();
            return ok;
        },
    };
    _trust.begin(_device_id, store);
    PortalCallbacks pc;
    pc.status    = [this](JsonDocument& doc) { portalStatus(doc); };
    pc.track     = [this](JsonObjectConst body) { return portalTrack(body); };
    pc.head      = [this](const char* action) { return portalHead(action); };
    pc.forget_pi = [this]() { _forget_pi.store(true); };
    // The camera routes run in the server's task: HeadCamera is thread-safe.
    pc.camera_take = [this](const uint8_t** jpeg, size_t* len) {
        switch (_camera.take(jpeg, len, 4000)) {
            case HeadCamera::Result::Ok: return 200;
            case HeadCamera::Result::Privacy: return 403;
            case HeadCamera::Result::NoCamera: return 404;
            case HeadCamera::Result::Busy: return 503;
            default: return 500;
        }
    };
    pc.camera_done = [this]() { _camera.done(); };
    pc.screen_grab = [this](uint8_t* dst, size_t cap, int* w, int* h) { return _screen.grab(dst, cap, *w, *h, 1500); };
    pc.live_begin  = [this]() {
        switch (_camera.liveBegin()) {
            case HeadCamera::Result::Ok: return 200;
            case HeadCamera::Result::Privacy: return 403;
            case HeadCamera::Result::NoCamera: return 404;
            default: return 503;
        }
    };
    pc.live_end   = [this]() { _camera.liveEnd(); };
    pc.live_frame = [this](uint8_t* dst, size_t cap, size_t* len, uint32_t* seq, uint32_t timeout_ms, char* extra,
                           size_t extra_cap) {
        HeadCamera::Stamp st;
        const int r = _camera.liveFrame(dst, cap, len, seq, timeout_ms, &st);
        if (r == 1) {  // the pose stamp for eye contact (the Pi sends it back with the face)
            std::snprintf(extra, extra_cap, "X-Head: %.2f,%.2f,%lu\r\n", static_cast<double>(st.yaw_deg),
                          static_cast<double>(st.pitch_deg), static_cast<unsigned long>(st.ms));
        }
        return r;
    };
    _portal.begin(_device_id, config::FIRMWARE_VERSION, pc, _wifi, _bridge, OTA_PASSWORD);
    {
        // The camera key the Pi gave us earlier (none yet: the camera answers 401 until it does).
        char key[proto::kCameraKeyLen + 1] = "";
        Preferences p;
        if (p.begin("trust", true)) {
            if (p.getBytesLength("camkey") == sizeof(key)) p.getBytes("camkey", key, sizeof(key));
            p.end();
        }
        if (std::strlen(key) == proto::kCameraKeyLen) WebPortal::setCameraKey(key);
        std::memset(key, 0, sizeof(key));
        ESP_LOGI(TAG, "camera key: %s", WebPortal::cameraLocked() ? "none yet (camera locked)" : "set");
    }
    _camera.begin();
    {
        static proto::AuthConfig auth;  // the login settings the Pi gave us earlier
        Preferences p;
        if (p.begin("trust", true)) {
            if (p.getBytesLength("auth") == sizeof(auth) && p.getBytes("auth", &auth, sizeof(auth)) == sizeof(auth) &&
                wa_set_auth(auth.gen, auth.key, auth.salt, auth.rounds, auth.hash)) {
                wa_set_peers(auth.peer_panel, auth.peer_head, auth.peer_body);
            }
            p.end();
        }
        std::memset(&auth, 0, sizeof(auth));
        ESP_LOGI(TAG, "login: %s", wa_shared() ? "the Pi's (one login for all three pages)"
                                               : "the OTA password only (not paired yet)");
    }
    applyTrust();

#if BOOT_SERVO_SELF_TEST
    if (_motion.held()) {
        ESP_LOGI(TAG, "homing skipped: the head holds still");
    } else {
        ESP_LOGI(TAG, "homing: the head glides to the centre, looks left, right and up");
        _motion.startSelfTest(millis());
    }
#else
    ESP_LOGI(TAG, "servos idle (torque off) until the first command");
#endif
    runlog::watchLoop();  // from here a main loop stuck for 30 s is a panic with a crash dump
}

void App::tick()
{
    int64_t tick_t0 = esp_timer_get_time();
    struct LoopTimer {  // the slowest pass, logged with the screen stats (the logging itself left out)
        int64_t& t0;
        uint32_t& max;
        ~LoopTimer()
        {
            const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - t0);
            if (us > max) max = us;
        }
    } loop_timer{tick_t0, _loop_us_max};
    const uint32_t now = millis();

    handleOta(now);
    if (_forget_pi.exchange(false)) {
        _trust.forget();
        applyTrust();
    }
    handleNetworkEvents(now);
    _portal.tick(_bridge);
    if (now - _runlog_ms >= 1000) {
        _runlog_ms = now;
        const BridgeStatus bs = _bridge.status();
        runlog::note(now, bs.wifi_connected, _session, static_cast<int8_t>(bs.rssi), ESP.getFreeHeap());
    }
    runlog::sampleCpu(now);

    if (_rate_radar_read.due(now)) {
        _radar.poll(now);
    }
    if (_rate_radar_process.due(now)) {
        _radar.process(now);
        updateAttention(now);
    }

    // Gaze -> eyes and head: `look` (MANUAL_GAZE) or the person the attention
    // chose (AUTO_TRACK, when following is switched on).
    if (_rate_gaze.due(now)) {
        updateGaze(now);
    }
    _motion.tick(now);
    {  // the lowest internal RAM over 10 s windows (the status shows the last finished window)
        const uint32_t free_int = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        if (free_int < _int_min_now) _int_min_now = free_int;
        if (now - _int_window_at >= 10000) {
            _int_min_last  = _int_min_now;
            _int_min_now   = UINT32_MAX;
            _int_window_at = now;
        }
    }
    if (_motion.selfTestRuns() != _selftest_runs_seen) {  // a self-test (the homing at start) finished
        _selftest_runs_seen = _motion.selfTestRuns();
        const float miss    = _motion.selfTestMissDeg();
        if (miss < 0.0f) {
            ESP_LOGI(TAG, "self-test done (the servos could not be read back)");
        } else if (miss > config::SELFTEST_MISS_WARN_DEG) {
            ESP_LOGW(TAG, "self-test: a servo missed its pose by %.1f deg (blocked, an end stop, or weak power?)", miss);
        } else {
            ESP_LOGI(TAG, "self-test ok: every pose reached within %.1f deg", miss);
        }
    }

    // The power chips sit on the internal I2C bus with the touch screen: read here in the main loop
    // (M5.update() reads the touch here too), never from another task.
    if (_rate_power.due(now)) {
        readPower();
    }
    // The head camera: open/close only here (the same I2C bus). It follows the trusted Pi link and the
    // privacy the Pi reports; a new link must report privacy again before the camera may open.
    const bool cam_link = _session && _bridge.secure();
    if (cam_link != _cam_link) {
        _cam_link = cam_link;
        if (!cam_link) _privacy = -1;
        _camera.setLink(cam_link);
    }
    _camera.setPose(_motion.commanded().yaw_deg, _motion.commanded().pitch_deg);
    _camera.service(now);

    if (_session) {
        const bool occupied = _radar.snapshot().count > 0;
        if ((occupied && _rate_presence_occupied.due(now)) || (!occupied && _rate_presence_empty.due(now))) {
            sendPresence(now);
        }
        if (_rate_ws_telemetry.due(now)) {
            sendState(now);
            sendDiag(now, nullptr);
        }
        if (_rate_link_ping.due(now)) {
            sendLinkPing(now);
        }
    }

    if (_rate_radar_log.due(now)) {
        logRadar(now);
        tick_t0 = esp_timer_get_time();  // a few log lines over USB take ~35 ms: not the loop's work
    }
    if (_rate_touch.due(now)) {
        pollTouch(now);
        updateLeds(now);
    }
    // The status screen while tapped (and always during OTA), the face otherwise.
    const bool show_status =
        _ota_active || _trust.pairing() || static_cast<int32_t>(_status_until_ms - now) > 0;  // pairing: the code
    if (show_status) {
        if (_rate_display.due(now) || !_status_shown) {
            renderStatus();
        }
    } else if (_rate_face.due(now)) {
        renderFace(now, _status_shown);  // the screen task redraws fully when coming back from the status screen
    }
    _status_shown = show_status;

    delay(1);  // yield to lower-priority tasks on this core
}

void App::handleOta(uint32_t now)
{
    (void)now;
    const bool ota = _bridge.status().ota_active;
    if (ota == _ota_active) {
        return;
    }
    _ota_active = ota;
    // OTA must not fight the radar or servos: stop reading the UART and stop
    // writing servo targets (the head holds its current pose).
    _radar.setPaused(ota);
    _motion.setSuspended(ota);
    ESP_LOGW(TAG, "OTA %s", ota ? "started: radar paused, motion suspended" : "ended");
}

void App::handleNetworkEvents(uint32_t now)
{
    if (_bridge.takeDisconnectedEvent()) {
        _session = false;
        _rtt_ms  = -1;
    }
    if (_bridge.takeConnectedEvent()) {
        _session = false;
        sendHello(now);
    }
    for (int i = 0; i < kMaxInboundPerTick; ++i) {
        size_t len = 0;
        if (!_bridge.receive(_rx, sizeof(_rx), len)) {
            break;
        }
        proto::Inbound in;
        const proto::ParseResult r = proto::parse(_rx, len, in);
        if (r != proto::ParseResult::Ok) {
            ESP_LOGW(TAG, "dropping inbound message (%s)", r == proto::ParseResult::Malformed ? "malformed" : "no type");
            continue;
        }
        handleInbound(in, now);
    }
}

void App::handleInbound(const proto::Inbound& in, uint32_t now)
{
    using proto::InType;
    // Anything someone does with the robot wakes the face (link housekeeping does not).
    switch (in.type) {
        case InType::Emotion: case InType::Gesture: case InType::Look: case InType::Head:
        case InType::Auto: case InType::SelfTest: case InType::FaceStyle: case InType::Track:
        case InType::Mouth:
            _idle.interact(now);
            break;
        default:
            break;
    }
    switch (in.type) {
        case InType::HelloAck:
            _session = in.accepted;
            if (in.accepted) {
                ESP_LOGI(TAG, "session established (protocol v%d)", in.proto);
                sendState(now);
                sendDiag(now, nullptr);
            } else if (in.pairing) {  // M1.4: the code on the status screen until Accept on the panel
                static auto* ca = static_cast<uint8_t*>(heap_caps_malloc(proto::kDerMax, MALLOC_CAP_SPIRAM));
                size_t ca_len = 0;
                if (!ca || !proto::parsePairingCa(_rx, std::strlen(_rx), ca, proto::kDerMax, ca_len) || !_trust.startPairing(ca, ca_len)) {
                    ESP_LOGE(TAG, "pairing: the Pi's CA is unusable");
                }
            } else {
                ESP_LOGE(TAG, "Pi rejected hello (protocol mismatch, not paired?)");
            }
            break;

        case InType::Privacy: {  // the body's privacy, which the head follows (camera, a mark on the face)
            bool on = true;
            if (!proto::parsePrivacyState(_rx, std::strlen(_rx), on)) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            _privacy = on ? 1 : 0;
            _camera.setPrivacy(on);
            ESP_LOGI(TAG, "privacy %s (from the Pi)", on ? "on" : "off");
            sendAck(in, true, nullptr, now);
            sendState(now);
            break;
        }

        case InType::Face: {  // eye contact: a face the Pi found in our live view (no ack, a few a second)
            proto::FaceUpdate f;
            if (!proto::parseFace(_rx, std::strlen(_rx), f)) break;
            if (!f.seen) {
                _eye.none(now);
                break;
            }
            eyecontact::Face ef;
            ef.x         = f.x;
            ef.y         = f.y;
            ef.score     = f.score;
            ef.yaw_deg   = f.yaw_deg;
            ef.pitch_deg = f.pitch_deg;
            _eye.face(ef, now);
            break;
        }

        case InType::CameraKey: {  // the key the camera routes require; only over TLS, saved, never logged
            char key[proto::kCameraKeyLen + 1];
            if (!_bridge.secure()) {
                sendAck(in, false, "not_tls", now);
                break;
            }
            if (!proto::parseCameraKey(_rx, std::strlen(_rx), key, sizeof(key))) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            char saved[proto::kCameraKeyLen + 1] = "";
            Preferences p;
            if (p.begin("trust", false)) {
                if (p.getBytesLength("camkey") == sizeof(saved)) p.getBytes("camkey", saved, sizeof(saved));
                if (std::strncmp(saved, key, sizeof(key)) != 0) {
                    p.putBytes("camkey", key, sizeof(key));
                    ESP_LOGW(TAG, "camera key %s by the Pi", saved[0] ? "changed" : "set");
                }
                p.end();
            }
            WebPortal::setCameraKey(key);
            std::memset(key, 0, sizeof(key));
            std::memset(saved, 0, sizeof(saved));
            sendAck(in, true, nullptr, now);
            break;
        }

        case InType::Cert: {  // M1.4: our certificate (after Accept, or renewed)
            static auto* der = static_cast<uint8_t*>(heap_caps_malloc(proto::kDerMax, MALLOC_CAP_SPIRAM));
            size_t der_len     = 0;
            const bool renewal = _session;
            if (!der || !proto::parseCert(_rx, std::strlen(_rx), der, proto::kDerMax, der_len) || !_trust.takeCert(der, der_len)) {
                if (renewal) sendAck(in, false, "invalid_fields", now);
                break;
            }
            if (renewal) sendAck(in, true, nullptr, now);
            applyTrust();  // TLS from now on; HTTPS with the robot's certificate
            break;
        }

        case InType::AuthConfig: {  // M1.4: the one login; only over the TLS link, never logged
            static proto::AuthConfig cfg, saved;
            if (!_bridge.secure() || !proto::parseAuthConfig(_rx, std::strlen(_rx), cfg) ||
                !wa_set_auth(cfg.gen, cfg.key, cfg.salt, cfg.rounds, cfg.hash)) {
                sendAck(in, false, _bridge.secure() ? "invalid_fields" : "not_tls", now);
                break;
            }
            wa_set_peers(cfg.peer_panel, cfg.peer_head, cfg.peer_body);
            if (time(nullptr) < 1700000000 && cfg.now > 0) {  // the head has no other clock
                const timeval tv = {static_cast<time_t>(cfg.now), 0};
                settimeofday(&tv, nullptr);
            }
            cfg.now = 0;
            Preferences p;
            if (p.begin("trust", false)) {
                if (p.getBytesLength("auth") != sizeof(saved) || p.getBytes("auth", &saved, sizeof(saved)) != sizeof(saved) ||
                    std::memcmp(&saved, &cfg, sizeof(cfg)) != 0) {
                    p.putBytes("auth", &cfg, sizeof(cfg));
                    ESP_LOGW(TAG, "login settings from the Pi saved (generation %lu)", static_cast<unsigned long>(cfg.gen));
                }
                p.end();
            }
            std::memset(&cfg, 0, sizeof(cfg));
            std::memset(&saved, 0, sizeof(saved));
            sendAck(in, true, nullptr, now);
            break;
        }

        case InType::Ping: {
            const size_t n = proto::encodePong(_tx, sizeof(_tx), in.request_id, in.t_ms, ++_seq, now);
            transmit(n);
            break;
        }
        case InType::Pong:
            if (in.echo_t_ms != 0) {
                _rtt_ms = static_cast<int32_t>(now - in.echo_t_ms);
            }
            break;

        case InType::Look:
            if (!in.valid) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            _gaze.setTarget({in.x, in.y});
            _motion.setOwner(MotionOwner::ManualGaze);
            _head_tracked = false;
            _manual_at    = now;
            ESP_LOGI(TAG, "look x=%.2f y=%.2f -> MANUAL_GAZE", in.x, in.y);
            sendAck(in, true, nullptr, now);
            break;

        case InType::Head:
            if (!in.valid) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            if (_motion.held()) {
                sendAck(in, false, "holding_still", now);
                break;
            }
            _motion.setOwner(MotionOwner::ManualHead);
            _motion.submit(MotionOwner::ManualHead, {in.yaw_deg, in.pitch_deg}, in.speed);
            _manual_at = now;
            ESP_LOGI(TAG, "head yaw=%.1f pitch=%.1f speed=%.2f -> MANUAL_HEAD", in.yaw_deg, in.pitch_deg, in.speed);
            sendAck(in, true, nullptr, now);
            break;

        case InType::Auto:
            _motion.setOwner(MotionOwner::AutoTrack);
            ESP_LOGI(TAG, "-> AUTO_TRACK");
            sendAck(in, true, nullptr, now);
            break;

        case InType::SelfTest: {
            const bool ok = _motion.startSelfTest(now);
            ESP_LOGI(TAG, "selftest %s", ok ? "started" : "refused");
            sendAck(in, ok, ok ? nullptr : _motion.held() ? "holding_still" : "busy_or_suspended", now);
            break;
        }
        case InType::Still: {  // hold still on/off (2026-12-07), saved
            bool on = false;
            if (!proto::parseStill(_rx, std::strlen(_rx), on)) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            _motion.setHeld(on);
            Preferences prefs;
            if (prefs.begin("motion", false)) {
                prefs.putBool("still", on);
                prefs.end();
            }
            ESP_LOGI(TAG, "hold still %s", on ? "ON: no head motion" : "off");
            sendAck(in, true, nullptr, now);
            if (_session) sendState(now);  // the panel and the body follow at once
            break;
        }
        case InType::GetDiag:
            sendDiag(now, in.request_id);
            break;

        case InType::Emotion:
            if (!in.valid) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            _mixer.setMood(static_cast<face::Mood>(in.emotion), in.intensity);
            _pi_mood      = static_cast<face::Mood>(in.emotion);
            _pi_intensity = in.intensity;
            _blink.trigger(now);  // a blink on a change of mind looks natural
            ESP_LOGI(TAG, "emotion %s %.2f", proto::toString(in.emotion), static_cast<double>(in.intensity));
            // Really angry: a tantrum too. The body gets the same emotion and
            // plays its part (the huff) at the same moment.
            if (in.emotion == proto::Emotion::Angry && in.intensity >= config::ANGRY_TANTRUM_INTENSITY) {
                playGesture(gestures::Gesture::Tantrum, in.intensity, now);
            } else if (in.emotion == proto::Emotion::Thinking) {
                playGesture(gestures::Gesture::Thinking, in.intensity, now, true);  // the head follows the eyes
            } else if (in.emotion == proto::Emotion::Surprised && in.intensity >= config::SURPRISED_RECOIL_INTENSITY) {
                playGesture(gestures::Gesture::Recoil, in.intensity, now);  // startled: pulls back
            } else if (in.emotion == proto::Emotion::Curious && in.intensity >= config::CURIOUS_TILT_INTENSITY) {
                playGesture(gestures::Gesture::Tilt, in.intensity, now);  // "hm?"
            }
            sendAck(in, true, nullptr, now);
            break;

        case InType::ListenState: {  // the LEDs: green while the Pi listens (no ack)
            proto::ListenStateUpdate u;
            if (proto::parseListenState(_rx, std::strlen(_rx), u)) {
                _listen    = u;
                _listen_at = now ? now : 1;
            }
            break;
        }
        case InType::Mouth:  // lip-sync: no ack, ~25 a second
            _mouth_target = in.valid ? in.mouth_open : 0.0f;
            _mouth_at     = now;
            break;

        case InType::Speech:  // slice E: the robot speaks; timed to the body's playback, no ack
            if (in.valid) onSpeech(in.speech, now);
            break;

        case InType::Gesture:
            if (!in.valid) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            ESP_LOGI(TAG, "gesture %s %.2f", proto::toString(in.gesture), static_cast<double>(in.intensity));
            {
                const bool ok = playGesture(static_cast<gestures::Gesture>(in.gesture), in.intensity, now);
                sendAck(in, ok, ok ? nullptr : _motion.held() ? "holding_still" : "busy", now);
            }
            break;

        case InType::TopTouch: {
            int sens = 0;
            if (!proto::parseTopTouch(_rx, std::strlen(_rx), sens)) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            applyTopTouch(sens, true);
            sendAck(in, true, nullptr, now);
            if (_session) sendState(now);  // the panel's slider follows at once
            break;
        }
        case InType::Track: {
            proto::TrackUpdate u;
            if (!proto::parseTrack(_rx, std::strlen(_rx), u)) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            sendAck(in, true, nullptr, now);
            applyTrack(u.has_enabled, u.enabled, u.has_face_rise, u.face_rise_mm, now);
            break;
        }

        case InType::RadarCal: {
            proto::RadarCalUpdate u;
            if (!proto::parseRadarCal(_rx, std::strlen(_rx), u)) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            _radar_cal.merge(u, radarCalDefaults());
            saveRadarCal();
            ESP_LOGI(TAG, "radar calibration: sign %d aim %.1f deg offset x %d y %d mm height %d mm (%s)",
                     _radar_cal.x_sign, _radar_cal.aim_deg, _radar_cal.offset_x_mm, _radar_cal.offset_y_mm,
                     _radar_cal.height_mm, _radar_cal.calibrated ? "calibrated" : "defaults");
            sendAck(in, true, nullptr, now);
            sendState(now);  // the Pi shows the new values at once
            break;
        }

        case InType::FaceStyle: {
            proto::FaceStyleUpdate u;
            if (!proto::parseFaceStyle(_rx, std::strlen(_rx), u)) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            FaceStyle st = u.reset ? FaceStyle{} : _face_style;
            if (u.has_face) st.face = u.face;
            if (u.has_background) st.background = u.background;
            if (u.has_eyes) st.eyes = u.eyes;
            if (u.has_pupils) st.pupils = u.pupils;
            if (u.has_features) st.features = u.features;
            if (u.has_hair_color) st.hair_color = u.hair_color;
            if (u.has_shape) st.shape = static_cast<FaceShape>(u.shape);
            if (u.has_hair) st.hair = static_cast<HairStyle>(u.hair);
            if (u.has_nose) st.nose = static_cast<NoseShape>(u.nose);
            if (u.has_brows) st.brows = u.brows;
            if (u.has_lashes) st.lashes = u.lashes;
            if (u.has_size) st.size_pct = st.height_pct = u.size_pct;
            if (u.has_width) st.size_pct = u.width_pct;
            if (u.has_height) st.height_pct = u.height_pct;
            if (u.has_shell) st.shell = u.shell;
            if (u.has_accent) st.accent = u.accent;
            if (u.has_nose_size) st.nose_pct = u.nose_size;
            if (u.has_lips) {
                st.lips     = u.lips;
                st.lips_set = true;
            }
            _face_style = st;
            _screen.setStyle(st);
            saveFaceStyle(st);
            ESP_LOGI(TAG, "face style: shape %d hair %d nose %d (%u %%) brows %d; face #%06lx background #%06lx hair #%06lx",
                     static_cast<int>(st.shape), static_cast<int>(st.hair), static_cast<int>(st.nose), static_cast<unsigned>(st.nose_pct), st.brows,
                     (unsigned long)st.face, (unsigned long)st.background, (unsigned long)st.hair_color);
            sendAck(in, true, nullptr, now);
            break;
        }

        case InType::Reserved:
        case InType::Unknown:
        default:
            // Forward compatibility: never an error, never a disconnect.
            ++_unknown_msgs;
            if (now - _last_unknown_log_ms > 5000) {
                _last_unknown_log_ms = now;
                ESP_LOGI(TAG, "ignoring '%s' (not supported by this firmware; %lu ignored so far)", in.type_name,
                         static_cast<unsigned long>(_unknown_msgs));
            }
            sendAck(in, false, "unsupported", now);
            break;
    }
}

bool App::transmit(size_t len)
{
    if (len == 0) {
        ESP_LOGW(TAG, "encode failed (buffer too small)");
        return false;
    }
    return _bridge.send(_tx, len);
}

void App::sendHello(uint32_t now)
{
    proto::HelloInfo info;
    info.device_id  = _device_id;
    info.firmware   = config::FIRMWARE_VERSION;
    info.caps       = kCaps;
    info.caps_count = sizeof(kCaps) / sizeof(kCaps[0]);
    info.name       = config::DEVICE_NAME;  // its certificate is for <name>.local
    info.csr        = _trust.csr();         // M1.4: for pairing (the Pi ignores it when paired)
    transmit(proto::encodeHello(_tx, sizeof(_tx), info, ++_seq, now));
}

void App::applyTrust()
{
    // In PSRAM: internal RAM is scarce (the TLS link and the HTTPS page ran it out).
    static auto* pem = static_cast<char*>(heap_caps_calloc(3, devcert::kPemMax, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!pem) return;
    char* ca   = pem;
    char* cert = pem + devcert::kPemMax;
    char* key  = pem + 2 * devcert::kPemMax;
    const PiCreds& c = _trust.creds();
    if (c.usable() && devcert::toPem(c.ca, c.ca_len, "CERTIFICATE", ca, devcert::kPemMax) &&
        devcert::toPem(c.cert, c.cert_len, "CERTIFICATE", cert, devcert::kPemMax) &&
        devcert::toPem(c.key, c.key_len, "EC PRIVATE KEY", key, devcert::kPemMax)) {
        _bridge.setCredentials(ca, cert, key);
    } else {
        _bridge.setCredentials(nullptr, nullptr, nullptr);  // plain: pairing only
    }
    std::memset(key, 0, devcert::kPemMax);
    size_t cert_len = 0, key_len = 0;
    const uint8_t* server_cert = _trust.serverCert(cert_len);
    const uint8_t* server_key  = _trust.key(key_len);
    if (server_cert && server_key) _portal.setTls(server_cert, cert_len, server_key, key_len);
}

void App::sendAck(const proto::Inbound& in, bool ok, const char* error, uint32_t now)
{
    if (!in.hasRequestId()) {
        return;  // request/response correlation only when the sender asked for it
    }
    transmit(proto::encodeAck(_tx, sizeof(_tx), in.request_id, in.type_name, ok, error, ++_seq, now));
}

void App::sendLinkPing(uint32_t now)
{
    char rid[16];
    std::snprintf(rid, sizeof(rid), "sc-%lu", static_cast<unsigned long>(++_ping_counter));
    transmit(proto::encodePing(_tx, sizeof(_tx), rid, ++_seq, now));
}

void App::sendPresence(uint32_t now)
{
    const RadarSnapshot& s = _radar.snapshot();
    proto::PresenceReport p;
    p.count       = s.count;
    p.active      = static_cast<int8_t>(s.active);
    // While following is on, the active target is the attention's choice.
    if (_track_enabled) {
        p.active      = _attention.output().slot;
        p.provisional = false;
    }
    p.calibrated  = _radar_cal.calibrated;
    for (int i = 0; i < 3; ++i) {
        const auto& t = s.frame.targets[i];
        int16_t bx = 0, by = 0;
        _radar_cal.apply(t.x_mm, t.y_mm, bx, by);
        p.targets[i] = {t.valid, bx, by, t.speed_cm_s, t.resolution_mm, t.x_mm, t.y_mm};
    }
    transmit(proto::encodePresence(_tx, sizeof(_tx), p, ++_seq, now));
}

// The head lost power twice on a USB charger (2026-12-06): the Pi keeps these readings, so the next
// drop shows what the supply did just before. AXP2101 (the CoreS3's USB input, its battery, charging)
// and the StackChan base's INA226 (its battery). A value not known stays negative and is left out.
void App::readPower()
{
    proto::PowerReport p;
    p.present = true;
    const int16_t vbus = M5.Power.getVBUSVoltage();
    if (vbus >= 0) p.usb_mv = vbus;
    const int16_t bat = M5.Power.getBatteryVoltage();
    if (bat > 0) p.battery_mv = bat;
    const int32_t level = M5.Power.getBatteryLevel();
    if (bat > 0 && level >= 0 && level <= 100) p.battery_pct = level;
    const auto charging = M5.Power.isCharging();
    if (charging != m5::Power_Class::charge_unknown) p.charging = charging == m5::Power_Class::is_charging ? 1 : 0;
    const float base_v = M5StackChan.getBatteryVoltage();  // 0 without the INA226
    if (base_v > 0.1f) {
        p.base_mv = static_cast<int32_t>(std::lround(base_v * 1000.0f));
        p.base_ma = static_cast<int32_t>(std::lround(M5StackChan.getBatteryCurrent() * 1000.0f));
    }
    _power = p;
}

void App::sendState(uint32_t now)
{
    const BridgeStatus bs = _bridge.status();
    proto::StateReport st;
    st.owner           = toString(_motion.owner());
    const attention::State as = _attention.output().state;
    st.tracking        = _track_enabled && _motion.owner() == MotionOwner::AutoTrack &&
                         as != attention::State::NoTarget && as != attention::State::Released;
    st.speaking        = false;
    st.selftest_active = _motion.selfTestActive();
    st.ota_active      = _ota_active;
    st.still           = _motion.held() ? 1 : 0;
    st.head_yaw_deg    = _motion.commanded().yaw_deg;
    st.head_pitch_deg  = _motion.commanded().pitch_deg;
    st.torque_enabled  = _motion.torqueEnabled();
    st.wifi_rssi       = bs.rssi;
    st.uptime_ms       = now;
    st.free_heap       = ESP.getFreeHeap();
    st.radar_cal       = _radar_cal.report();
    st.attention       = attentionReport();
    st.idle            = face::toString(_idle.state());
    st.top_touch       = static_cast<int8_t>(_top_touch);
    st.power           = _power;
    st.privacy         = _privacy;
    st.eye_present     = true;
    st.eye_active      = _eye.correction().active;
    st.eye_yaw_deg     = _eye.correction().yaw_deg;
    st.eye_pitch_deg   = _eye.correction().pitch_deg;
    transmit(proto::encodeState(_tx, sizeof(_tx), st, ++_seq, now));
}

proto::RadarDiagReport App::radarDiag() const
{
    const RadarSnapshot& s = _radar.snapshot();
    proto::RadarDiagReport r;
    r.status                = ld2450::toString(s.status);
    r.bytes_received        = s.stats.bytes_received;
    r.valid_frames          = s.stats.valid_frames;
    r.invalid_frames        = s.stats.invalid_frames;
    r.resync_count          = s.stats.resync_count;
    r.last_frame_age_ms     = s.last_frame_age_ms;
    r.frame_rate_hz         = s.frame_rate_hz;
    r.detected_target_count = s.count;
    return r;
}

void App::sendDiag(uint32_t now, const char* request_id)
{
    const BridgeStatus bs = _bridge.status();
    proto::LinkDiagReport link;
    link.ws_connects = bs.ws_connects;
    link.rtt_ms      = _rtt_ms;
    link.tx_dropped  = bs.tx_dropped;
    link.rx_dropped  = bs.rx_dropped;
    transmit(proto::encodeDiag(_tx, sizeof(_tx), radarDiag(), link, request_id, ++_seq, now));
}

void App::logRadar(uint32_t now)
{
    (void)now;
    const uint32_t frames = _screen.takeFrames(), slowest = _screen.takeSlowestUs();
    uint32_t ff = 0, fus = 0, pus = 0, ppx = 0;
    _screen.takeFaceTotals(ff, fus, pus, ppx);
    if (frames > 0) {
        ESP_LOGI(TAG, "screen: %lu frames drawn, slowest %lu us; face frames %lu, average %lu us (push %lu us, %lu px); "
                 "main loop slowest pass %lu us (drawing runs in its own task)", (unsigned long)frames,
                 (unsigned long)slowest, (unsigned long)ff, (unsigned long)(ff ? fus / ff : 0),
                 (unsigned long)(ff ? pus / ff : 0), (unsigned long)(ff ? ppx / ff : 0), (unsigned long)_loop_us_max);
    }
    _loop_us_max = 0;
    const RadarSnapshot& s = _radar.snapshot();
    const proto::RadarDiagReport r = radarDiag();
    if (s.active >= 0) {
        const auto& t = s.frame.targets[s.active];
        int16_t bx = 0, by = 0;
        _radar_cal.apply(t.x_mm, t.y_mm, bx, by);
        ESP_LOGI(TAG,
                 "radar %s %.1fHz bytes=%lu valid=%lu invalid=%lu resync=%lu age=%ldms targets=%u active=#%d "
                 "x=%d y=%d v=%d",
                 r.status, r.frame_rate_hz, (unsigned long)r.bytes_received, (unsigned long)r.valid_frames,
                 (unsigned long)r.invalid_frames, (unsigned long)r.resync_count, (long)r.last_frame_age_ms, s.count,
                 s.active, bx, by, t.speed_cm_s);
    } else {
        ESP_LOGI(TAG, "radar %s %.1fHz bytes=%lu valid=%lu invalid=%lu resync=%lu age=%ldms targets=0", r.status,
                 r.frame_rate_hz, (unsigned long)r.bytes_received, (unsigned long)r.valid_frames,
                 (unsigned long)r.invalid_frames, (unsigned long)r.resync_count,
                 r.last_frame_age_ms == UINT32_MAX ? -1L : (long)r.last_frame_age_ms);
    }
    const radarlink::SeqTracker& l = _radar.link();
    if (l.received() > 0) {
        ESP_LOGI(TAG, "radar source %s; body link from %s: packets=%lu lost=%lu late=%lu body_restarts=%lu",
                 toString(s.source), _radar.sender().toString().c_str(), (unsigned long)l.received(),
                 (unsigned long)l.lost(), (unsigned long)l.late(), (unsigned long)l.restarts());
    }
}

// The face style survives restarts (NVS, namespace "face").
void App::loadFaceStyle()
{
    Preferences prefs;
    if (!prefs.begin("face", true)) {
        return;  // nothing saved yet: defaults
    }
    FaceStyle st;
    // Older saves are the same layout, cut short: before the face size (both
    // sizes keep their defaults), and with one size (it becomes the height too).
    constexpr size_t kNoSize  = offsetof(FaceStyle, size_pct);
    constexpr size_t kOneSize = offsetof(FaceStyle, height_pct);
    constexpr size_t kNoShell = offsetof(FaceStyle, shell);  // before the helmet's colours (they keep defaults)
    constexpr size_t kNoNose  = offsetof(FaceStyle, nose_pct);  // before the nose size (100 %)
    const size_t len          = prefs.getBytesLength("style");
    if ((len == sizeof(st) || len == kNoSize || len == kOneSize || len == kNoShell || len == kNoNose) &&
        prefs.getBytes("style", &st, len) == len) {
        if (len == kOneSize) st.height_pct = st.size_pct;
        if (st.nose_pct < 50 || st.nose_pct > 250) st.nose_pct = 100;
        _face.setStyle(st);  // before the screen task starts
        _face_style = st;
        ESP_LOGI(TAG, "face style restored (%u bytes)", static_cast<unsigned>(len));
    }
    prefs.end();
}

void App::saveFaceStyle(const FaceStyle& st)
{
    Preferences prefs;
    if (prefs.begin("face", false)) {
        prefs.putBytes("style", &st, sizeof(st));
        prefs.end();
    }
}

// One radar frame -> the attention, in body coordinates.
void App::updateAttention(uint32_t now)
{
    const RadarSnapshot& s = _radar.snapshot();
    if (s.stats.valid_frames == _radar_frames_fed || s.status != ld2450::RadarStatus::Ok) {
        _attention.tick(now);  // no new frame: only the timers run
        return;
    }
    _radar_frames_fed = s.stats.valid_frames;
    attention::Detection d[3];
    size_t n = 0;
    for (int i = 0; i < 3; ++i) {
        const auto& t = s.frame.targets[i];
        if (!t.valid) continue;
        _radar_cal.apply(t.x_mm, t.y_mm, d[n].x_mm, d[n].y_mm);
        d[n].slot = static_cast<int8_t>(i);
        ++n;
    }
    _attention.update(now, d, n);
}

// Eyes first, then the head (GazeController). Runs at the gaze rate.
void App::updateGaze(uint32_t now)
{
    // Manual control is for a look around: with "follow people" on it expires.
    if (_track_enabled && !_motion.selfTestActive() &&
        (_motion.owner() == MotionOwner::ManualGaze || _motion.owner() == MotionOwner::ManualHead) &&
        now - _manual_at >= config::MANUAL_RELEASE_MS) {
        _motion.setOwner(MotionOwner::AutoTrack);
        ESP_LOGI(TAG, "no manual command for %lu s -> AUTO_TRACK (follow people is on)",
                 static_cast<unsigned long>(config::MANUAL_RELEASE_MS / 1000));
    }
    const MotionOwner owner = _motion.owner();
    if (sleepy() && owner == MotionOwner::AutoTrack) {
        // Sleepy: the head holds where it is and the eyes rest (no following, no looking at the speaker).
        _eyes_steered = false;
        return;
    }
    if (owner != _gaze_owner) {
        // Someone else moved the head meanwhile: start from where it is now.
        _gaze.syncHead(_motion.hasCommanded() ? _motion.commanded()
                                              : HeadPose{config::HEAD_NEUTRAL_YAW_DEG, config::HEAD_NEUTRAL_PITCH_DEG});
        _gaze_owner = owner;
    }
    _eyes_steered = false;
    if (_motion.hasCommanded()) _gaze.trackHead(_motion.commanded());  // where the head is on its smooth path

    if (owner == MotionOwner::ManualGaze) {
        const GazeOutput& g = _gaze.update(now);
        if (g.move) _motion.submit(MotionOwner::ManualGaze, g.pose, g.speed);
        _eyes_steered = true;
        _eye_x        = g.eye_x;
        _eye_y        = g.eye_y;
        return;
    }
    if (owner != MotionOwner::AutoTrack || !_track_enabled || _motion.gestureActive()) {
        // Following is off (or a gesture plays): the head holds. While the robot speaks, its eyes
        // still look at the person it talks to (slice E); otherwise they idle.
        const attention::Output& a = _attention.output();
        if (_speech_beh.speaking(now) && a.has_target && !_motion.selfTestActive()) {
            const HeadPose dir  = GazeController::directionTo(a.x_mm, a.y_mm, _face_rise_mm);
            const HeadPose head = _motion.hasCommanded()
                                      ? _motion.commanded()
                                      : HeadPose{config::HEAD_NEUTRAL_YAW_DEG, config::HEAD_NEUTRAL_PITCH_DEG};
            _eyes_steered = true;
            _eye_x = std::clamp((dir.yaw_deg - head.yaw_deg) / config::GAZE_EYE_RANGE_YAW_DEG, -1.0f, 1.0f);
            _eye_y = std::clamp((dir.pitch_deg - head.pitch_deg) / config::GAZE_EYE_RANGE_PITCH_DEG, -1.0f, 1.0f);
        }
        return;
    }

    const attention::Output& a = _attention.output();
    const float eye_dt = _eye_at ? (now - _eye_at) / 1000.0f : 0.0f;
    _eye_at            = now;
    if (a.has_target) {
        HeadPose dir = GazeController::directionTo(a.x_mm, a.y_mm, _face_rise_mm);
        // Eye contact: the face the Pi found near the radar target fine-tunes it (zero without one).
        const eyecontact::Correction& ec = _eye.update(dir.yaw_deg, dir.pitch_deg, now, eye_dt);
        dir.yaw_deg += ec.yaw_deg;
        dir.pitch_deg += ec.pitch_deg;
        _gaze.setDirection(dir.yaw_deg, dir.pitch_deg);
        const GazeOutput& g = _gaze.update(now);
        if (g.move) {
            _motion.submit(MotionOwner::AutoTrack, g.pose, g.speed);
            _head_tracked = true;
        }
        _eyes_steered = true;
        _eye_x        = g.eye_x;
        _eye_y        = g.eye_y;
    } else {
        _eye.idle(eye_dt);  // no one to look at: the correction fades
        if (_head_tracked) {
            // Everyone has left (released, then no target): ease back to neutral once.
            _gaze.setDirection(config::HEAD_NEUTRAL_YAW_DEG, config::HEAD_NEUTRAL_PITCH_DEG);
            const GazeOutput& g = _gaze.update(now);
            if (g.move) _motion.submit(MotionOwner::AutoTrack, g.pose, config::GAZE_RETURN_SPEED);
            const HeadPose est = _gaze.headEstimate();
            if (std::fabs(est.yaw_deg - config::HEAD_NEUTRAL_YAW_DEG) < 1.0f &&
                std::fabs(est.pitch_deg - config::HEAD_NEUTRAL_PITCH_DEG) < 1.0f) {
                _head_tracked = false;
            }
        }
    }
}

proto::AttentionReport App::attentionReport() const
{
    const attention::Output& a = _attention.output();
    proto::AttentionReport r;
    r.present      = true;
    r.enabled      = _track_enabled;
    r.state        = attention::toString(a.state);
    r.has_target   = a.has_target;
    r.track        = a.track_id;
    r.x_mm         = static_cast<int16_t>(a.x_mm);
    r.y_mm         = static_cast<int16_t>(a.y_mm);
    r.vx_mm_s      = static_cast<int16_t>(a.vx_mm_s);
    r.vy_mm_s      = static_cast<int16_t>(a.vy_mm_s);
    r.tracks       = a.tracks;
    r.ghosts       = a.ghosts;
    r.face_rise_mm = _face_rise_mm;
    if (a.has_target) {
        const HeadPose dir = GazeController::directionTo(a.x_mm, a.y_mm, _face_rise_mm);
        r.yaw_deg          = dir.yaw_deg;
        r.pitch_deg        = dir.pitch_deg;
    }
    return r;
}

// The `track` setting, from the Pi or from the head's own web page.
void App::applyTrack(bool has_enabled, bool enabled, bool has_face_rise, int16_t face_rise_mm, uint32_t now)
{
    if (has_enabled) _track_enabled = enabled;
    if (has_face_rise) _face_rise_mm = face_rise_mm;
    // Turning "follow people" on means: follow now. A manual look or head pose from
    // before would otherwise keep the head (the attention found the person, the head
    // stayed put: 2026-11-30). A self-test keeps going.
    if (has_enabled && enabled && !_motion.selfTestActive() && _motion.owner() != MotionOwner::AutoTrack) {
        _motion.setOwner(MotionOwner::AutoTrack);
        ESP_LOGI(TAG, "follow people on -> AUTO_TRACK");
    }
    saveTrackSettings();
    ESP_LOGI(TAG, "follow people: %s, faces %+d mm from the eyes", _track_enabled ? "ON" : "off", _face_rise_mm);
    if (_session) sendState(now);  // the Pi's panel shows it at once
}

// ---- the head's web page (WebPortal); runs in the main loop ----

void App::portalStatus(JsonDocument& doc)
{
    char board[40];
    const char* tail = std::strrchr(_device_id, '-');
    std::snprintf(board, sizeof(board), "StackChan Head %s", tail ? tail + 1 : _device_id);
    doc["board"]     = board;
    doc["pi_host"]   = PI_HOST;
    doc["rtt_ms"]    = _rtt_ms;
    doc["owner"]     = toString(_motion.owner());
    JsonObject head  = doc["head"].to<JsonObject>();
    head["yaw"]      = static_cast<int>(std::lround(_motion.commanded().yaw_deg));
    head["pitch"]    = static_cast<int>(std::lround(_motion.commanded().pitch_deg));
    doc["torque"]    = _motion.torqueEnabled();
    doc["still"]     = _motion.held();  // hold still: no head motion (2026-12-07)
    if (_motion.selfTestRuns() > 0) {  // the last self-test (homing at start): how far a servo was off
        const float miss       = _motion.selfTestMissDeg();
        doc["selftest_miss_deg"] = miss < 0.0f ? -1.0f : std::round(miss * 10.0f) / 10.0f;
    }
    doc["mood"]      = proto::toString(static_cast<proto::Emotion>(_mixer.mood()));
    doc["idle"]      = face::toString(_idle.state());
    doc["uptime_ms"] = millis();
    doc["free_heap"] = ESP.getFreeHeap();
    doc["min_free_heap"] = ESP.getMinFreeHeap();
    doc["free_internal"]    = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    doc["internal_largest"] = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    doc["internal_min_10s"] = _int_min_last;
    {
        JsonObject af = doc["alloc_fails"].to<JsonObject>();
        af["count"]     = allocfail::count.load();
        af["internal"]  = allocfail::internal_count.load();
        af["last_size"] = allocfail::last_size.load();
        af["last_caps"] = allocfail::last_caps.load();
        af["last_ms"]   = allocfail::last_ms.load();
        const BridgeStatus bs = _bridge.status();
        doc["ws_drop_count"] = bs.drop_count;
        JsonArray drops      = doc["ws_drops"].to<JsonArray>();
        for (const WsDrop& d : bs.drops) {
            if (!d.at_ms) break;
            JsonObject o = drops.add<JsonObject>();
            o["at_ms"]   = d.at_ms;
            o["rx_age_ms"] = d.rx_age_ms;
            o["free_internal"] = d.free_internal;
            o["largest"] = d.largest;
            o["send_fails"] = d.send_fails;
        }
    }
    doc["link_tls"]         = _bridge.secure();
    doc["reset_reason"]  = runlog::resetReason();
    doc["net_rejoins"]   = _bridge.status().rejoins;
    doc["wifi_bssid"]    = _bridge.status().bssid;
    doc["wifi_channel"]  = _bridge.status().channel;
    doc["wifi_ap_pin"]   = _bridge.status().pinned_ap;  // "" = the strongest
    doc["camera"]        = _camera.sensor();
    doc["camera_mode"]   = _camera.mode();
    doc["camera_locked"] = WebPortal::cameraLocked();
    doc["camera_pictures"] = _camera.pictures();
    if (_camera.error()[0]) doc["camera_error"] = _camera.error();
    {
        JsonObject ec = doc["eye_contact"].to<JsonObject>();  // M9 slice 2
        ec["active"]  = _eye.correction().active;
        ec["yaw"]     = std::round(_eye.correction().yaw_deg * 10.0f) / 10.0f;
        ec["pitch"]   = std::round(_eye.correction().pitch_deg * 10.0f) / 10.0f;
        if (_eye.hasFace()) ec["face_age_ms"] = _eye.faceAgeMs(millis());
    }
    if (_camera.freeInternalOpen()) doc["camera_free_internal"] = _camera.freeInternalOpen();
    if (_privacy >= 0) doc["privacy"] = _privacy == 1;
    if (_power.present) {
        JsonObject power = doc["power"].to<JsonObject>();
        if (_power.usb_mv >= 0) power["usb_mv"] = _power.usb_mv;
        if (_power.battery_mv >= 0) power["battery_mv"] = _power.battery_mv;
        if (_power.battery_pct >= 0) power["battery_pct"] = _power.battery_pct;
        if (_power.charging >= 0) power["charging"] = _power.charging == 1;
        if (_power.base_mv >= 0) {
            power["base_mv"] = _power.base_mv;
            power["base_ma"] = _power.base_ma;
        }
    }
    if (runlog::previous().valid) {
        const runlog::Previous& p = runlog::previous();
        JsonObject prev  = doc["previous_run"].to<JsonObject>();
        prev["uptime_s"]  = p.uptime_s;
        prev["wifi"]      = p.wifi;
        prev["link"]      = p.ws;
        prev["link_down_s"] = p.ws_down_s;
        prev["rssi"]      = p.rssi;
        prev["min_heap"]  = p.min_heap;
    }
    if (runlog::crash().valid) {
        const runlog::Crash& c = runlog::crash();
        JsonObject crash = doc["crash_dump"].to<JsonObject>();
        crash["task"]    = c.task;
        char hex[12];
        std::snprintf(hex, sizeof(hex), "0x%08lx", static_cast<unsigned long>(c.pc));
        crash["pc"]      = hex;
        JsonArray bt     = crash["backtrace"].to<JsonArray>();
        for (uint8_t i = 0; i < c.depth; ++i) {
            std::snprintf(hex, sizeof(hex), "0x%08lx", static_cast<unsigned long>(c.bt[i]));
            bt.add(hex);
        }
        crash["corrupted"] = c.corrupted;
        crash["elf_sha"]   = c.elf_sha;
        if (c.starved[0]) crash["starved"] = c.starved;
    }
    if (runlog::cpu().valid) {
        const runlog::CpuLoad& l = runlog::cpu();
        JsonObject cpu = doc["cpu"].to<JsonObject>();
        JsonArray idle = cpu["idle_pct"].to<JsonArray>();
        idle.add(l.idle[0]);
        idle.add(l.idle[1]);
        JsonArray least = cpu["least_idle_pct"].to<JsonArray>();
        least.add(l.least_idle[0]);
        least.add(l.least_idle[1]);
        JsonArray least_at = cpu["least_idle_at_s"].to<JsonArray>();
        least_at.add(l.least_idle_at_s[0]);
        least_at.add(l.least_idle_at_s[1]);
        JsonArray top = cpu["busiest"].to<JsonArray>();
        for (uint8_t i = 0; i < l.count; ++i) {
            JsonObject t = top.add<JsonObject>();
            t["task"] = l.top[i].name;
            t["core"] = l.top[i].core;
            t["pct"]  = l.top[i].pct;
        }
    }

    const RadarSnapshot& s = _radar.snapshot();
    JsonObject radar       = doc["radar"].to<JsonObject>();
    radar["status"]        = ld2450::toString(s.status);
    radar["hz"]            = std::lround(s.frame_rate_hz * 10.0f) / 10.0;
    radar["valid"]         = s.stats.valid_frames;
    radar["invalid"]       = s.stats.invalid_frames;
    radar["source"]        = s.source == RadarSource::Network ? "body" : (s.source == RadarSource::Uart ? "head's own port" : "none");
    JsonArray targets      = doc["targets"].to<JsonArray>();
    for (int i = 0; i < 3; ++i) {
        const auto& t = s.frame.targets[i];
        if (!t.valid || s.status != ld2450::RadarStatus::Ok) continue;
        int16_t bx = 0, by = 0;
        _radar_cal.apply(t.x_mm, t.y_mm, bx, by);
        JsonObject o = targets.add<JsonObject>();
        o["x"]       = bx;
        o["y"]       = by;
    }
    const proto::RadarCalReport rc = _radar_cal.report();
    JsonObject cal       = doc["radar_cal"].to<JsonObject>();
    cal["calibrated"]    = rc.calibrated;
    cal["x_sign"]        = rc.x_sign;
    cal["aim_deg"]       = std::lround(rc.aim_deg * 10.0f) / 10.0;
    cal["offset_x_mm"]   = rc.offset_x_mm;
    cal["offset_y_mm"]   = rc.offset_y_mm;

    const proto::AttentionReport a = attentionReport();
    JsonObject att    = doc["attention"].to<JsonObject>();
    att["enabled"]    = a.enabled;
    att["state"]      = a.state;
    att["ghosts"]     = a.ghosts;
    att["face_rise_mm"] = a.face_rise_mm;
    if (a.has_target) {
        att["x_mm"]    = a.x_mm;
        att["y_mm"]    = a.y_mm;
        att["yaw_deg"] = std::lround(a.yaw_deg * 10.0f) / 10.0;
    }

    // Links to the rest of the robot: the body (it sends the radar frames) and the Pi's panel.
    JsonObject links = doc["links"].to<JsonObject>();
    char url[64];
    if (wa_shared()) {  // paired: through /sso/go, so the login comes along (M1.4)
        links["body"]  = "/sso/go?to=body";
        links["panel"] = "/sso/go?to=panel";
    } else {
        if (_radar.link().received() > 0) {
            std::snprintf(url, sizeof(url), "http://%s/", _radar.sender().toString().c_str());
            links["body"] = url;
        }
        std::snprintf(url, sizeof(url), "http://%s:8080/", PI_HOST);
        links["panel"] = url;
    }
    // M1.4: pairing and the login, for the page's "Pi pairing" box (never a secret)
    doc["paired"] = _trust.paired();
    if (_trust.pairing()) doc["pairing_code"] = _trust.code();
    doc["auth"] = wa_shared() ? "shared" : "local";
    char fp[100];
    if (_trust.caFingerprint(fp, sizeof(fp))) doc["ca_fingerprint"] = fp;
}

const char* App::portalTrack(JsonObjectConst body)
{
    JsonVariantConst en = body["enabled"], fr = body["face_rise_mm"];
    if (en.isNull() && fr.isNull()) return "Nothing to change";
    if (!en.isNull() && !en.is<bool>()) return "enabled must be true or false";
    if (!fr.isNull() && (!fr.is<int32_t>() || fr.as<int32_t>() < -proto::kFaceRiseMaxMm ||
                         fr.as<int32_t>() > proto::kFaceRiseMaxMm)) {
        return "face_rise_mm must be within -1000..1000";
    }
    applyTrack(!en.isNull(), en.as<bool>(), !fr.isNull(), static_cast<int16_t>(fr.as<int32_t>()), millis());
    return nullptr;
}

const char* App::portalHead(const char* action)
{
    const uint32_t now = millis();
    if (std::strcmp(action, "auto") == 0) {
        _motion.setOwner(MotionOwner::AutoTrack);
        ESP_LOGI(TAG, "web: -> AUTO_TRACK");
        return nullptr;
    }
    if (std::strcmp(action, "ahead") == 0) {
        _motion.setOwner(MotionOwner::ManualHead);
        _motion.submit(MotionOwner::ManualHead, {config::HEAD_NEUTRAL_YAW_DEG, config::HEAD_NEUTRAL_PITCH_DEG}, 0.3f);
        _manual_at = now;
        ESP_LOGI(TAG, "web: look straight ahead -> MANUAL_HEAD");
        return nullptr;
    }
    if (std::strcmp(action, "sleep") == 0) {
        _idle.sleepNow(now);  // a tap on the head, or any message, wakes it
        ESP_LOGI(TAG, "web: sleep now");
        return nullptr;
    }
    if (std::strcmp(action, "selftest") == 0) {
        if (_motion.held()) return "The head holds still (switch it off first)";
        return _motion.startSelfTest(now) ? nullptr : "Busy (a gesture or another test is running)";
    }
    return "Unknown action";
}

// Following people is a saved setting (NVS, namespace "attention"); off by default,
// so the head stays limp and still after power-on until someone switches it on.
// The touch sensor on top of the head: 1..16 = the Si12T's type low levels 0-7, then high 0-7.
void App::applyTopTouch(int sensitivity, bool save)
{
    if (sensitivity < proto::kTopTouchMin || sensitivity > proto::kTopTouchMax) {
        sensitivity = config::TOP_TOUCH_DEFAULT;
    }
    _top_touch       = sensitivity;
    const bool high  = sensitivity > 8;
    const int level  = (sensitivity - 1) % 8;
    M5StackChan.TouchSensor.setSensitivity(high ? SI12T_Type_High : SI12T_Type_Low,
                                           static_cast<SI12T_Sensitivity_Level>(level));
    ESP_LOGI(TAG, "top touch sensitivity %d (%s, level %d)", sensitivity, high ? "high" : "low", level);
    if (save) {
        Preferences prefs;
        if (prefs.begin("attention", false)) {
            prefs.putChar("top_touch", static_cast<int8_t>(sensitivity));
            prefs.end();
        }
    }
}

void App::loadTrackSettings()
{
    _track_enabled = false;
    _face_rise_mm  = config::FACE_RISE_DEFAULT_MM;
    Preferences prefs;
    if (!prefs.begin("attention", true)) {
        applyTopTouch(config::TOP_TOUCH_DEFAULT, false);
        return;
    }
    _track_enabled = prefs.getBool("enabled", false);
    _face_rise_mm  = prefs.getShort("face_rise", config::FACE_RISE_DEFAULT_MM);
    const int touch = prefs.getChar("top_touch", config::TOP_TOUCH_DEFAULT);
    prefs.end();
    applyTopTouch(touch, false);
    ESP_LOGI(TAG, "follow people: %s, faces %+d mm from the eyes", _track_enabled ? "ON" : "off", _face_rise_mm);
}

void App::saveTrackSettings()
{
    Preferences prefs;
    if (prefs.begin("attention", false)) {
        prefs.putBool("enabled", _track_enabled);
        prefs.putShort("face_rise", _face_rise_mm);
        prefs.end();
    }
}

// The radar calibration survives restarts (NVS, namespace "radar"). Until one is
// saved, the build default applies (RADAR_X_SIGN, no aim or offset).
RadarCalibration App::radarCalDefaults() const
{
    RadarCalibration d;
    d.x_sign = static_cast<int8_t>(config::RADAR_X_SIGN);
    return d;
}

void App::loadRadarCal()
{
    _radar_cal = radarCalDefaults();
    Preferences prefs;
    if (!prefs.begin("radar", true)) {
        return;
    }
    RadarCalibration c;
    if (prefs.getBytesLength("cal") == sizeof(c) && prefs.getBytes("cal", &c, sizeof(c)) == sizeof(c) &&
        (c.x_sign == 1 || c.x_sign == -1) && std::isfinite(c.aim_deg)) {
        _radar_cal = c;
        ESP_LOGI(TAG, "radar calibration restored: sign %d aim %.1f offset %d/%d height %d", c.x_sign, c.aim_deg,
                 c.offset_x_mm, c.offset_y_mm, c.height_mm);
    }
    prefs.end();
}

void App::saveRadarCal()
{
    Preferences prefs;
    if (prefs.begin("radar", false)) {
        if (_radar_cal.calibrated) {
            prefs.putBytes("cal", &_radar_cal, sizeof(_radar_cal));
        } else {
            prefs.remove("cal");  // a reset goes back to the build defaults
        }
        prefs.end();
    }
}

bool App::playGesture(gestures::Gesture g, float intensity, uint32_t now, bool soft)
{
    // A soft gesture only fills time: the thinking turn (while the Pi thinks, ~4.5 s), a speech beat or
    // the look aside as it starts to speak. A nod, a shake or an emotion's gesture that comes meanwhile
    // takes over from it (2026-12-04: the nods were refused); a soft one never cuts a real one short.
    const bool replace = _motion.gestureActive() && _gesture_soft;
    if (_motion.gestureActive() && !replace) {
        ESP_LOGW(TAG, "gesture %d refused: gesture %d still playing", static_cast<int>(g),
                 static_cast<int>(_gesture_kind));
        return false;
    }
    const bool sided = g == gestures::Gesture::Tilt || g == gestures::Gesture::LookAway;
    if (sided) _gesture_side = -_gesture_side;
    const size_t n = gestures::headFrames(g, intensity, _gesture_frames, gestures::kMaxFrames, _gesture_side);
    const bool ok  = n > 0 && (replace ? _motion.replaceGesture(_gesture_frames, n, now)
                                       : _motion.startGesture(_gesture_frames, n, now));
    if (!ok) {
        ESP_LOGW(TAG, "gesture refused (self-test or OTA)");
        return false;
    }
    _gesture_kind = g;
    _gesture_soft = soft;
    return true;
}

// While the robot speaks (slice E): at a new phrase now and then a small beat of the head (a slight
// dip or turn, back to where it was) and a blink. Never over another gesture, the self-test or a
// limp head; the eyes look at the person meanwhile (updateGaze).
void App::onSpeech(proto::SpeechState s, uint32_t now)
{
    switch (s) {
        case proto::SpeechState::Start:
            _speech_beh.start(now);
            break;
        case proto::SpeechState::Stop:
            _speech_beh.stop(now);
            break;
        case proto::SpeechState::Phrase: {
            const auto a = _speech_beh.phrase(now);
            if (a.blink) _blink.trigger(now);
            const bool free = !sleepy() && !_motion.gestureActive() && !_motion.selfTestActive() &&
                              _motion.torqueEnabled() && _motion.hasCommanded();
            if (a.look_away && free) {
                // As it starts to speak: a look aside while the thought forms, then back to the person.
                playGesture(gestures::Gesture::LookAway, config::SPEECH_LOOK_AWAY_INTENSITY, now, true);
            } else if (a.beat && free) {
                const size_t n = _speech_beh.beatFrames(_beat_frames, 4);
                if (n > 0 && _motion.startGesture(_beat_frames, n, now)) {
                    _gesture_kind = gestures::Gesture::Nod;
                    _gesture_soft = true;
                }
            }
            break;
        }
    }
}

// The 12 RGB LEDs on the head's sides: green while the Pi listens to a sentence,
// otherwise the hair's colour (the helmet's shell for the robot helmet), off for a face
// with neither. Written only when the colour changes (each write is an I2C transfer).
void App::updateLeds(uint32_t now)
{
    const bool fresh     = _session && _listen_at != 0 && now - _listen_at < 15000;
    const bool listening = fresh && _listen.state == proto::ListenActivity::Listening;
    uint32_t rgb         = 0;
    if (listening) {
        rgb = config::LED_LISTENING_RGB;
    } else if (_face_style.shape == FaceShape::Helmet) {
        rgb = _face_style.shell;
    } else if (_face_style.hair != HairStyle::None) {
        rgb = _face_style.hair_color;
    }
    if (static_cast<int64_t>(rgb) == _led_color) {
        return;
    }
    _led_color   = rgb;
    const auto c = [](uint32_t v, int shift) {
        return static_cast<uint8_t>(((v >> shift) & 0xFF) * config::LED_BRIGHTNESS_PCT / 100);
    };
    M5StackChan.showRgbColor(c(rgb, 16), c(rgb, 8), c(rgb, 0));
    ESP_LOGI(TAG, "LEDs #%06lx%s", static_cast<unsigned long>(rgb), listening ? " (listening)" : "");
}

void App::pollTouch(uint32_t now)
{
    // The touch sensor on top of the head (three zones, front to back): a short touch there is
    // the Talk key, as on the body: the Pi listens to one sentence. The touch must reach all three
    // zones (front, middle, back: a flat hand or fingers across the top; user, 2026-12-01, after taps
    // nobody made) and last at least TOP_TAP_MIN_MS. A touch held
    // longer than TOP_TAP_MAX_MS (a hand resting there) does not count, nor one within 0.8 s of
    // the last (one touch can bounce).
    M5StackChan.TouchSensor.update();
    {
        static std::array<uint8_t, 3> last{};
        const auto& in = M5StackChan.TouchSensor.getIntensities();
        if (in != last) {
            last = in;
            ESP_LOGD(TAG, "top touch: front %u middle %u back %u", in[0], in[1], in[2]);
        }
    }
    if (M5StackChan.TouchSensor.wasPressed()) {
        _top_pressed_ms = now;
        _top_zones      = 0;
    }
    if (_top_pressed_ms != 0) {  // which zones this touch reached
        const auto& in = M5StackChan.TouchSensor.getIntensities();
        for (size_t z = 0; z < in.size(); ++z) {
            if (in[z] > 0) _top_zones |= static_cast<uint8_t>(1u << z);
        }
    }
    if (M5StackChan.TouchSensor.wasReleased() && _top_pressed_ms != 0) {
        const uint32_t held = now - _top_pressed_ms;
        _top_pressed_ms     = 0;
        if (held < config::TOP_TAP_MIN_MS) {
            ESP_LOGI(TAG, "top touch of %lu ms ignored (too short for a tap)", static_cast<unsigned long>(held));
        } else if (_top_zones != 0b111) {
            ESP_LOGI(TAG, "top touch ignored: zones %c%c%c, all three needed", _top_zones & 1 ? 'F' : '-',
                     _top_zones & 2 ? 'M' : '-', _top_zones & 4 ? 'B' : '-');
        } else if (held <= config::TOP_TAP_MAX_MS && now - _last_top_tap_ms >= 800) {
            _last_top_tap_ms = now;
            _idle.interact(now);
            ESP_LOGI(TAG, "tap on top of the head (%lu ms): talk", static_cast<unsigned long>(held));
            if (_session) {
                transmit(proto::encodeButton(_tx, sizeof(_tx), proto::ButtonKey::Talk, proto::ButtonAction::Click,
                                             ++_seq, now));
            }
        }
    }
    M5.update();
    if (M5.Touch.getCount() > 0 && M5.Touch.getDetail().wasPressed()) {
        if (sleepy() && static_cast<int32_t>(_status_until_ms - now) <= 0) {
            // A poke on the sleepy face wakes the robot (surprised), nothing else; the Pi wakes the body too.
            const auto& d = M5.Touch.getDetail();
            wakeUp(now);
            ESP_LOGI(TAG, "poke on the sleepy face: waking up");
            if (_session) {
                transmit(proto::encodeTouch(_tx, sizeof(_tx), proto::TouchGesture::Tap, proto::TouchRegion::Face,
                                            std::max<int32_t>(0, d.x), std::max<int32_t>(0, d.y), ++_seq, now));
            }
            return;
        }
        _idle.interact(now);  // a tap wakes the face too
        // Tap: show the status screen; tap again while it is up to go back.
        const bool showing = static_cast<int32_t>(_status_until_ms - now) > 0;
        _status_until_ms   = showing ? now : now + config::STATUS_ON_TAP_MS;
    }
}

// Idle: nobody interacted for a while -> drowsy, then asleep; any interaction
// (or a person the radar sees) wakes the face: a blink, a brief surprise, then
// the mood the Pi last set. Only the face; the head never moves for this.
void App::updateIdle(uint32_t now)
{
    // Someone arriving (the attention newly finds a person, or finds them again)
    // is an interaction. Someone just sitting there is not: a robot left alone
    // with a quiet person may get drowsy, and a tap or a word wakes it.
    const attention::State as = _attention.output().state;
    if (as != _idle_seen && (as == attention::State::Acquired || as == attention::State::Reacquiring)) {
        _idle.interact(now);
    }
    _idle_seen = as;
    _idle.update(now);
    if (_idle.takeWakeUp()) {
        startSurprise(now);
        ESP_LOGI(TAG, "idle: waking up");
    }
    (void)_idle.takeAwake();  // the surprise has its own end (below)
    if (_wake_until_ms != 0 && static_cast<int32_t>(now - _wake_until_ms) >= 0) {
        _wake_until_ms = 0;
        // Back to the Pi's mood, unless something else (listening, a new emotion) took the face meanwhile.
        if (_mixer.mood() == face::Mood::Surprised) _mixer.setMood(_pi_mood, _pi_intensity);
    }
    const face::IdleState st = _idle.state();
    if (st == face::IdleState::Drowsy || st == face::IdleState::Asleep) {
        // Sleepier by the minute; setMood eases there, so calling it each frame is smooth.
        if (_mixer.mood() != face::Mood::Sleepy || std::fabs(_mixer.intensity() - _idle.sleepiness()) > 0.02f) {
            if (_mixer.mood() != face::Mood::Sleepy) ESP_LOGI(TAG, "idle: %s", face::toString(st));
            _mixer.setMood(face::Mood::Sleepy, std::max(0.05f, _idle.sleepiness()));
        }
    }
}

// A poke on a sleepy robot (2026-12-05): awake, a blink and a surprised look; a sleepy mood from the
// Pi is over too (afterwards neutral, until the Pi says otherwise).
void App::wakeUp(uint32_t now)
{
    _idle.interact(now);
    (void)_idle.takeWakeUp();  // the surprise starts here
    if (_pi_mood == face::Mood::Sleepy) {
        _pi_mood      = face::Mood::Neutral;
        _pi_intensity = 0.7f;
    }
    startSurprise(now);
}

void App::startSurprise(uint32_t now)
{
    _blink.trigger(now);
    _mixer.setMood(face::Mood::Surprised, config::WAKE_SURPRISE_INTENSITY);
    _wake_until_ms = (now + config::WAKE_SURPRISE_MS) | 1u;  // never 0
}

// Listening and thinking show on the face (M4 slice C): attentive (curious) while the Pi
// listens, the thinking face with its small head tilt while it turns speech into text,
// then back to the mood the Pi last set. From listen_state, which the Pi sends anyway;
// the Pi's own mood is never overwritten.
void App::updateListenFace(uint32_t now)
{
    const bool fresh = _session && _listen_at != 0 && now - _listen_at < 15000;
    const proto::ListenActivity act = fresh ? _listen.state : proto::ListenActivity::Idle;
    if (act == _listen_face) {
        return;
    }
    const proto::ListenActivity was = _listen_face;
    _listen_face = act;
    switch (act) {
        case proto::ListenActivity::Listening:
            _idle.interact(now);  // wakes a drowsy face too
            _blink.trigger(now);
            _mixer.setMood(face::Mood::Curious, config::LISTEN_FACE_INTENSITY);
            ESP_LOGI(TAG, "face: listening");
            break;
        case proto::ListenActivity::Thinking:
            _mixer.setMood(face::Mood::Thinking, config::LISTEN_FACE_INTENSITY);
            playGesture(gestures::Gesture::Thinking, config::THINK_GESTURE_INTENSITY, now);
            ESP_LOGI(TAG, "face: thinking");
            break;
        default:
            if (was == proto::ListenActivity::Listening || was == proto::ListenActivity::Thinking) {
                _mixer.setMood(_pi_mood, _pi_intensity);
            }
            break;
    }
}

// The mood sets the face's tempo, not just its pose: how often it blinks,
// whether it may wink, how lively the gaze is.
void App::applyMoodToLife()
{
    float blink = 1.0f, pace = 1.0f;
    bool winks  = false;
    switch (_mixer.mood()) {
        case face::Mood::Excited:   blink = 1.6f; pace = 1.8f; winks = true; break;
        case face::Mood::Happy:     blink = 1.1f; pace = 1.2f; winks = true; break;
        case face::Mood::Curious:   blink = 0.9f; pace = 1.5f; winks = true; break;
        case face::Mood::Thinking:  blink = 0.6f; pace = 0.7f; break;
        case face::Mood::Angry:     blink = 0.6f; pace = 0.8f; break;
        case face::Mood::Surprised: blink = 0.25f; pace = 0.5f; break;  // a held stare
        case face::Mood::Sad:       blink = 0.8f; pace = 0.6f; break;
        case face::Mood::Sleepy:    blink = 1.0f; pace = 0.4f; break;   // slow, heavy blinks (setSleepy)
        case face::Mood::Neutral:
        default:                    break;
    }
    _blink.setSleepy(_mixer.mood() == face::Mood::Sleepy);
    // Talking: fewer blinks in the middle of a phrase (the phrase ends get theirs, onSpeech).
    _blink.setRate(_speech_beh.speaking(millis()) ? blink * gestures::SpeechBehaviour::kTalkingBlinkRate : blink);
    _blink.setWinks(winks);
    _idle_gaze.setPace(pace);
}

// Lip-sync: the Pi sends how far the mouth should be open while the body
// speaks. It opens fast and closes a little slower (as lips do), and closes by
// itself when the messages stop. Open, the mouth gets rounder and the smile
// relaxes, so a happy face still talks.
void App::applySpeech(face::FaceParams& p, uint32_t now)
{
    const float dt     = _mouth_render_ms ? std::min<uint32_t>(now - _mouth_render_ms, 100) / 1000.0f : 0.0f;
    _mouth_render_ms   = now;
    const bool fresh   = now - _mouth_at < config::MOUTH_HOLD_MS;
    const float target = fresh ? _mouth_target : 0.0f;
    const float tau    = target > _mouth ? config::MOUTH_OPEN_S : config::MOUTH_CLOSE_S;
    _mouth += (target - _mouth) * (dt > 0.0f ? std::min(1.0f, dt / tau) : 0.0f);
    if (_mouth < 0.01f) return;
    p.mouth_open  = std::max(p.mouth_open, _mouth * config::MOUTH_MAX_OPEN);
    p.mouth_width = p.mouth_width * (1.0f - 0.25f * _mouth);
    p.mouth_smile = p.mouth_smile * (1.0f - 0.5f * _mouth);
}

void App::renderFace(uint32_t now, bool force)
{
    // Eyes: a gesture's keyframes (e.g. rolled up), else the steered gaze,
    // else idle glances.
    const Keyframe* frame = _motion.gestureFrame();
    const bool steered    = _eyes_steered;  // `look`, or a person being followed (updateGaze)
    // Steered or idle, the eyes stay alive: idle glances, or (steered) micro-saccades
    // and now and then a brief look away from the person.
    const bool rest = sleepy() && !_motion.gestureActive();  // sleepy: the eyes rest ahead, no glances
    if (!rest) _idle_gaze.update(now, !steered);
    if (rest) {
        _mixer.setGaze(0.0f, 0.0f);
    } else if (_motion.gestureActive()) {
        _mixer.setGaze(frame ? frame->eyes_x : 0.0f, frame ? frame->eyes_y : 0.0f);
    } else {
        _mixer.setGaze(steered ? _eye_x + _idle_gaze.x() : _idle_gaze.x(),
                       steered ? _eye_y + _idle_gaze.y() : _idle_gaze.y());
    }
    updateIdle(now);
    updateListenFace(now);
    _mixer.update(now);
    applyMoodToLife();
    _blink.update(now);
    (void)force;  // the screen task knows when it comes back from the status screen
    face::FaceParams p = _mixer.params();
    applySpeech(p, now);
    p.left.closure     = std::max(_blink.left(), _idle.sleepClosure());   // asleep: the lids breathe
    p.right.closure    = std::max(_blink.right(), _idle.sleepClosure());
    // The body's speaker is muted: a crossed-out speaker in the top right corner (listen_state, 2026-12-04).
    const bool fresh = _session && _listen_at != 0 && now - _listen_at < 15000;
    uint8_t marks    = 0;
    if (fresh && _listen.muted == 1) marks |= FaceEngine::kMarkMuted;
    if (_privacy == 1) marks |= FaceEngine::kMarkPrivacy;  // privacy on (the body's switch, 2026-12-06)
    if (_camera.isOpen()) marks |= FaceEngine::kMarkCamera;  // the head camera is open
    _screen.showFace(p, 0.0f, marks);
}

void App::renderStatus()
{
    const BridgeStatus bs  = _bridge.status();
    const RadarSnapshot& s = _radar.snapshot();

    StatusModel m;
    m.firmware       = config::FIRMWARE_VERSION;
    m.device_id      = _device_id;
    m.wifi           = bs.wifi_connected;
    m.ip             = bs.ip;
    m.rssi           = bs.rssi;
    m.ws             = bs.ws_connected;
    m.session        = _session;
    m.rtt_ms         = _rtt_ms;
    m.radar_status   = ld2450::toString(s.status);
    m.radar_hz       = s.frame_rate_hz;
    m.radar_valid    = s.stats.valid_frames;
    m.radar_invalid  = s.stats.invalid_frames;
    m.radar_bytes    = s.stats.bytes_received;
    m.radar_resyncs  = s.stats.resync_count;
    m.target_count   = s.count;
    m.active         = static_cast<int8_t>(s.active);
    m.radar_x_sign   = 1;  // the targets below are already in body coordinates
    for (int i = 0; i < 3; ++i) {
        int16_t bx = 0, by = 0;
        _radar_cal.apply(s.frame.targets[i].x_mm, s.frame.targets[i].y_mm, bx, by);
        m.targets[i] = {s.frame.targets[i].valid, bx, by};
    }
    m.owner          = toString(_motion.owner());
    m.head_yaw       = _motion.commanded().yaw_deg;
    m.head_pitch     = _motion.commanded().pitch_deg;
    m.head_commanded = _motion.hasCommanded();
    m.torque         = _motion.torqueEnabled();
    m.selftest       = _motion.selfTestActive();
    m.pairing_code   = _trust.pairing() ? _trust.code() : "";
    m.ota            = bs.ota_active;
    m.ota_progress   = bs.ota_progress;
    _screen.showStatus(m, bs.ip);
}
