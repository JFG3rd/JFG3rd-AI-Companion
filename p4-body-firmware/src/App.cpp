#include "App.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iterator>

#include "BodyFonts.h"
#include "Config.h"
#include "Credentials.h"
#include "log_ring.h"
#include "bsp/esp32_p4_function_ev_board.h"
#include "display_init.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "net_mgr.h"
#include "nvs_flash.h"
#include "panel_button.h"
#include "web_server.h"

static const char* TAG = "app";

namespace {

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

const char* const kCaps[] = {"display_1024x600", "touch_gt911", "keycaps_2", "gestures"};

// body::Mood and body::Region mirror the protocol enums (also checked by the native tests).
static_assert(static_cast<int>(body::Mood::Angry) == static_cast<int>(proto::Emotion::Angry), "mood order");
static_assert(static_cast<int>(Figure::Modern) == static_cast<int>(proto::Figure::Modern), "figures");
static_assert(static_cast<int>(Outfit::Dress) == static_cast<int>(proto::Outfit::Dress), "outfits");
static_assert(static_cast<int>(Shirt::TShirt) == static_cast<int>(proto::Shirt::TShirt), "shirts");
static_assert(body::kMaxPromptButtons == static_cast<int>(proto::kCardMaxActions), "prompt buttons");
static_assert(static_cast<int>(body::Region::None) == static_cast<int>(proto::TouchRegion::None), "region order");

const char* moodName(body::Mood m) { return proto::toString(static_cast<proto::Emotion>(m)); }

void formatIp(uint32_t ip, char* out, size_t cap)
{
    std::snprintf(out, cap, "%u.%u.%u.%u", static_cast<unsigned>((ip >> 24) & 0xFF),
                  static_cast<unsigned>((ip >> 16) & 0xFF), static_cast<unsigned>((ip >> 8) & 0xFF),
                  static_cast<unsigned>(ip & 0xFF));
}

// "a.b.c.d" -> host order; false for anything else.
bool parseIp(const char* text, uint32_t* out)
{
    unsigned a, b, c, d;
    char extra;
    if (!text || std::sscanf(text, "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) != 4 || a > 255 || b > 255 ||
        c > 255 || d > 255) {
        return false;
    }
    *out = (a << 24) | (b << 16) | (c << 8) | d;
    return true;
}

// Fixed addresses per Wi-Fi network from secrets.h (WIFI_STATIC_IPS); the null entry ends the list.
struct StaticIp {
    const char* ssid;
    const char* ip;
    const char* gateway;
    const char* netmask;
    const char* dns;
};
constexpr StaticIp kStaticIps[] = {WIFI_STATIC_IPS{nullptr, nullptr, nullptr, nullptr, nullptr}};

// Hands them to net_mgr before it joins; an invalid entry is skipped with a warning (DHCP stays).
void presetStaticIps()
{
    for (const StaticIp& s : kStaticIps) {
        if (!s.ssid) {
            break;
        }
        net_ip_cfg_t cfg = {};
        cfg.use_static = s.ip && s.ip[0];
        if (cfg.use_static &&
            (!parseIp(s.ip, &cfg.ip) || !parseIp(s.gateway, &cfg.gateway) || !parseIp(s.netmask, &cfg.netmask) ||
             (s.dns && s.dns[0] && !parseIp(s.dns, &cfg.dns)))) {
            ESP_LOGW(TAG, "secrets.h: invalid address for '%s', skipped", s.ssid);
            continue;
        }
        if (net_mgr_preset_network_ip(s.ssid, &cfg) != ESP_OK) {
            ESP_LOGW(TAG, "secrets.h: addressing for '%s' rejected", s.ssid);
        }
    }
}

}  // namespace

App& App::instance()
{
    static App app;
    return app;
}

// ================================================================= boot

void App::begin()
{
    log_ring_init(config::LOG_RING_BYTES);  // the log on the device console (/api/log), without USB
    ESP_LOGI(TAG, "=== StackChan body display %s starting ===", config::FIRMWARE_VERSION);

    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_BASE);
    std::snprintf(_device_id, sizeof(_device_id), "%s-%02x%02x%02x", config::DEVICE_ID_PREFIX, mac[3], mac[4],
                  mac[5]);
    std::snprintf(_board_name, sizeof(_board_name), "StackChan Body %02X%02X", mac[4], mac[5]);

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS partition needs erase, erasing...");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    _input = xQueueCreate(16, sizeof(InputEvent));
    _render_rate.setHz(config::RENDER_RATE_HZ);
    _status_rate.setHz(config::STATUS_RATE_HZ);
    _net_rate.setHz(config::NET_POLL_RATE_HZ);
    _body_state_rate.setHz(config::BODY_STATE_RATE_HZ);
    _snapshot_rate.setHz(config::WEB_SNAPSHOT_RATE_HZ);
    _touch_rate.setHz(config::TOUCH_MAX_RATE_HZ);
    _plot_rate.setHz(config::RADAR_PLOT_RATE_HZ);

    initSettings();
    initDisplay();  // non-fatal: the body still talks to the Pi without a screen
    initKeys();     // non-fatal: no keycaps fitted is fine
    _radar.begin(); // non-fatal: no radar wired here is fine (it may be on the head)
    initNetwork();  // non-fatal: the body animates without a network

    // A new image from an OTA upload is on probation until it reaches Wi-Fi
    // (pollNetwork); otherwise the bootloader goes back to the previous one.
    esp_ota_img_states_t ota_state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &ota_state) == ESP_OK &&
        ota_state == ESP_OTA_IMG_PENDING_VERIFY) {
        _ota_probation = true;
        ESP_LOGW(TAG, "new firmware on probation: it must reach Wi-Fi within %lu s",
                 static_cast<unsigned long>(config::OTA_PROBATION_MS / 1000));
    }

    xTaskCreatePinnedToCore(taskEntry, "app", config::APP_TASK_STACK, this, config::APP_TASK_PRIORITY, nullptr,
                            config::APP_TASK_CORE);
    ESP_LOGI(TAG, "=== running as %s ===", _device_id);
}

namespace {
// Why the board started, as reported to the Pi (body_state) and the console.
const char* resetReasonName(esp_reset_reason_t r)
{
    switch (r) {
        case ESP_RST_POWERON:   return "power_on";
        case ESP_RST_SW:        return "software";      // esp_restart(): Talk key, settings, Wi-Fi setup
        case ESP_RST_PANIC:     return "panic";         // a crash (exception, abort, assert)
        case ESP_RST_INT_WDT:   return "int_wdt";
        case ESP_RST_TASK_WDT:  return "task_wdt";
        case ESP_RST_WDT:       return "wdt";
        case ESP_RST_BROWNOUT:  return "brownout";      // the supply dipped
        case ESP_RST_USB:       return "usb";           // opening the USB serial port, or a flash
        case ESP_RST_EXT:       return "reset_button";
        case ESP_RST_DEEPSLEEP: return "deep_sleep";
        default:                return "other";
    }
}

// Survives a software reset (not power-on): consecutive crashes early in boot.
RTC_NOINIT_ATTR uint32_t s_boot_guard_magic;
RTC_NOINIT_ATTR uint32_t s_early_crashes;
constexpr uint32_t kBootGuardMagic = 0xB0D1E5AFu;
}  // namespace

void App::initSettings()
{
    body_settings_t defaults = {};
    std::snprintf(defaults.pi_host, sizeof(defaults.pi_host), "%s", PI_HOST);
    defaults.pi_port     = PI_PORT;
    defaults.rotation    = config::DEFAULT_ROTATION;
    defaults.brightness  = config::DEFAULT_BRIGHTNESS;
    defaults.show_status = config::DEFAULT_SHOW_STATUS;
    settings_mgr_load(&_settings, &defaults);
    _privacy = settings_mgr_load_privacy();
    uint8_t muted = 0;
    if (settings_mgr_load_blob("mute", &muted, sizeof(muted))) {
        _muted = muted != 0;
    }
    uint32_t skin = 0;
    if (settings_mgr_load_skin(&skin)) {
        _skin = skin;  // applied when the UI is built
    }
    BodyLook look;
    // Saved before the figure scale existed: the same layout without scale_pct (it keeps 95 %).
    if (settings_mgr_load_blob("look", &look, sizeof(look)) ||
        settings_mgr_load_blob("look", &look, offsetof(BodyLook, scale_pct))) {
        // Saved before the shirt existed, the shirt's byte was padding: anything unknown is the plain one.
        if (static_cast<uint8_t>(look.shirt) > static_cast<uint8_t>(Shirt::TShirt)) look.shirt = Shirt::Plain;
        _look = look;
    }
    uint8_t heart = 1;
    if (settings_mgr_load_blob("heart", &heart, sizeof(heart))) {
        _heart_on = heart != 0;
    }
    uint32_t bg = 0;
    if (settings_mgr_load_blob("bg", &bg, sizeof(bg))) {
        _background = bg;
    }
    uint8_t layout = 0;
    if (settings_mgr_load_blob("status_view", &layout, sizeof(layout)) && layout < proto::kStatusLayouts) {
        _status_layout = layout;
    }
    if (settings_mgr_load_blob("tz", _tz, sizeof(_tz))) {
        _tz[sizeof(_tz) - 1] = '\0';
        net_mgr_apply_timezone(_tz);
    }
    uint8_t shift = 0;
    if (settings_mgr_load_blob("shift", &shift, sizeof(shift)) && shift <= proto::kBodyShiftMaxMm) {
        _shift_mm = shift;
    }
    uint8_t shape[proto::kBodyShapeCount];
    if (settings_mgr_load_blob("shape", shape, sizeof(shape))) {
        for (int i = 0; i < proto::kBodyShapeCount; ++i) {  // each checked: a bad value keeps the standard 100 %
            const proto::BodyShapeField& f = proto::kBodyShapeFields[i];
            if (shape[i] >= f.min_pct && shape[i] <= f.max_pct) _shape[i] = shape[i];
        }
    }
    if (_privacy) {
        ESP_LOGI(TAG, "privacy is ON (restored)");
    }
}

void App::initDisplay()
{
    _rotation = _settings.rotation;

    // Boot-loop guard: a rotation that crashes the board at boot (as portrait
    // did before its buffers moved to PSRAM) would otherwise leave no way back.
    const esp_reset_reason_t why = esp_reset_reason();
    _reset_reason = resetReasonName(why);
    ESP_LOGW(TAG, "started after: %s (reset reason %d)", _reset_reason, static_cast<int>(why));
    const bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT ||
                         why == ESP_RST_WDT;
    if (s_boot_guard_magic != kBootGuardMagic || !crashed) {
        s_boot_guard_magic = kBootGuardMagic;
        s_early_crashes    = 0;
    }
    if (crashed && ++s_early_crashes >= 2 && _rotation != 0) {
        ESP_LOGE(TAG, "%lu crashes in a row early in boot: using rotation 0 this time (saved setting %u kept)",
                 static_cast<unsigned long>(s_early_crashes), _rotation);
        _rotation = 0;
    }
    if (display_hw_init(&_disp, _rotation) != ESP_OK || !_disp) {
        ESP_LOGE(TAG, "display init failed; running without a screen");
        return;
    }
    _display_ok = true;
    bsp_display_brightness_set(_settings.brightness);

    lvgl_port_lock(0);
    body_fonts_init();  // the add-on letters (umlauts) get the built-in fonts' line spacing
    buildUi();
    const int32_t w = lv_display_get_horizontal_resolution(_disp);
    const int32_t h = lv_display_get_vertical_resolution(_disp);
    _menu.create(lv_layer_top(), w, h, config::MENU_RADAR_RANGE_MM);
    _ota_view.create(lv_layer_top(), w, h);  // created last: drawn above the menu
    lvgl_port_unlock();
}

void App::buildUi()
{
    const int32_t w = lv_display_get_horizontal_resolution(_disp);
    const int32_t h = lv_display_get_vertical_resolution(_disp);
    const body::BodyShape shape{_shape[proto::kTorsoLength] / 100.0f, _shape[proto::kTorsoWidth] / 100.0f,
                                _shape[proto::kLegLength] / 100.0f, _shape[proto::kLegWidth] / 100.0f};
    _layout = body::makeLayout(w, h, static_cast<float>(_look.scale_pct) / 100.0f, body::shiftPx(_shift_mm), shape);
    _camera.setPreviewSize(_layout.card.w, _layout.card.h);  // the photo goes in the card beside the body
    ESP_LOGI(TAG, "layout %ldx%ld (%s)", static_cast<long>(w), static_cast<long>(h),
             _layout.portrait ? "portrait" : "landscape");

    // Also called again to rebuild the figure after a look change.
    lv_obj_t* screen = lv_screen_active();
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(_background), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(screen, false);  // swipes are gestures, not scrolls

    _body_view.setHeartShown(_heart_on);  // before create: the heart is made hidden or not
    _body_view.create(screen, _layout, _look, _skin, _shape[proto::kHipWidth] / 100.0f);
    _card_view.create(screen);
    // A radar card: the live plot on the left (top in portrait), the card beside it.
    const body::Rect& full = _layout.card_full;
    constexpr int32_t gap  = 12;
    if (_layout.portrait) {
        _radar_plot_rect = {full.x, full.y, full.w, full.h / 2 - gap / 2};
        _radar_card_rect = {full.x, full.y + full.h / 2 + gap / 2, full.w, full.h / 2 - gap / 2};
    } else {
        _radar_plot_rect = {full.x, full.y, full.w / 2 - gap / 2, full.h};
        _radar_card_rect = {full.x + full.w / 2 + gap / 2, full.y, full.w / 2 - gap / 2, full.h};
    }
    _card_plot.create(screen, _radar_plot_rect.x, _radar_plot_rect.y, _radar_plot_rect.w, _radar_plot_rect.h,
                      config::CAL_RADAR_RANGE_MM);
    _card_plot.setHidden(true);
    _marks_dirty = true;  // a rebuilt plot gets its marks back
    _overlay.create(screen, _layout);
    _captions.create(screen, _layout);
    _caption_visible = false;
    _caption_dirty   = true;  // a caption that was up before the rebuild comes back
    _body_view.update(_model.pose());
    _card_dirty = true;  // show a card that was up before the rebuild

    if (_ui_events_added) {
        return;  // the screen and the display keep their event callbacks
    }
    _ui_events_added = true;
    // All touches land on the screen (the body parts are not clickable) and
    // are hit-tested against the layout.
    lv_obj_add_event_cb(screen, onScreenEvent, LV_EVENT_SHORT_CLICKED, this);
    lv_obj_add_event_cb(screen, onScreenEvent, LV_EVENT_LONG_PRESSED, this);
    lv_obj_add_event_cb(screen, onScreenEvent, LV_EVENT_GESTURE, this);
    lv_display_add_event_cb(_disp, onRefrStart, LV_EVENT_REFR_START, this);
    lv_display_add_event_cb(_disp, onRenderStart, LV_EVENT_RENDER_START, this);
    lv_display_add_event_cb(_disp, onRefrReady, LV_EVENT_REFR_READY, this);
}

void App::initKeys()
{
    if (panel_button_init() != ESP_OK) {
        ESP_LOGW(TAG, "no keycaps");
        return;
    }
    // Key 0's long press (restart) is built into panel_button.
    panel_button_set_click_cb(PANEL_KEY_TALK, onTalkClick, this);
    panel_button_set_click_cb(PANEL_KEY_PRIVACY, onPrivacyClick, this);
    panel_button_set_long_cb(PANEL_KEY_PRIVACY, onPrivacyLong, this);
    // A quick self-test, so a dead LED is obvious at every boot: red, green, blue.
    const uint8_t test[3][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
    for (const auto& c : test) {
        panel_button_set_rgb(PANEL_KEY_TALK, c[0], c[1], c[2]);
        panel_button_set_rgb(PANEL_KEY_PRIVACY, c[0], c[1], c[2]);
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    ESP_LOGI(TAG, "keycap LED self-test done (red, green, blue)");
    updateLeds();
}

void App::initNetwork()
{
    // M1.4: before the links (they take its credentials). Small NVS blobs through settings_mgr.
    const BlobStore store = {
        [](const char* name, void* buf, size_t len) { return settings_mgr_load_blob(name, buf, len); },
        [](const char* name, const void* buf, size_t len) { return settings_mgr_save_blob(name, buf, len) == ESP_OK; },
    };
    _trust.begin(_device_id, store);
    _link.begin();
    _link.setTarget(_settings.pi_host, _settings.pi_port);
    uint8_t volume = 70;
    settings_mgr_load_blob("vol", &volume, sizeof(volume));  // the speaker volume the Pi set last
    uint8_t volume_max = audio::kVolumeMaxDefault;           // the codec's top (2026-12-07)
    settings_mgr_load_blob("vol_max", &volume_max, sizeof(volume_max));
    _audio_ok = _audio.begin(_device_id, volume, volume_max);
    if (_audio_ok) {
        _audio.setTarget(_settings.pi_host, _settings.pi_port);
        _audio.setPrivacy(_privacy);
        _audio.setMuted(_muted);
    }

    _camera.setPrivacy(_privacy);
    if (!_camera.begin()) ESP_LOGW(TAG, "camera task did not start");

    presetStaticIps();
    _net_ok = net_mgr_init() == ESP_OK;
    if (!_net_ok) {
        ESP_LOGW(TAG, "Wi-Fi unavailable; continuing without network");
        return;
    }
    const web_callbacks_t cb = {webStatus,     webGetSettings, webSettingsChanged, OTA_PASSWORD, webOtaProgress,
                                webCameraTake, webCameraDone,  webLiveBegin,       webLiveEnd,   webLiveFrame,
                                webCameraSize, webForgetPi,    webScreenGrab};
    web_server_auth_init(OTA_PASSWORD);
    {
        size_t cert_len = 0, key_len = 0;
        const uint8_t* cert = _trust.serverCert(cert_len);
        const uint8_t* key  = _trust.key(key_len);
        if (cert && key) web_server_set_tls(cert, cert_len, key, key_len);
    }
    web_server_start(&cb);
    {
        // The camera key the Pi gave us earlier (none yet: the camera answers 401 until it does).
        char key[proto::kCameraKeyLen + 1] = "";
        if (settings_mgr_load_blob("camkey", key, sizeof(key)) && std::strlen(key) == proto::kCameraKeyLen) {
            web_server_set_camera_key(key);
        }
        ESP_LOGI(TAG, "camera key: %s", web_server_camera_locked() ? "set" : "none yet (camera locked)");
    }
    {
        // The login settings the Pi gave us earlier (else only the OTA password logs in).
        static proto::AuthConfig auth;
        if (settings_mgr_load_blob("auth", &auth, sizeof(auth)) &&
            web_server_set_auth(auth.gen, auth.key, auth.salt, auth.rounds, auth.hash)) {
            web_server_set_peers(auth.peer_panel, auth.peer_head, auth.peer_body);
        }
        std::memset(&auth, 0, sizeof(auth));
        ESP_LOGI(TAG, "login: %s", web_server_auth_shared() ? "the Pi's (one login for all three pages)"
                                                              : "the OTA password only (not paired yet)");
    }
    _fetcher.start();  // image cards from the Pi
    applyTrust();
    // Other devices on the network probe the console (e.g. ONVIF camera scans, POST
    // /onvif/device_service every few seconds): each refusal logged two warnings.
    esp_log_level_set("httpd_uri", ESP_LOG_ERROR);
    esp_log_level_set("httpd_txrx", ESP_LOG_ERROR);
    ESP_LOGI(TAG, "device console: http://%s.local/", net_mgr_get_mdns_host());
}

// ================================================================= app task

void App::taskEntry(void* arg)
{
    auto* self = static_cast<App*>(arg);
    for (;;) {
        self->tick(nowMs());
        vTaskDelay(pdMS_TO_TICKS(config::APP_TICK_MS));
    }
}

void App::tick(uint32_t now)
{
    applyPendingSettings();
    pollOta(now);
    if (_net_rate.due(now)) {
        pollNetwork(now);
    }
    pollLink(now);
    updateLeds();
    pollKeyLevels();
    pollInput(now);
    savePending(now);
    if (_menu_open && now - _menu_used_ms >= config::MENU_IDLE_CLOSE_MS) {
        _menu_open = false;
        ESP_LOGI(TAG, "menu closed (untouched for %lu s)",
                 static_cast<unsigned long>(config::MENU_IDLE_CLOSE_MS / 1000));
    }

    if (_card.expire(now)) {
        ESP_LOGI(TAG, "card expired");
        _card_dirty = true;
    }
    if (_wake_until_ms != 0 && static_cast<int32_t>(now - _wake_until_ms) >= 0) {
        _wake_until_ms = 0;
        if (_model.mood() == body::Mood::Surprised) _model.setMood(body::Mood::Neutral, 0.7f);  // unless the Pi set one
    }
    _model.update(now);
    if (_render_rate.due(now)) {
        render(now);
    }

    if (_session && _body_state_rate.due(now)) {
        sendBodyState(now);
    }
    if (_session && now - _last_ping_ms >= config::LINK_PING_INTERVAL_MS) {
        _last_ping_ms = now;
        sendLinkPing(now);
    }

    if (now - _fps_window_ms >= 1000) {
        const uint32_t frames = _frames.exchange(0);
        const uint32_t sum_us = _frame_us_sum.exchange(0);
        const uint32_t max_us = _frame_us_max.exchange(0);
        _fps           = static_cast<float>(frames) * 1000.0f / static_cast<float>(now - _fps_window_ms);
        _frame_ms_avg  = frames ? static_cast<float>(sum_us) / 1000.0f / static_cast<float>(frames) : 0.0f;
        _frame_ms_max  = static_cast<float>(max_us) / 1000.0f;
        _fps_window_ms = now;
        if (now - _perf_log_ms >= 5000) {
            _perf_log_ms = now;
            ESP_LOGI(TAG, "render: %.1f frames/s, %.1f ms avg, %.1f ms max per frame", static_cast<double>(_fps),
                     static_cast<double>(_frame_ms_avg), static_cast<double>(_frame_ms_max));
        }
    }
    if (_snapshot_rate.due(now)) {
        updateSnapshot(now);
    }
    if (s_early_crashes != 0 && now > 30000) {
        s_early_crashes = 0;  // 30 s up: this boot counts as a good one
    }
}

void App::applyPendingSettings()
{
    body_settings_t s;
    {
        std::lock_guard<std::mutex> lock(_settings_mutex);
        if (!_pending_valid) {
            return;
        }
        _pending_valid = false;
        s         = _pending;
        _settings = s;  // saved values; the rotation itself only changes at the next boot
    }
    if (_display_ok) {
        bsp_display_brightness_set(s.brightness);
    }
    _link.setTarget(s.pi_host, s.pi_port);
    _audio.setTarget(s.pi_host, s.pi_port);
    ESP_LOGI(TAG, "settings applied: pi=%s:%u brightness=%u%% status=%d", s.pi_host[0] ? s.pi_host : "(unset)",
             s.pi_port, s.brightness, s.show_status);
}

body::LinkState App::linkState() const
{
    if (!_net_ok) {
        return body::LinkState::Offline;
    }
    switch (net_mgr_get_link_state(nullptr, 0)) {
        case NET_LINK_AP_UP:  return body::LinkState::SetupAp;
        case NET_LINK_STA_UP: return _session ? body::LinkState::PiConnected : body::LinkState::WifiUp;
        case NET_LINK_JOINING:
        case NET_LINK_OFF:
        default:              return body::LinkState::Joining;
    }
}

void App::pollNetwork(uint32_t now_ms)
{
    _link_state = linkState();
    if (_ota_probation) {
        if (_link_state == body::LinkState::WifiUp || _link_state == body::LinkState::PiConnected) {
            esp_ota_mark_app_valid_cancel_rollback();
            _ota_probation = false;
            ESP_LOGW(TAG, "new firmware reached Wi-Fi: kept");
        } else if (now_ms > config::OTA_PROBATION_MS) {
            ESP_LOGE(TAG, "new firmware found no Wi-Fi: going back to the previous one");
            esp_ota_mark_app_invalid_rollback_and_reboot();
        }
    }
    _link.setNetworkUp(_link_state == body::LinkState::WifiUp || _link_state == body::LinkState::PiConnected);
    _audio.setNetworkUp(_link_state == body::LinkState::WifiUp || _link_state == body::LinkState::PiConnected);
    const uint8_t vol = _audio.takeVolumeChange();
    if (vol != 0xFF) settings_mgr_save_blob("vol", &vol, sizeof(vol));  // from the network task: saved here
    const uint8_t vol_max = _audio.takeVolumeMaxChange();
    if (vol_max != 0xFF) settings_mgr_save_blob("vol_max", &vol_max, sizeof(vol_max));
    const uint32_t mute_requests = _audio.muteRequests();  // the panel's mute switch
    if (mute_requests != _mute_requests_seen) {
        _mute_requests_seen = mute_requests;
        const bool want     = _audio.muteRequested();
        if (want != _muted) {
            _muted = want;
            _audio.setMuted(_muted);
            const uint8_t v = _muted ? 1 : 0;
            settings_mgr_save_blob("mute", &v, sizeof(v));
            ESP_LOGI(TAG, "speaker %s (from the Pi)", _muted ? "muted" : "on");
        }
    }
    if (_net_ok) {
        net_mgr_get_status(_net_line, sizeof(_net_line));
    }
    updateLeds();
}

void App::updateLeds()
{
    const bool changed = !_leds_valid || _led_state != _link_state || _led_privacy != _privacy;
    const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    if (!changed && now - _led_written_ms < config::KEY_LED_REFRESH_MS) {
        return;  // on change, and every few seconds in case a write was lost
    }
    _led_written_ms = now;
    _leds_valid  = true;
    _led_state   = _link_state;
    _led_privacy = _privacy;
    const body::LedColors c = body::ledColors(_link_state, _privacy);
    panel_button_set_rgb(PANEL_KEY_TALK, c.talk.r, c.talk.g, c.talk.b);
    panel_button_set_rgb(PANEL_KEY_PRIVACY, c.privacy.r, c.privacy.g, c.privacy.b);
    if (!changed) {
        return;
    }
    ESP_LOGI(TAG, "keycap LEDs: talk %u,%u,%u  privacy %u,%u,%u (link %d, privacy %d)", c.talk.r, c.talk.g, c.talk.b,
             c.privacy.r, c.privacy.g, c.privacy.b, static_cast<int>(_link_state), _privacy);
}

void App::pollKeyLevels()
{
    for (unsigned key = 0; key < 2; key++) {
        const int level = panel_button_raw_level(key);
        if (level != _key_level[key]) {
            ESP_LOGI(TAG, "key %s switch: %s", key == PANEL_KEY_TALK ? "talk" : "privacy",
                     level < 0 ? "absent" : (level ? "pressed" : "released"));
            _key_level[key] = level;
        }
    }
}

void App::applyTrust()
{
    _link.setCredentials(_trust.creds());
    if (_audio_ok) _audio.setCredentials(_trust.creds());
    _fetcher.setCredentials(_trust.creds());
}

void App::showPairing(uint32_t now)
{
    std::snprintf(_caption.text, sizeof(_caption.text),
                  "Pairing with the Pi: code %s. Accept it on Companion Control (Settings).", _trust.code());
    _caption.you   = false;
    _caption.comic = false;
    _caption_until = (now ? now : 1) + 15u * 60u * 1000u;
    _caption_dirty = true;
}

void App::pollLink(uint32_t now)
{
    if (_forget_pi.exchange(false)) {
        _trust.forget();
        applyTrust();
        size_t cert_len = 0, key_len = 0;
        const uint8_t* cert = _trust.serverCert(cert_len);
        const uint8_t* key  = _trust.key(key_len);
        if (cert && key) web_server_set_tls(cert, cert_len, key, key_len);
    }
    if (_link.takeDisconnectedEvent()) {
        _session = false;
        _rtt_ms  = -1;
        ESP_LOGI(TAG, "Pi link down");
    }
    if (_link.takeConnectedEvent()) {
        _session = false;
        sendHello(now);
    }
    for (int i = 0; i < config::MAX_INBOUND_PER_TICK; ++i) {
        size_t len = 0;
        if (!_link.receive(_rx, sizeof(_rx), len)) {
            break;
        }
        proto::Inbound in;
        const proto::ParseResult r = proto::parse(_rx, len, in);
        if (r != proto::ParseResult::Ok) {
            ESP_LOGW(TAG, "dropping inbound message (%s)", r == proto::ParseResult::Malformed ? "malformed" : "no type");
            continue;
        }
        handleInbound(in, len, now);
    }
}

void App::handleInbound(const proto::Inbound& in, size_t len, uint32_t now)
{
    using proto::InType;
    switch (in.type) {
        case InType::HelloAck:
            _session = in.accepted;
            if (in.accepted) {
                ESP_LOGI(TAG, "session established (protocol v%d)", in.proto);
                sendBodyState(now);
                updateLeds();
            } else if (in.pairing) {  // M1.4: wait for Accept on the panel; show the code meanwhile
                static auto* ca = static_cast<uint8_t*>(heap_caps_malloc(proto::kDerMax, MALLOC_CAP_SPIRAM));
                size_t ca_len = 0;
                if (ca && proto::parsePairingCa(_rx, len, ca, proto::kDerMax, ca_len) && _trust.startPairing(ca, ca_len)) {
                    showPairing(now);
                } else {
                    ESP_LOGE(TAG, "pairing: the Pi's CA is unusable");
                }
            } else {
                ESP_LOGE(TAG, "Pi rejected hello (protocol or role mismatch, not paired?)");
            }
            break;

        case InType::Ping:
            transmit(proto::encodePong(_tx, sizeof(_tx), in.request_id, in.t_ms, ++_seq, now));
            break;

        case InType::Pong:
            if (in.echo_t_ms != 0) {
                _rtt_ms = static_cast<int32_t>(now - in.echo_t_ms);
            }
            break;

        case InType::Emotion:
            if (!in.valid) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            _model.setMood(static_cast<body::Mood>(in.emotion), in.intensity);
            ESP_LOGI(TAG, "emotion %s %.2f", proto::toString(in.emotion), static_cast<double>(in.intensity));
            // Really angry: the body's part of the tantrum. The head gets the
            // same emotion and plays its part at the same moment.
            if (in.emotion == proto::Emotion::Angry && in.intensity >= config::ANGRY_TANTRUM_INTENSITY) {
                _model.huff(now, in.intensity);
            }
            sendAck(in, true, nullptr, now);
            break;

        case InType::FaceStyle: {
            // The head draws the face; the body only follows the skin colour.
            proto::FaceStyleUpdate u;
            if (!proto::parseFaceStyle(_rx, len, u)) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            if (u.has_face || u.reset) {
                _skin       = u.has_face ? u.face : BodyView::kRobotSkin;
                _skin_dirty = true;
                settings_mgr_save_skin(u.has_face, u.face);
                ESP_LOGI(TAG, "skin #%06lx", static_cast<unsigned long>(_skin));
            }
            // The face's background continues behind the body.
            if (u.has_background || u.reset) {
                _background       = u.has_background ? u.background : kDefaultBackground;
                _background_dirty = true;
                settings_mgr_save_blob("bg", &_background, u.has_background ? sizeof(_background) : 0);
                ESP_LOGI(TAG, "background #%06lx", static_cast<unsigned long>(_background));
            }
            sendAck(in, true, nullptr, now);
            break;
        }
        case InType::BodyStyle: {
            proto::BodyStyleUpdate u;
            if (!proto::parseBodyStyle(_rx, len, u)) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            BodyLook look = u.reset ? BodyLook{} : _look;
            if (u.has_figure) look.figure = static_cast<Figure>(u.figure);
            if (u.has_outfit) look.outfit = static_cast<Outfit>(u.outfit);
            if (u.has_shirt) look.shirt = static_cast<Shirt>(u.shirt);
            if (u.has_heart && u.heart != _heart_on) {
                // The heart on the chest shown or not: the body's own setting, kept through look resets.
                _heart_on        = u.heart;
                const uint8_t on = _heart_on ? 1 : 0;
                settings_mgr_save_blob("heart", &on, sizeof(on));
                // Applied with the rebuild below (_look_dirty).
                ESP_LOGI(TAG, "heart %s", _heart_on ? "shown" : "hidden");
            }
            if (u.has_top) look.top = u.top;
            if (u.has_bottom) look.bottom = u.bottom;
            if (u.has_scale) look.scale_pct = u.scale_pct;
            if (u.has_shift && u.shift_mm != _shift_mm) {
                // Where the body sits (landscape): the body's own setting, kept through look resets.
                _shift_mm = u.shift_mm;
                settings_mgr_save_blob("shift", &_shift_mm, sizeof(_shift_mm));
                ESP_LOGI(TAG, "body %u mm left of the arm-fit place", static_cast<unsigned>(_shift_mm));
            }
            bool shaped = false;
            for (int i = 0; i < proto::kBodyShapeCount; ++i) {
                if (!u.has_shape[i] || u.shape[i] == _shape[i]) continue;
                _shape[i] = u.shape[i];
                shaped    = true;
                ESP_LOGI(TAG, "body %s %u %%", proto::kBodyShapeFields[i].name, static_cast<unsigned>(_shape[i]));
            }
            if (shaped) settings_mgr_save_blob("shape", _shape, sizeof(_shape));  // the body's own, kept through resets
            _look       = look;
            _look_dirty = true;
            settings_mgr_save_blob("look", &_look, sizeof(_look));
            ESP_LOGI(TAG, "look: figure %d outfit %d shirt %d top #%06lx bottom #%06lx", static_cast<int>(look.figure),
                     static_cast<int>(look.outfit), static_cast<int>(look.shirt), static_cast<unsigned long>(look.top),
                     static_cast<unsigned long>(look.bottom));
            sendAck(in, true, nullptr, now);
            break;
        }
        case InType::Gesture:
            if (!in.valid) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            ESP_LOGI(TAG, "gesture %s %.2f", proto::toString(in.gesture), static_cast<double>(in.intensity));
            switch (in.gesture) {  // the body's part of each (2026-12-11)
                case proto::Gesture::Tantrum: _model.huff(now, in.intensity); break;
                case proto::Gesture::Nod:     _model.gesture(body::Gesture::Nod, in.intensity); break;
                case proto::Gesture::Shake:   _model.gesture(body::Gesture::Shake, in.intensity); break;
                case proto::Gesture::Tilt:    _model.gesture(body::Gesture::Tilt, in.intensity); break;
                case proto::Gesture::Recoil:  _model.gesture(body::Gesture::Recoil, in.intensity); break;
                case proto::Gesture::LeanIn:  _model.gesture(body::Gesture::LeanIn, in.intensity); break;
                case proto::Gesture::Thinking:   // the body keeps its thinking pose
                case proto::Gesture::LookAway:   // the head's alone
                    break;
            }
            sendAck(in, true, nullptr, now);
            break;

        case InType::Speech:  // the robot speaks: talking hands at the start of a phrase; no ack (as the head)
            if (in.valid && in.speech != proto::SpeechState::Stop) {
                _model.speechPhrase();
            }
            break;

        case InType::DisplayShow: {
            // Parse into a copy: a refused card must not wipe the one on screen.
            static proto::DisplayCard incoming;  // ~700 bytes: app task only, kept off its stack
            const proto::CardResult r = proto::parseDisplayCard(_rx, len, incoming);
            if (r != proto::CardResult::Ok) {
                ESP_LOGW(TAG, "display_show refused: %s", proto::ackError(r));
                sendAck(in, false, proto::ackError(r), now);
                break;
            }
            if (!incoming.radar || std::strcmp(incoming.id, _card_content.id) != 0) {
                _radar_marks = proto::RadarViewUpdate{};  // marks belong to the card they came with
                _marks_dirty = true;
            }
            // The same image card again (the clock each minute): keep showing the old pixels
            // until the new ones are here, so it never flashes "Loading...".
            const bool refresh = _card.visible() && _card_pixels && _card_content.kind == proto::CardKind::Image &&
                                 incoming.kind == proto::CardKind::Image && incoming.id[0] &&
                                 std::strcmp(incoming.id, _card_content.id) == 0 && incoming.full == _card_content.full;
            _card_content = incoming;
            _pressed_button = -1;
            _card.show(_card_content.id, _card_content.ttl_s, now);
            _card_release  = !refresh;  // the last card's pixels go at the next frame
            _card_failed   = false;
            _card_fetch_id = 0;
            if (_card_content.kind == proto::CardKind::Image) {
                // A card the Pi drew: fetched at exactly the size it will have here.
                _card_full = _card_content.full;
                const body::Rect& r = _card_full ? _layout.card_full : _layout.card;
                char host[64];
                uint16_t port;
                {
                    std::lock_guard<std::mutex> lock(_settings_mutex);
                    std::snprintf(host, sizeof(host), "%s", _settings.pi_host);
                    port = _settings.pi_port;
                }
                _card_fetch_id = _fetcher.request(host, port, _card_content.path, r.w, r.h);
            } else {
                // A prompt takes the whole screen: big buttons, nothing else to tap by mistake.
                _card_full = _card_content.kind == proto::CardKind::Prompt || _card_content.radar ||
                             !body::cardFits(_layout.card, std::strlen(_card_content.title),
                                             std::strlen(_card_content.text));
            }
            _card_dirty = true;
            ESP_LOGI(TAG, "card '%s' shown%s (ttl %lu s)", _card_content.id, _card_full ? " full screen" : "",
                     static_cast<unsigned long>(_card_content.ttl_s));
            sendAck(in, true, nullptr, now);
            break;
        }
        case InType::DisplayClear:
            if (_card.clear(in.card_id)) {
                _card_dirty = true;
                ESP_LOGI(TAG, "card cleared");
            }
            sendAck(in, true, nullptr, now);  // clearing an absent card is not an error
            break;

        case InType::ListenState: {
            proto::ListenStateUpdate u;
            if (proto::parseListenState(_rx, len, u)) {
                _listen    = u;
                _listen_at = now ? now : 1;
                if (u.small_talk >= 0) {
                    _small_talk = u.small_talk;  // the menu's switch follows the Pi
                }
                // -1 while no head is connected (the switch is disabled). Just after a touch the head may
                // not have reported the change yet: the switch keeps what was touched for 3 s.
                if (_follow_set_at == 0 || now - _follow_set_at > 3000) {
                    _follow        = u.follow;
                    _follow_set_at = 0;
                }
                if (_still_set_at == 0 || now - _still_set_at > 3000) {
                    _still        = u.still;
                    _still_set_at = 0;
                }
            }
            break;
        }

        case InType::RadarView:
            // Marks for the plot beside a radar card; ~2 a second while the Pi records, no ack.
            if (proto::parseRadarView(_rx, len, _radar_marks)) {
                _marks_dirty = true;
            } else {
                ESP_LOGW(TAG, "radar_view refused (invalid fields)");
            }
            break;

        case InType::StatusBar: {  // what the status bar shows, the time zone; acked
            proto::StatusBarUpdate u;
            if (!proto::parseStatusBar(_rx, len, u)) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            if (u.layout >= 0) {
                setStatusLayout(static_cast<uint8_t>(u.layout));
            }
            if (u.tz[0] && std::strcmp(u.tz, _tz) != 0) {
                std::snprintf(_tz, sizeof(_tz), "%s", u.tz);
                net_mgr_apply_timezone(_tz);
                settings_mgr_save_blob("tz", _tz, sizeof(_tz));
            }
            sendAck(in, true, nullptr, now);
            break;
        }

        case InType::Cost: {  // the status bar; not acked
            proto::CostUpdate c;
            if (proto::parseCost(_rx, len, c)) {
                _cost    = c;
                _cost_at = now ? now : 1;
            }
            break;
        }

        case InType::Caption: {  // under the figure; not acked
            proto::CaptionUpdate c;
            if (proto::parseCaption(_rx, len, c)) {
                _caption       = c;
                _caption_until = c.text[0] ? (now ? now : 1) + c.ttl_s * 1000u : 0;
                _caption_dirty = true;
            }
            break;
        }

        case InType::Cert: {  // M1.4: our certificate (after Accept, or renewed)
            static auto* der = static_cast<uint8_t*>(heap_caps_malloc(proto::kDerMax, MALLOC_CAP_SPIRAM));
            size_t der_len = 0;
            const bool renewal = _session;
            if (!der || !proto::parseCert(_rx, len, der, proto::kDerMax, der_len) || !_trust.takeCert(der, der_len)) {
                if (renewal) sendAck(in, false, "invalid_fields", now);
                break;
            }
            if (renewal) sendAck(in, true, nullptr, now);
            if (_caption_until && !renewal) {
                std::snprintf(_caption.text, sizeof(_caption.text), "Paired with the Pi.");
                _caption_until = (now ? now : 1) + 5000u;
                _caption_dirty = true;
            }
            size_t cert_len = 0, key_len = 0;
            const uint8_t* cert = _trust.serverCert(cert_len);
            const uint8_t* key  = _trust.key(key_len);
            if (cert && key) web_server_set_tls(cert, cert_len, key, key_len);
            applyTrust();  // the links reconnect over TLS
            break;
        }

        case InType::AuthConfig: {  // M1.4: the one login; only over the TLS link, never logged
            static proto::AuthConfig cfg, saved;
            if (!_link.secure() || !proto::parseAuthConfig(_rx, len, cfg) ||
                !web_server_set_auth(cfg.gen, cfg.key, cfg.salt, cfg.rounds, cfg.hash)) {
                sendAck(in, false, _link.secure() ? "invalid_fields" : "not_tls", now);
                break;
            }
            web_server_set_peers(cfg.peer_panel, cfg.peer_head, cfg.peer_body);
            if (!net_mgr_time_is_valid() && cfg.now > 0) net_mgr_set_time(cfg.now, NET_TIME_BROWSER);
            cfg.now = 0;  // not kept: a flash write per session is not worth it
            if (!settings_mgr_load_blob("auth", &saved, sizeof(saved)) || std::memcmp(&saved, &cfg, sizeof(cfg)) != 0) {
                settings_mgr_save_blob("auth", &cfg, sizeof(cfg));
                ESP_LOGW(TAG, "login settings from the Pi saved (generation %lu)", static_cast<unsigned long>(cfg.gen));
            }
            std::memset(&cfg, 0, sizeof(cfg));
            std::memset(&saved, 0, sizeof(saved));
            sendAck(in, true, nullptr, now);
            break;
        }

        case InType::CameraKey: {  // the key the camera routes require; saved, never logged
            char key[proto::kCameraKeyLen + 1];
            if (!_link.secure()) {  // M1.4: secrets only over the TLS link to the paired Pi
                sendAck(in, false, "not_tls", now);
                break;
            }
            if (!proto::parseCameraKey(_rx, len, key, sizeof(key))) {
                sendAck(in, false, "invalid_fields", now);
                break;
            }
            char saved[proto::kCameraKeyLen + 1] = "";
            settings_mgr_load_blob("camkey", saved, sizeof(saved));
            if (std::strncmp(saved, key, sizeof(key)) != 0) {
                settings_mgr_save_blob("camkey", key, sizeof(key));
                ESP_LOGW(TAG, "camera key %s by the Pi", saved[0] ? "changed" : "set");
            }
            web_server_set_camera_key(key);
            std::memset(saved, 0, sizeof(saved));
            std::memset(key, 0, sizeof(key));
            sendAck(in, true, nullptr, now);
            break;
        }

        case InType::Privacy:  // a voice command: the Pi may switch privacy on, never off
            if (!proto::parsePrivacyRequest(_rx, len)) {
                sendAck(in, false, "only_on", now);
                break;
            }
            setPrivacy(true, now);
            sendAck(in, true, nullptr, now);
            break;

        case InType::Look:
        case InType::Head:
        case InType::Auto:
        case InType::SelfTest:
        case InType::GetDiag:
        case InType::Reserved:
        case InType::Unknown:
        default:
            // Head commands and future types: never an error, never a disconnect.
            ++_unknown_msgs;
            if (now - _last_unknown_log_ms > 5000) {
                _last_unknown_log_ms = now;
                ESP_LOGI(TAG, "ignoring '%s' (not supported by the body; %lu ignored so far)", in.type_name,
                         static_cast<unsigned long>(_unknown_msgs));
            }
            sendAck(in, false, "unsupported", now);
            break;
    }
}

void App::pollInput(uint32_t now)
{
    InputEvent ev;
    while (xQueueReceive(_input, &ev, 0) == pdTRUE) {
        if (ev.kind == InputEvent::Kind::Touch) {
            if (_menu_open || _ota_state.load() >= 0) {
                continue;  // the menu's own controls handle it (swipes still bubble up to the screen)
            }
            ++_touches;
            if (_model.mood() == body::Mood::Sleepy) {
                // A poke wakes the sleepy robot: surprised at once (the touch still goes to the Pi, which
                // wakes the head too), then neutral.
                _model.setMood(body::Mood::Surprised, config::WAKE_SURPRISE_INTENSITY);
                _wake_until_ms = (now + config::WAKE_SURPRISE_MS) | 1u;
                ESP_LOGI(TAG, "poke on the sleepy body: waking up");
            }
            const body::Pose& pose = _model.pose();
            const auto gesture     = static_cast<proto::TouchGesture>(ev.a);
            if (gesture == proto::TouchGesture::Tap && handlePromptTap(ev.x, ev.y, now)) {
                continue;  // a prompt button: card_action instead of a touch
            }
            if (gesture == proto::TouchGesture::Tap && body::talkHit(_layout, ev.x, ev.y)) {
                // The on-screen Talk button: exactly like a click on the Talk keycap.
                ESP_LOGI(TAG, "Talk button");
                if (_session) {
                    transmit(proto::encodeButton(_tx, sizeof(_tx), proto::ButtonKey::Talk,
                                                 proto::ButtonAction::Click, ++_seq, now));
                }
                continue;
            }
            if ((gesture == proto::TouchGesture::Tap && body::menuHit(_layout, ev.x, ev.y)) ||
                (gesture == proto::TouchGesture::LongPress && _layout.status.contains(ev.x, ev.y))) {
                openMenu(now);  // the Menu button, or a long press anywhere on the status bar
                continue;
            }
            if (gesture == proto::TouchGesture::Tap && _camera.aiming() && cardRect().contains(ev.x, ev.y)) {
                _camera.shootNow();  // a tap on the viewfinder takes the photo at once
                ESP_LOGI(TAG, "viewfinder: tapped, photo now");
                continue;
            }
            if (gesture == proto::TouchGesture::Tap && dismissImageCard(ev.x, ev.y, now)) {
                continue;  // a tap on a card the Pi drew closes it
            }
            const body::Rect* card = _card.visible() ? &cardRect() : nullptr;
            const auto region      = static_cast<proto::TouchRegion>(
                body::hitTest(_layout, ev.x, ev.y, card, pose.arm_left_deg, pose.arm_right_deg,
                              pose.elbow_left_deg, pose.elbow_right_deg));
            ESP_LOGI(TAG, "touch gesture=%u region=%u at %d,%d", ev.a, static_cast<unsigned>(region), ev.x, ev.y);
            // The protocol allows at most 5 touch events per second.
            if (_session && _touch_rate.due(now)) {
                transmit(proto::encodeTouch(_tx, sizeof(_tx), gesture, region, ev.x, ev.y, ++_seq, now));
            }
            continue;
        }

        const auto key    = static_cast<proto::ButtonKey>(ev.a);
        const auto action = static_cast<proto::ButtonAction>(ev.b);
        ESP_LOGI(TAG, "key %s %s", key == proto::ButtonKey::Talk ? "talk" : "privacy",
                 action == proto::ButtonAction::Click ? "click" : "long_press");
        if (_session) {
            transmit(proto::encodeButton(_tx, sizeof(_tx), key, action, ++_seq, now));
        }
        if (key == proto::ButtonKey::Privacy && action == proto::ButtonAction::Click) {
            setPrivacy(!_privacy, now);
        }
    }
}

// The body owns the privacy state; it works (and shows red) without the Pi.
// From the Privacy key or the menu's switch.
void App::setPrivacy(bool on, uint32_t now)
{
    if (on == _privacy) {
        return;
    }
    _privacy = on;
    ESP_LOGI(TAG, "privacy %s", _privacy ? "ON" : "off");
    updateLeds();
    // One NVS write per change, from the app task (never the button or LVGL task).
    settings_mgr_save_privacy(_privacy);
    _audio.setPrivacy(_privacy);  // the mic stays off while privacy is on
    _camera.setPrivacy(_privacy);  // and the camera takes no pictures
    if (_session) {
        transmit(proto::encodePrivacy(_tx, sizeof(_tx), _privacy, ++_seq, now));
    }
}

// The body's own menu (MenuView): status, radar plot and controls; no Pi needed
// to open it. The radar calibration goes to the Pi as card_action with card id
// "body-menu" (the distance in cm in the action id); the Pi answers with its
// own prompt cards.
namespace {
constexpr const char* kMenuCardId = "body-menu";

void formatUptime(uint32_t ms, char* out, size_t cap)
{
    const uint32_t min = ms / 60000;
    if (min < 60) {
        std::snprintf(out, cap, "%lu min", static_cast<unsigned long>(min));
    } else if (min < 48 * 60) {
        std::snprintf(out, cap, "%lu h %lu min", static_cast<unsigned long>(min / 60),
                      static_cast<unsigned long>(min % 60));
    } else {
        std::snprintf(out, cap, "%lu days %lu h", static_cast<unsigned long>(min / 1440),
                      static_cast<unsigned long>(min / 60 % 24));
    }
}
}  // namespace

void App::openMenu(uint32_t now)
{
    _menu_open    = true;
    _menu_used_ms = now;
    ESP_LOGI(TAG, "menu opened");
}

// App task, inside render() (LVGL lock held): quick copies only.
void App::fillMenu(MenuInfo& m, uint32_t now)
{
    std::snprintf(m.device, sizeof(m.device), "%s, firmware %s (%s, built %s)", _board_name,
                  config::FIRMWARE_VERSION, esp_ota_get_running_partition()->label, __DATE__);
    char up[24];
    formatUptime(now, up, sizeof(up));
    std::snprintf(m.uptime, sizeof(m.uptime), "Up %s; started after: %s", up, _reset_reason);
    std::snprintf(m.health, sizeof(m.health), "%.0f fps, %lu KB RAM, %lu MB PSRAM free", static_cast<double>(_fps),
                  static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                  static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / (1024 * 1024)));

    const bool sta = _link_state == body::LinkState::WifiUp || _link_state == body::LinkState::PiConnected;
    if (sta && !net_mgr_on_ethernet()) {
        std::snprintf(m.network, sizeof(m.network), "%s, %ld dBm", _net_line, static_cast<long>(_link.rssi()));
    } else {
        std::snprintf(m.network, sizeof(m.network), "%s", _net_line[0] ? _net_line : "Wi-Fi off");
    }
    char host[64];
    {
        std::lock_guard<std::mutex> lock(_settings_mutex);
        std::snprintf(host, sizeof(host), "%s", _settings.pi_host);
        m.brightness = _settings.brightness;
        m.status_layout = _status_layout;
        m.small_talk    = _session ? _small_talk : -1;
        m.follow        = _session ? _follow : -1;
        m.still         = _session ? _still : -1;
        m.camera        = _session && !_privacy && std::strcmp(_camera.sensor(), "none") != 0;
    }
    if (!host[0]) {
        std::snprintf(m.pi, sizeof(m.pi), "Pi: no address set (web console)");
    } else if (_session) {
        std::snprintf(m.pi, sizeof(m.pi), "Pi %s: connected, %ld ms", host, static_cast<long>(_rtt_ms));
    } else {
        std::snprintf(m.pi, sizeof(m.pi), "Pi %s: not connected", host);
    }

    const RadarBridgeStatus rs = _radar.status();
    if (rs.head_subscribed) {
        std::snprintf(m.head, sizeof(m.head), "Head %s at %s", rs.head_id, rs.head_ip);
    } else {
        std::snprintf(m.head, sizeof(m.head), "Head: not seen (it asks for the radar)");
    }
    std::snprintf(m.radar, sizeof(m.radar), "%s, %.1f Hz, %lu good / %lu bad frames, %lu sent to the head%s",
                  ld2450::toString(rs.status), static_cast<double>(rs.frame_rate_hz),
                  static_cast<unsigned long>(rs.stats.valid_frames),
                  static_cast<unsigned long>(rs.stats.invalid_frames), static_cast<unsigned long>(rs.sent),
                  rs.paused ? " (paused)" : "");
    m.frame      = rs.frame;
    m.radar_live = rs.status == ld2450::RadarStatus::Ok;

    const AudioLinkStatus as = _audio.status();
    if (!_audio_ok) {
        std::snprintf(m.audio, sizeof(m.audio), "No speaker (the codec did not start)");
    } else {
        std::snprintf(m.audio, sizeof(m.audio), "Voice link %s%s%s",
                      as.connected ? "connected" : as.paused ? "paused" : "not connected",
                      as.playing ? ", speaking" : "", as.muted ? ", muted" : "");
    }
    m.volume  = as.volume;
    m.muted   = _muted;
    m.privacy = _privacy;
    m.session = _session;
}

// App task, after render() released the LVGL lock.
void App::applyMenu(const MenuChanges& c, uint32_t now)
{
    if (c.touched) {
        _menu_used_ms = now;
    }
    if (c.volume >= 0 && _audio_ok) {
        _audio.setVolume(static_cast<uint8_t>(c.volume));  // live while the slider moves
        _volume_save_ms = now + config::MENU_SAVE_DELAY_MS;
    }
    if (c.brightness >= 0) {
        if (_display_ok) {
            bsp_display_brightness_set(c.brightness);
        }
        std::lock_guard<std::mutex> lock(_settings_mutex);
        _settings.brightness = static_cast<uint8_t>(c.brightness);
        _settings_save_ms    = now + config::MENU_SAVE_DELAY_MS;
    }
    if (c.muted >= 0 && (c.muted != 0) != _muted) {
        _muted = c.muted != 0;
        _audio.setMuted(_muted);
        const uint8_t v = _muted ? 1 : 0;
        settings_mgr_save_blob("mute", &v, sizeof(v));
        ESP_LOGI(TAG, "speaker %s", _muted ? "muted" : "on");
    }
    if (c.privacy >= 0) {
        setPrivacy(c.privacy != 0, now);
    }
    if (c.status_layout >= 0) {
        setStatusLayout(static_cast<uint8_t>(c.status_layout));
    }
    if (c.small_talk >= 0 && _session) {
        // The Pi owns the setting: ask it; the switch follows its next listen_state.
        _small_talk = static_cast<int8_t>(c.small_talk);
        transmit(proto::encodeCardAction(_tx, sizeof(_tx), "body-menu",
                                         c.small_talk ? "small_talk_on" : "small_talk_off", ++_seq, now));
        ESP_LOGI(TAG, "small talk %s (menu)", c.small_talk ? "on" : "off");
    }
    if (c.follow >= 0 && _session) {
        // The head owns the setting: the Pi passes it on; the switch follows its next listen_state.
        _follow        = static_cast<int8_t>(c.follow);
        _follow_set_at = now ? now : 1;
        transmit(proto::encodeCardAction(_tx, sizeof(_tx), kMenuCardId, c.follow ? "follow_on" : "follow_off",
                                         ++_seq, now));
        ESP_LOGI(TAG, "follow people %s (menu)", c.follow ? "on" : "off");
    }
    if (c.still >= 0 && _session) {
        _still        = static_cast<int8_t>(c.still);
        _still_set_at = now ? now : 1;
        transmit(proto::encodeCardAction(_tx, sizeof(_tx), kMenuCardId, c.still ? "still_on" : "still_off",
                                         ++_seq, now));
        ESP_LOGI(TAG, "head still %s (menu)", c.still ? "on" : "off");
    }
    if (c.camera != 0 && _session) {
        const char* action = c.camera == 1 ? "camera_what" : "camera_scan";
        transmit(proto::encodeCardAction(_tx, sizeof(_tx), kMenuCardId, action, ++_seq, now));
        _menu_open = false;  // hold the thing up to the camera
        ESP_LOGI(TAG, "menu: %s", action);
    }
    if (c.calibrate_cm != 0 && _session) {
        char action[24];
        std::snprintf(action, sizeof(action), "radar_cal_start_%d", c.calibrate_cm);
        transmit(proto::encodeCardAction(_tx, sizeof(_tx), kMenuCardId, action, ++_seq, now));
        _menu_open = false;  // the Pi's calibration prompts take the screen
        ESP_LOGI(TAG, "menu: %s", action);
    }
    if (c.close) {
        _menu_open = false;
        ESP_LOGI(TAG, "menu closed");
    }
}

// Saves what the menu's sliders set, once they have been still for a moment.
void App::savePending(uint32_t now)
{
    if (_volume_save_ms != 0 && static_cast<int32_t>(now - _volume_save_ms) >= 0) {
        _volume_save_ms = 0;
        const uint8_t vol = _audio.status().volume;
        settings_mgr_save_blob("vol", &vol, sizeof(vol));
        ESP_LOGI(TAG, "volume %u %% (set on the body)", vol);
    }
    if (_settings_save_ms != 0 && static_cast<int32_t>(now - _settings_save_ms) >= 0) {
        _settings_save_ms = 0;
        body_settings_t s;
        {
            std::lock_guard<std::mutex> lock(_settings_mutex);
            s = _settings;
        }
        settings_mgr_save(&s);
        ESP_LOGI(TAG, "brightness %u %% (set on the body)", s.brightness);
    }
}

// A firmware upload (httpd task) pauses the audio link and the radar forwarding,
// so the Wi-Fi link to the C6 carries only the image; a failure brings them back.
void App::pollOta(uint32_t now)
{
    int state = _ota_state.load();
    if (state == WEB_OTA_FAILED && _ota_seen == WEB_OTA_FAILED && now - _ota_failed_ms >= config::OTA_FAILED_SHOW_MS) {
        int expected = WEB_OTA_FAILED;
        _ota_state.compare_exchange_strong(expected, -1);  // unless a new upload started meanwhile
        state = _ota_state.load();
    }
    if (state == _ota_seen) {
        return;
    }
    _ota_seen = state;
    const bool busy = state == WEB_OTA_RECEIVING || state == WEB_OTA_DONE;
    _radar.setPaused(busy);
    _audio.setPaused(busy);
    if (busy) {
        _menu_open = false;
    }
    if (state == WEB_OTA_FAILED) {
        _ota_failed_ms = now;
    }
    ESP_LOGI(TAG, "firmware upload: %s", state == WEB_OTA_RECEIVING ? "receiving (audio and radar paused)"
                                         : state == WEB_OTA_DONE    ? "done"
                                         : state == WEB_OTA_FAILED  ? "failed (audio and radar resume)"
                                                                    : "notice closed");
}

// Where the card on screen is: beside the body, the whole screen, or beside the radar plot.
const body::Rect& App::cardRect() const
{
    if (_card_content.radar) {
        return _radar_card_rect;
    }
    return _card_full ? _layout.card_full : _layout.card;
}

// A card the Pi drew (the weather) stays until tapped: a tap on it, or anywhere when it fills the
// screen, closes it and tells the Pi (card_action "dismiss").
bool App::dismissImageCard(int32_t x, int32_t y, uint32_t now)
{
    if (!_card.visible() || _card_content.kind != proto::CardKind::Image) {
        return false;
    }
    if (!_card_full && !cardRect().contains(x, y)) {
        return false;
    }
    ESP_LOGI(TAG, "card '%s' closed by a tap", _card_content.id);
    if (_session && _card_content.id[0]) {
        transmit(proto::encodeCardAction(_tx, sizeof(_tx), _card_content.id, "dismiss", ++_seq, now));
    }
    _card.clear(_card_content.id[0] ? _card_content.id : nullptr);
    _card_dirty = true;
    return true;
}

bool App::handlePromptTap(int32_t x, int32_t y, uint32_t now)
{
    if (!_card.visible() || _card_content.kind != proto::CardKind::Prompt) {
        return false;
    }
    const body::Rect& where = cardRect();
    const int i             = body::promptButtonAt(where, _card_content.action_count, x, y);
    if (i < 0) {
        return false;
    }
    const char* action = _card_content.actions[i].id;
    ESP_LOGI(TAG, "prompt '%s': %s", _card_content.id, action);
    if (_session) {
        transmit(proto::encodeCardAction(_tx, sizeof(_tx), _card_content.id, action, ++_seq, now));
    }
    _pressed_button = i;  // shown until the Pi's next card replaces this one
    _card_dirty     = true;
    return true;
}

void App::render(uint32_t now)
{
    if (!_display_ok || !lvgl_port_lock(config::LVGL_LOCK_TIMEOUT_MS)) {
        return;  // LVGL busy: skip this frame, never wait
    }
    if (_look_dirty) {
        _look_dirty = _skin_dirty = false;
        buildUi();  // a new figure or outfit: rebuild (skin included)
    }
    if (_skin_dirty) {
        _skin_dirty = false;
        _body_view.setSkin(_skin);
    }
    if (_background_dirty) {
        _background_dirty = false;
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(_background), 0);
    }

    // A firmware upload covers everything; the body stops moving underneath.
    const int ota = _ota_state.load();
    _ota_view.show(ota == WEB_OTA_RECEIVING ? OtaView::State::Receiving
                   : ota == WEB_OTA_DONE    ? OtaView::State::Done
                   : ota == WEB_OTA_FAILED  ? OtaView::State::Failed
                                            : OtaView::State::Hidden,
                   _ota_got.load(), _ota_total.load());
    const bool status_due = _status_rate.due(now);
    MenuChanges menu_changes;
    if (_menu_open != _menu.open()) {
        _menu.setOpen(_menu_open);
        if (_menu_open) {
            MenuInfo mi;
            fillMenu(mi, now);
            _menu.update(mi);  // filled before it shows: no frame of empty text
        }
    } else if (_menu_open) {
        menu_changes = _menu.take();
        if (status_due) {
            MenuInfo mi;
            fillMenu(mi, now);
            _menu.update(mi);
        }
    }
    if (ota >= 0 || _menu_open) {
        // Covered: no animation underneath (the menu and the notice are opaque).
        lvgl_port_unlock();
        applyMenu(menu_changes, now);
        return;
    }
    _body_view.update(_model.pose());
    if (_camera.aiming()) {  // The viewfinder: the live picture in the card beside the body.
        if (!_viewfinder_on) {
            _viewfinder_on = true;
            releaseCardPixels();
            _card_content       = proto::DisplayCard{};
            _card_content.kind  = proto::CardKind::Image;
            std::snprintf(_card_content.id, sizeof(_card_content.id), "camera");
            _card.show(_card_content.id, 0, now);  // until the photo replaces it
            _card_full     = false;
            _card_failed   = false;
            _card_fetch_id = 0;
            _card_release  = false;
            _card_dirty    = false;
            _countdown_shown = -1;
            _body_view.setHidden(false);
        }
        const uint8_t* vf = nullptr;
        int32_t vw = 0, vh = 0;
        if (_camera.viewfinderFrame(&vf, &vw, &vh)) {
            _card_view.showImage(vf, vw, vh, cardRect());
            _countdown_shown = -1;  // showImage() moved the image: put the countdown back on it
        }
        const int left = _camera.countdown();
        if (left != _countdown_shown) {
            _countdown_shown = left;
            char text[8] = "";
            if (left > 0) std::snprintf(text, sizeof(text), "%d", left);
            _card_view.setViewfinder(true, text);
        }
    } else if (_viewfinder_on) {  // the photo is taken (or failed): the photo or nothing replaces it
        _viewfinder_on = false;
        _card_view.setViewfinder(false, "");
        _card_view.clearImage();
        _card.clear("camera");
        _card_dirty = true;
    }
    {  // A picture the camera just took: shown in the card beside the body for a while.
        uint8_t* px = nullptr;
        int32_t pw = 0, ph = 0;
        if (_camera.takePreview(&px, &pw, &ph)) {
            releaseCardPixels();
            _card_content = proto::DisplayCard{};
            _card_content.kind  = proto::CardKind::Image;
            _card_content.ttl_s = config::CAMERA_PHOTO_S;
            std::snprintf(_card_content.id, sizeof(_card_content.id), "camera");
            _card.show(_card_content.id, _card_content.ttl_s, now);
            _card_pixels   = px;
            _card_px_w     = pw;
            _card_px_h     = ph;
            _card_full     = false;
            _card_failed   = false;
            _card_fetch_id = 0;
            _card_release  = false;
            _card_dirty    = true;
        }
    }
    if (_card_release) {  // a new card: the old one's pixels can go now (under the LVGL lock)
        _card_release = false;
        releaseCardPixels();
    }
    if (_card_fetch_id != 0) {  // an image card: its download finished?
        uint8_t* px = nullptr;
        int32_t w = 0, h = 0;
        const CardFetcher::Result r = _fetcher.take(_card_fetch_id, &px, &w, &h);
        if (r == CardFetcher::Result::Ready) {
            releaseCardPixels();
            _card_pixels = px;
            _card_px_w   = w;
            _card_px_h   = h;
            _card_fetch_id = 0;
            _card_dirty  = true;
        } else if (r == CardFetcher::Result::Failed) {
            _card_failed   = true;
            _card_fetch_id = 0;
            _card_dirty    = true;
        }
    }
    if (_card_dirty) {
        _card_dirty = false;
        // The body stays put beside a normal card; a long text takes the
        // whole screen and the body comes back when the card goes.
        _body_view.setHidden(_card.visible() && _card_full);
        _card_plot.setHidden(!(_card.visible() && _card_content.radar));
        if (!_card.visible() && (_radar_marks.path_count || _radar_marks.has_you || _radar_marks.has_line)) {
            _radar_marks = proto::RadarViewUpdate{};
            _marks_dirty = true;
        }
        if (_card.visible() && _card_content.kind == proto::CardKind::Image) {
            if (_card_pixels) {
                _card_view.showImage(_card_pixels, _card_px_w, _card_px_h, cardRect());
            } else if (!_viewfinder_on) {
                _card_view.show(_card_content.title[0] ? _card_content.title : "Card",
                                _card_failed ? "This card could not be loaded from the Pi." : "Loading...",
                                cardRect());
            }
        } else if (_card.visible()) {
            const char* labels[proto::kCardMaxActions];
            const int n = _card_content.kind == proto::CardKind::Prompt ? _card_content.action_count : 0;
            for (int i = 0; i < n; ++i) labels[i] = _card_content.actions[i].label;
            _card_view.show(_card_content.title, _card_content.text, cardRect(),
                            labels, n, _pressed_button);
        } else {
            _card_view.hide();
            releaseCardPixels();
            _card_fetch_id = 0;  // a download for a card that is gone is dropped
        }
    }
    // The live radar beside a radar card (the calibration): targets ~10 a second, the Pi's marks on change.
    if (_card.visible() && _card_content.radar && _plot_rate.due(now)) {
        const RadarBridgeStatus rs = _radar.status();
        _card_plot.setTargets(rs.frame, rs.status == ld2450::RadarStatus::Ok);
    }
    if (_marks_dirty) {
        _marks_dirty = false;
        _card_plot.setMarks(_radar_marks);
    }
    // Captions: until their time is up; hidden under a full-screen card (the body is hidden then).
    const bool caption_on = _caption_until != 0 && static_cast<int32_t>(_caption_until - now) > 0 &&
                            !(_card.visible() && _card_full);
    if (caption_on && (_caption_dirty || !_caption_visible)) {
        _captions.show(_caption.text, _caption.you, _caption.comic);
    } else if (!caption_on && _caption_visible) {
        _captions.hide();
    }
    _caption_visible = caption_on;
    _caption_dirty   = false;
    if (status_due) {
        StatusInfo s;
        // The Pi says what its listening does every few seconds; quiet for 15 s = not known.
        if (_session && _listen_at != 0 && now - _listen_at < 15000) {
            static constexpr const char* kModes[] = {"tap", "always"};
            switch (_listen.state) {
                case proto::ListenActivity::Listening:
                    std::snprintf(s.listen, sizeof(s.listen), "listening...");
                    s.listen_tone = 1;
                    break;
                case proto::ListenActivity::Thinking:
                    std::snprintf(s.listen, sizeof(s.listen), "thinking...");
                    s.listen_tone = 2;
                    break;
                default:
                    if (_listen.mode == proto::ListenMode::Wake) {
                        std::snprintf(s.listen, sizeof(s.listen), "say \"%s\"", _listen.phrase);
                    } else {
                        std::snprintf(s.listen, sizeof(s.listen), "%s",
                                      kModes[_listen.mode == proto::ListenMode::Always ? 1 : 0]);
                    }
                    break;
            }
        }
        // The Pi repeats the cost every 10 s; quiet for 30 s = not shown.
        if (_session && _cost_at != 0 && now - _cost_at < 30000 && _cost.text[0]) {
            std::snprintf(s.cost, sizeof(s.cost), "%s", _cost.text);
            s.cost_level = static_cast<uint8_t>(_cost.level);
        }
        s.layout  = _status_layout;
        s.wifi_up = _net_ok && net_mgr_get_link_state(nullptr, 0) == NET_LINK_STA_UP;
        s.ethernet = s.wifi_up && net_mgr_on_ethernet();
        s.camera   = _camera.capturing();
        s.rssi     = s.wifi_up && !s.ethernet ? _link.rssi() : 0;
        if (_status_layout == static_cast<uint8_t>(proto::StatusLayout::Clock) && net_mgr_time_is_valid()) {
            const time_t t = time(nullptr);
            struct tm tm_local;
            localtime_r(&t, &tm_local);
            strftime(s.clock, sizeof(s.clock), "%H:%M", &tm_local);
        }
        s.link = _link_state;
        std::snprintf(s.net_line, sizeof(s.net_line), "%s", _net_line);
        if (char* saved = std::strstr(s.net_line, "  (")) {  // not the count of saved networks (user)
            if (std::strstr(saved, "saved)")) {
                *saved = '\0';
            }
        }
        s.rtt_ms   = _rtt_ms;
        s.fps      = _fps;
        s.privacy  = _privacy;
        {
            std::lock_guard<std::mutex> lock(_settings_mutex);
            s.show_bar = _settings.show_status;
            std::snprintf(s.pi_host, sizeof(s.pi_host), "%s", _settings.pi_host);
        }
        _overlay.update(s);
    }
    lvgl_port_unlock();
    applyMenu(menu_changes, now);
}

void App::updateSnapshot(uint32_t now)
{
    Snapshot s;
    std::snprintf(s.network, sizeof(s.network), "%s", _net_line[0] ? _net_line : "Wi-Fi off");
    {
        std::lock_guard<std::mutex> lock(_settings_mutex);
        std::snprintf(s.pi_host, sizeof(s.pi_host), "%s", _settings.pi_host);
    }
    s.rotation     = _rotation;
    s.pi_connected = _session;
    s.rtt_ms       = _rtt_ms;
    s.emotion      = moodName(_model.mood());
    std::snprintf(s.card_id, sizeof(s.card_id), "%s", _card.visible() ? _card.id() : "");
    s.privacy    = _privacy;
    s.fps          = _fps;
    s.frame_ms_avg = _frame_ms_avg;
    s.frame_ms_max = _frame_ms_max;
    s.free_heap  = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    s.free_psram = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    s.uptime_ms  = now;
    s.reset_reason = _reset_reason;
    s.link       = _link.status();
    std::lock_guard<std::mutex> lock(_snap_mutex);
    _snap = s;
}

// ================================================================= protocol out

bool App::transmit(size_t len)
{
    if (len == 0) {
        ESP_LOGW(TAG, "encode failed (buffer too small)");
        return false;
    }
    return _link.send(_tx, len);
}

void App::sendHello(uint32_t now)
{
    proto::HelloInfo info;
    info.device_id  = _device_id;
    info.firmware   = config::FIRMWARE_VERSION;
    info.caps       = kCaps;
    info.caps_count = sizeof(kCaps) / sizeof(kCaps[0]);
    info.role       = "body";
    info.name       = net_mgr_get_mdns_host();  // its certificate is for <name>.local
    info.csr        = _trust.csr();             // M1.4: for pairing (the Pi ignores it when paired)
    transmit(proto::encodeHello(_tx, sizeof(_tx), info, ++_seq, now));
}

// Under the LVGL lock: the image card stops pointing at the pixels before they are freed.
void App::releaseCardPixels()
{
    _card_view.clearImage();
    if (_card_pixels) {
        heap_caps_free(_card_pixels);
        _card_pixels = nullptr;
    }
}

void App::setStatusLayout(uint8_t layout)
{
    if (layout >= proto::kStatusLayouts || layout == _status_layout) {
        return;
    }
    _status_layout = layout;
    settings_mgr_save_blob("status_view", &_status_layout, sizeof(_status_layout));
    ESP_LOGI(TAG, "status bar: %s", proto::kStatusLayoutNames[layout]);
}

void App::sendBodyState(uint32_t now)
{
    proto::BodyStateReport r;
    r.screen = _link_state == body::LinkState::SetupAp ? proto::BodyScreen::Setup
               : _card.visible()                        ? proto::BodyScreen::Card
                                                        : proto::BodyScreen::Body;
    r.emotion    = static_cast<proto::Emotion>(_model.mood());
    r.card_id    = _card.visible() ? _card.id() : nullptr;
    r.privacy    = _privacy;
    r.fps        = _fps;
    r.free_heap  = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    r.free_psram = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    r.uptime_ms  = now;
    r.touches    = _touches;

    char ip[16] = "";
    const net_link_state_t st = _net_ok ? net_mgr_get_link_state(nullptr, 0) : NET_LINK_OFF;
    if (st == NET_LINK_STA_UP) {
        r.net       = proto::BodyNet::Wifi;
        r.wifi_rssi = _link.rssi();
        formatIp(net_mgr_get_sta_ip(), ip, sizeof(ip));
        r.ip = ip;
    } else if (st == NET_LINK_AP_UP) {
        r.net = proto::BodyNet::Ap;
    }

    const PiLinkStatus ls = _link.status();
    r.link.ws_connects = ls.connects;
    r.link.rtt_ms      = _rtt_ms;
    r.link.tx_dropped  = ls.tx_dropped;
    r.link.rx_dropped  = ls.rx_dropped;
    r.reset_reason     = _reset_reason;
    r.figure           = static_cast<int8_t>(_look.figure);  // the Pi remembers sizes per figure
    r.scale_pct        = _look.scale_pct;
    if (_audio_ok) {
        r.volume = static_cast<int8_t>(_audio.status().volume);  // the last change wins, the Pi's or the menu's
        r.volume_max = static_cast<int8_t>(_audio.volumeMax());
        r.muted  = _muted;
    }
    r.status_bar = static_cast<int8_t>(_status_layout);
    r.shift_mm   = static_cast<int8_t>(_shift_mm);
    r.has_shape  = true;
    std::copy(std::begin(_shape), std::end(_shape), r.shape);
    r.heart = _heart_on ? 1 : 0;
    transmit(proto::encodeBodyState(_tx, sizeof(_tx), r, ++_seq, now));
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
    std::snprintf(rid, sizeof(rid), "body-%lu", static_cast<unsigned long>(++_ping_counter));
    transmit(proto::encodePing(_tx, sizeof(_tx), rid, ++_seq, now));
}

// ================================================================= other tasks

void App::postInput(const InputEvent& ev)
{
    if (_input && xQueueSend(_input, &ev, 0) != pdTRUE) {
        ESP_LOGW(TAG, "input queue full; event dropped");
    }
}

// LVGL task.
void App::onScreenEvent(lv_event_t* e)
{
    auto* self          = static_cast<App*>(lv_event_get_user_data(e));
    lv_indev_t* indev   = lv_indev_active();
    if (!indev) {
        return;
    }
    proto::TouchGesture gesture;
    switch (lv_event_get_code(e)) {
        case LV_EVENT_SHORT_CLICKED: gesture = proto::TouchGesture::Tap; break;
        case LV_EVENT_LONG_PRESSED:  gesture = proto::TouchGesture::LongPress; break;
        case LV_EVENT_GESTURE: {
            const lv_dir_t dir = lv_indev_get_gesture_dir(indev);
            if (dir == LV_DIR_LEFT) {
                gesture = proto::TouchGesture::SwipeLeft;
            } else if (dir == LV_DIR_RIGHT) {
                gesture = proto::TouchGesture::SwipeRight;
            } else {
                return;  // up/down swipes are not part of the protocol
            }
            break;
        }
        default:
            return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);  // already in rotated display coordinates
    // The region is resolved in the app task, which owns the current pose.
    InputEvent ev{InputEvent::Kind::Touch, static_cast<uint8_t>(gesture), 0, static_cast<int16_t>(p.x),
                  static_cast<int16_t>(p.y)};
    self->postInput(ev);
}

// LVGL task: frame timing (see App.h).
void App::onRefrStart(lv_event_t* e)
{
    auto* self           = static_cast<App*>(lv_event_get_user_data(e));
    self->_refr_t0_us    = esp_timer_get_time();
    self->_refr_rendered = false;
}

void App::onRenderStart(lv_event_t* e)
{
    static_cast<App*>(lv_event_get_user_data(e))->_refr_rendered = true;
}

void App::onRefrReady(lv_event_t* e)
{
    auto* self = static_cast<App*>(lv_event_get_user_data(e));
    if (!self->_refr_rendered) {
        return;  // nothing was invalid: not a frame
    }
    const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - self->_refr_t0_us);
    self->_frames.fetch_add(1);
    self->_frame_us_sum.fetch_add(us);
    uint32_t prev = self->_frame_us_max.load();
    while (us > prev && !self->_frame_us_max.compare_exchange_weak(prev, us)) {
    }
}

// Button timer task: post only, never block (a stalled handler would also
// stop key 0's restart hold from being detected).
void App::onTalkClick(void* ctx)
{
    static_cast<App*>(ctx)->postInput({InputEvent::Kind::Key, static_cast<uint8_t>(proto::ButtonKey::Talk),
                                       static_cast<uint8_t>(proto::ButtonAction::Click), -1, -1});
}

void App::onPrivacyClick(void* ctx)
{
    static_cast<App*>(ctx)->postInput({InputEvent::Kind::Key, static_cast<uint8_t>(proto::ButtonKey::Privacy),
                                       static_cast<uint8_t>(proto::ButtonAction::Click), -1, -1});
}

void App::onPrivacyLong(void* ctx)
{
    static_cast<App*>(ctx)->postInput({InputEvent::Kind::Key, static_cast<uint8_t>(proto::ButtonKey::Privacy),
                                       static_cast<uint8_t>(proto::ButtonAction::LongPress), -1, -1});
}

// httpd task.
size_t App::webStatus(char* buf, size_t cap)
{
    App& app = instance();
    Snapshot s;
    {
        std::lock_guard<std::mutex> lock(app._snap_mutex);
        s = app._snap;
    }
    JsonDocument doc;
    doc["version"]      = config::FIRMWARE_VERSION;
    doc["app_slot"]     = esp_ota_get_running_partition()->label;
    doc["built"]        = __DATE__ " " __TIME__;
    doc["board"]        = app._board_name;
    doc["device_id"]    = app._device_id;
    doc["network"]      = s.network;
    doc["pi_host"]      = s.pi_host;
    doc["pi_connected"] = s.pi_connected;
    doc["rtt_ms"]       = s.rtt_ms;
    doc["emotion"]      = s.emotion;
    doc["card_id"]      = s.card_id;
    doc["privacy"]      = s.privacy;
    doc["fps"]          = static_cast<int>(s.fps + 0.5f);
    doc["frame_ms_avg"] = static_cast<int>(s.frame_ms_avg * 10.0f + 0.5f) / 10.0;
    doc["frame_ms_max"] = static_cast<int>(s.frame_ms_max * 10.0f + 0.5f) / 10.0;
    doc["rotation"]     = s.rotation;
    doc["free_heap"]    = s.free_heap;
    doc["free_psram"]   = s.free_psram;
    doc["uptime_ms"]    = s.uptime_ms;
    doc["reset_reason"] = s.reset_reason;
    doc["ws_connects"]  = s.link.connects;
    doc["tx_dropped"]   = s.link.tx_dropped;
    doc["rx_dropped"]   = s.link.rx_dropped;
    const RadarBridgeStatus rs = app._radar.status();
    JsonObject radar   = doc["radar"].to<JsonObject>();
    radar["status"]    = ld2450::toString(rs.status);
    radar["hz"]        = static_cast<int>(rs.frame_rate_hz * 10.0f + 0.5f) / 10.0;
    radar["valid"]     = rs.stats.valid_frames;
    radar["invalid"]   = rs.stats.invalid_frames;
    radar["bytes"]     = rs.stats.bytes_received;
    radar["head"]      = rs.head_subscribed ? rs.head_id : "";
    radar["head_ip"]   = rs.head_subscribed ? rs.head_ip : "";
    radar["sent"]      = rs.sent;
    const AudioLinkStatus as = app._audio.status();
    JsonObject audio   = doc["audio"].to<JsonObject>();
    audio["connected"] = as.connected;
    audio["playing"]   = as.playing;
    audio["capturing"] = as.capturing;
    audio["volume"]    = as.volume;
    audio["volume_max"] = app._audio.volumeMax();
    audio["muted"]     = as.muted;
    audio["frames_in"] = as.frames_in;
    audio["underruns"] = as.underruns;
    audio["mic_frames"]  = as.mic_frames;
    audio["mic_dropped"] = as.mic_dropped;
    audio["mic_peak"]    = as.mic_peak;
    audio["barge_on"]    = as.barge_on;
    audio["barge_ins"]   = as.barge_ins;
    audio["echo_reduction_db"] = as.echo_reduction_db;
    doc["camera"]       = app._camera.sensor();
    doc["captures"]     = app._camera.captures();
    doc["camera_mode"]  = app._camera.mode();
    {
        char name[16];
        JsonArray sizes = doc["camera_sizes"].to<JsonArray>();
        for (int i = 0; i < app._camera.sizeCount(); ++i) {
            app._camera.sizeName(i, name, sizeof(name));
            sizes.add(name);
        }
        app._camera.sizeName(app._camera.currentSize(), name, sizeof(name));
        doc["camera_size"] = name;
    }
    doc["live_clients"] = app._camera.liveClients();
    doc["camera_locked"] = web_server_camera_locked();  // a key is set (never the key itself)
    doc["paired"]        = app._trust.paired();
    if (app._trust.pairing()) doc["pairing_code"] = app._trust.code();
    doc["auth"]          = web_server_auth_shared() ? "shared" : "local";
    {
        char fp[100];
        if (app._trust.caFingerprint(fp, sizeof(fp))) doc["ca_fingerprint"] = fp;
    }
    if (app._net_ok) {
        char url[48];
        std::snprintf(url, sizeof(url), "https://%s.local/", net_mgr_get_mdns_host());
        doc["url"] = url;
    }
    const size_t n = serializeJson(doc, buf, cap);
    return n < cap ? n : 0;
}

void App::webGetSettings(body_settings_t* out)
{
    App& app = instance();
    std::lock_guard<std::mutex> lock(app._settings_mutex);
    // A saved-but-not-yet-applied change wins, so a quick second edit builds on it.
    *out = app._pending_valid ? app._pending : app._settings;
}

// GET /api/camera.jpg, in the httpd task: a picture for the Pi (what is this? / scan).
int App::webCameraTake(int aim_s, const uint8_t** jpeg, size_t* len)
{
    const uint32_t aim_ms = static_cast<uint32_t>(aim_s < 0 ? 0 : aim_s > 5 ? 5 : aim_s) * 1000;
    switch (instance()._camera.take(jpeg, len, 5000 + aim_ms, aim_ms)) {
        case Camera::Result::Ok: return 200;
        case Camera::Result::Privacy: return 403;
        case Camera::Result::NoCamera:
        case Camera::Result::Busy: return 503;
        default: return 500;
    }
}

void App::webCameraDone() { instance()._camera.done(); }

// httpd task: the panel's frame buffer (the DPI panel keeps one, in PSRAM, in its own orientation),
// copied while LVGL is locked so no flush is half written into it.
int App::webScreenGrab(uint8_t* dst, size_t cap, int* w, int* h, int* rot, int* head_x)
{
    App& app = instance();
    constexpr int kW = 1024, kH = 600;  // the panel's own size; portrait is LVGL's software rotation
    esp_lcd_panel_handle_t panel = display_hw_get_panel();
    void* fb                     = nullptr;
    if (!app._display_ok || !panel || cap < static_cast<size_t>(kW) * kH * 2 ||
        esp_lcd_dpi_panel_get_frame_buffer(panel, 1, &fb) != ESP_OK || !fb) {
        return 503;
    }
    if (!lvgl_port_lock(1000)) return 504;
    std::memcpy(dst, fb, static_cast<size_t>(kW) * kH * 2);
    lvgl_port_unlock();
    *w   = kW;
    *h   = kH;
    *rot = (app._rotation / 90) & 3;
    // The neck's middle, in the upright picture: the real head sits above it (the Pi places the head's
    // screen there in the combined screenshot).
    *head_x = std::max<int>(1, app._layout.neck.x + app._layout.neck.w / 2);
    return 200;
}
void App::webForgetPi() { instance()._forget_pi.store(true); }

int App::webLiveBegin()
{
    switch (instance()._camera.liveBegin()) {
        case Camera::Result::Ok: return 200;
        case Camera::Result::Privacy: return 403;
        default: return 503;
    }
}

void App::webLiveEnd() { instance()._camera.liveEnd(); }

int App::webCameraSize(int w, int h) { return instance()._camera.setSize(w, h) ? 200 : 400; }

int App::webLiveFrame(uint8_t* dst, size_t cap, size_t* len, uint32_t* seq, uint32_t timeout_ms)
{
    return instance()._camera.liveFrame(dst, cap, len, seq, timeout_ms);
}

void App::webOtaProgress(int state, size_t got, size_t total)
{
    App& app = instance();
    app._ota_got.store(static_cast<uint32_t>(got));
    app._ota_total.store(static_cast<uint32_t>(total));
    app._ota_state.store(state);
}

void App::webSettingsChanged(const body_settings_t* s)
{
    App& app = instance();
    std::lock_guard<std::mutex> lock(app._settings_mutex);
    app._pending       = *s;
    app._pending_valid = true;
}
