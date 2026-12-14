// App: the body display's application task.
//
// One FreeRTOS task runs a non-blocking tick (every APP_TICK_MS): Wi-Fi state
// -> LEDs and the Pi link, inbound protocol messages, keycap and touch events,
// the body model, rendering, telemetry. Nothing in the tick waits on the
// network: PiLink owns the sockets in its own task, and rendering takes the
// LVGL lock with a timeout (a skipped frame, never a stall). The body keeps
// breathing with no Pi, no Wi-Fi and even no display.
//
// Other tasks only post to the app:
//   LVGL task      touch events      -> _input queue
//   button task    keycap events     -> _input queue
//   httpd task     settings changes  -> _pending (mutex)
//                  /api/status       <- _snap (mutex)
//                  firmware upload   -> _ota_state/_ota_got/_ota_total (atomics)
//   LVGL task      menu controls     -> MenuView (under the LVGL lock), taken in render()
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>
#include <cstdint>
#include <mutex>

#include "BodyLayout.h"
#include "BodyModel.h"
#include "AudioLink.h"
#include "Camera.h"
#include "BodyView.h"
#include "CardModel.h"
#include "CaptionView.h"
#include "CardFetcher.h"
#include "CardView.h"
#include "MenuView.h"
#include "OtaView.h"
#include "RadarPlot.h"
#include "PiLink.h"
#include "RadarBridge.h"
#include "Protocol.h"
#include "RateLimiter.h"
#include "StatusLeds.h"
#include "StatusOverlay.h"
#include "DeviceTrust.h"
#include "lvgl.h"
#include "settings_mgr.h"

class App {
public:
    static App& instance();
    // Called once from app_main: brings everything up and starts the task.
    void begin();

private:
    App() = default;

    struct InputEvent {
        enum class Kind : uint8_t { Touch, Key } kind;
        uint8_t a;  // Touch: proto::TouchGesture   Key: proto::ButtonKey
        uint8_t b;  // Touch: unused (hit-tested in the app task)   Key: proto::ButtonAction
        int16_t x;
        int16_t y;
    };

    // Copy of the state /api/status reports, refreshed by the app task.
    struct Snapshot {
        char network[96]   = "";
        char pi_host[64]   = "";
        bool pi_connected  = false;
        int32_t rtt_ms     = -1;
        const char* emotion = "neutral";
        char card_id[proto::kCardIdLen] = "";
        bool privacy       = false;
        float fps          = 0.0f;
        float frame_ms_avg = 0.0f;
        float frame_ms_max = 0.0f;
        uint16_t rotation  = 0;
        uint32_t free_heap = 0;
        uint32_t free_psram = 0;
        uint32_t uptime_ms = 0;
        const char* reset_reason = "unknown";
        PiLinkStatus link;
    };

    // --- boot ---
    void initSettings();
    void initDisplay();
    void buildUi();
    void initKeys();
    void initNetwork();

    // --- app task ---
    static void taskEntry(void* arg);
    void tick(uint32_t now);
    void applyPendingSettings();
    void pollNetwork(uint32_t now);
    void pollLink(uint32_t now);
    void handleInbound(const proto::Inbound& in, size_t len, uint32_t now);
    void pollInput(uint32_t now);
    void render(uint32_t now);
    bool handlePromptTap(int32_t x, int32_t y, uint32_t now);
    const body::Rect& cardRect() const;
    void openMenu(uint32_t now);
    void fillMenu(MenuInfo& m, uint32_t now);
    void applyMenu(const MenuChanges& c, uint32_t now);
    void setPrivacy(bool on, uint32_t now);
    void pollOta(uint32_t now);
    void savePending(uint32_t now);
    void updateLeds();
    void updateSnapshot(uint32_t now);
    body::LinkState linkState() const;

    bool transmit(size_t len);
    void sendHello(uint32_t now);
    void setStatusLayout(uint8_t layout);
    void releaseCardPixels();  // LVGL lock held
    bool dismissImageCard(int32_t x, int32_t y, uint32_t now);  // saved; shown from the next status update
    void sendBodyState(uint32_t now);
    void sendAck(const proto::Inbound& in, bool ok, const char* error, uint32_t now);
    void sendLinkPing(uint32_t now);

    // --- other tasks ---
    static void onScreenEvent(lv_event_t* e);   // LVGL task
    static void onRefrStart(lv_event_t* e);     // LVGL task
    static void onRenderStart(lv_event_t* e);   // LVGL task
    static void onRefrReady(lv_event_t* e);     // LVGL task
    static void onTalkClick(void* ctx);         // button timer task
    static void onPrivacyClick(void* ctx);
    static void onPrivacyLong(void* ctx);
    static size_t webStatus(char* buf, size_t cap);                 // httpd task
    static void webGetSettings(body_settings_t* out);
    static void webSettingsChanged(const body_settings_t* s);
    static void webOtaProgress(int state, size_t got, size_t total);
    static int webCameraTake(int aim_s, const uint8_t** jpeg, size_t* len);
    static void webCameraDone();
    static int webLiveBegin();
    static void webLiveEnd();
    static int webCameraSize(int w, int h);
    static int webLiveFrame(uint8_t* dst, size_t cap, size_t* len, uint32_t* seq, uint32_t timeout_ms);
    static void webForgetPi();
    static int webScreenGrab(uint8_t* dst, size_t cap, int* w, int* h, int* rot, int* head_x);
    void applyTrust();                 // the credentials to the links, the certificate to HTTPS
    void showPairing(uint32_t now);    // the pairing code under the figure
    void postInput(const InputEvent& ev);

    // Devices and subsystems
    PiLink _link;
    DeviceTrust _trust;                      // M1.4: key, pinned CA, certificate, pairing
    std::atomic<bool> _forget_pi{false};  // set by the httpd task, taken by the app task
    uint32_t _mute_requests_seen = 0;  // AudioLink::muteRequests() last applied
    Camera _camera;     // the body camera: photos, the viewfinder, the browser's live view
    bool _viewfinder_on  = false;  // the viewfinder fills the card beside the body
    int _countdown_shown = -1;
    AudioLink _audio;   // the voice: speech from the Pi to the speaker, the mic to the Pi
    RadarBridge _radar;
    body::BodyModel _model;
    body::CardModel _card;
    body::BodyLayout _layout;
    BodyView _body_view;
    CardView _card_view;
    CaptionView _captions;            // under the figure: what the robot says and what it heard
    proto::CaptionUpdate _caption;    // the latest caption from the Pi
    uint32_t _caption_until = 0;      // shown until then (0 = none)
    bool _caption_dirty     = false;
    bool _caption_visible   = false;
    StatusOverlay _overlay;
    MenuView _menu;      // on the top layer: survives a figure rebuild
    OtaView _ota_view;   // on the top layer, above the menu
    RadarPlot _card_plot;  // beside a "radar" card (the radar calibration)
    body::Rect _radar_plot_rect;  // a radar card: the plot on one half of the screen,
    body::Rect _radar_card_rect;  // the card on the other
    proto::RadarViewUpdate _radar_marks;  // the Pi's marks on that plot (radar_view)
    bool _marks_dirty = false;
    proto::ListenStateUpdate _listen;  // the Pi's listening (listen_state), for the status bar
    uint32_t _listen_at = 0;           // when it last said; quiet for long = not shown
    proto::CostUpdate _cost;           // what Claude has cost (cost), for the status bar
    uint32_t _cost_at = 0;             // when the Pi last said; quiet for long = not shown
    int8_t _small_talk = -1;           // Claude's small talk as the Pi said (listen_state), -1 unknown
    int8_t _follow     = -1;           // the head follows people, as the Pi said (listen_state), -1 unknown
    uint32_t _follow_set_at = 0;       // the menu's switch was touched: the Pi's word waits a moment
    int8_t _still      = -1;           // the head holds still, as the Pi said (listen_state), -1 unknown
    uint32_t _still_set_at = 0;        // the same for the menu's Head still button
    uint8_t _shift_mm = body::kDefaultShiftMm;  // landscape: the body this far left (NVS "shift"; the panel)
    // The figure's proportions in % (proto::kBodyShapeFields order; NVS "shape"; the panel's sliders).
    uint8_t _shape[proto::kBodyShapeCount] = {100, 100, 100, 100, 100};
    uint8_t _status_layout = 0;        // proto::StatusLayout (NVS "status_view"; the menu or the Pi)
    char _tz[proto::kTzLen] = "";      // the local time zone from the Pi (NVS "tz"), for the clock
    lv_display_t* _disp = nullptr;
    bool _display_ok    = false;
    bool _net_ok        = false;
    bool _ota_probation = false;  // running a fresh OTA image not yet confirmed
    QueueHandle_t _input = nullptr;

    // Settings: the saved values, plus a change posted by the web console.
    // _rotation is what the display actually runs with (set at boot).
    std::mutex _settings_mutex;
    body_settings_t _settings{};
    uint16_t _rotation = 0;
    body_settings_t _pending{};
    bool _pending_valid = false;

    std::mutex _snap_mutex;
    Snapshot _snap;

    // Link / protocol
    char _device_id[16] = "";
    char _board_name[24] = "";
    char _rx[proto::kMaxMessage + 1];
    char _tx[proto::kMaxMessage];
    uint32_t _seq = 0;
    bool _session = false;
    int32_t _rtt_ms = -1;
    uint32_t _ping_counter = 0;
    uint32_t _unknown_msgs = 0;
    uint32_t _last_unknown_log_ms = 0;
    uint32_t _touches = 0;
    uint32_t _wake_until_ms = 0;  // a poke woke the sleepy body: the surprise ends (0 = none)

    // Body state
    bool _privacy = false;
    bool _audio_ok = false;          // the speaker works: volume and mute go into body_state
    bool _muted   = false;           // speaker mute, the body's own switch (saved)
    bool _menu_open = false;         // wanted; render() shows or hides the view
    uint32_t _menu_used_ms = 0;      // last opened or touched: closes after MENU_IDLE_CLOSE_MS
    uint32_t _volume_save_ms = 0;    // a volume set on the menu is saved then (0 = nothing to save)
    uint32_t _settings_save_ms = 0;  // the same for the brightness

    // Firmware upload, reported by the httpd task (WEB_OTA_*; -1 = none).
    std::atomic<int> _ota_state{-1};
    std::atomic<uint32_t> _ota_got{0};
    std::atomic<uint32_t> _ota_total{0};
    int _ota_seen = -1;              // the state the app last acted on
    uint32_t _ota_failed_ms = 0;
    proto::DisplayCard _card_content;
    bool _card_dirty = false;                  // card shown or hidden since the last frame
    bool _card_full  = false;                  // the shown card needed the whole screen (prompts always do)
    CardFetcher _fetcher;                      // image cards: the Pi's drawing, fetched in its own task
    uint32_t _card_fetch_id = 0;               // the download the shown image card waits for (0 none)
    uint8_t* _card_pixels   = nullptr;         // its pixels (PSRAM), freed under the LVGL lock
    int32_t _card_px_w = 0, _card_px_h = 0;
    bool _card_failed  = false;                // the download failed: say so on the card
    bool _card_release = false;                // free the pixels at the next frame (a new card came)
    int _pressed_button = -1;                  // prompt button shown as tapped until the next card
    uint32_t _skin   = BodyView::kRobotSkin;   // hands and neck (face_style "face")
    bool _skin_dirty = false;
    BodyLook _look;                            // body_style: figure, outfit, shirt, colours
    bool _heart_on = true;                     // body_style heart: the heart on the chest shown (NVS "heart")
    bool _look_dirty = false;                  // rebuild the figure
    uint32_t _background = kDefaultBackground; // face_style "background": the screen behind the body
    bool _background_dirty = false;
    bool _ui_events_added = false;
    const char* _reset_reason = "unknown";     // why the board last started (body_state, console)
    static constexpr uint32_t kDefaultBackground = 0x0E1216;
    body::LinkState _link_state = body::LinkState::Offline;
    char _net_line[96] = "";
    body::LinkState _led_state  = body::LinkState::Offline;
    bool _led_privacy = false;
    bool _leds_valid  = false;
    uint32_t _led_written_ms = 0;
    int _key_level[2] = {-1, -1};  // raw switch levels, logged on change (diagnostics)
    void pollKeyLevels();

    // fps: frames counted in the LVGL task, turned into a rate once a second.
    // A frame is a refresh cycle that drew something; its time runs from the
    // start of the refresh to the end of the flush, so 1000 / avg is the
    // frame rate the display could sustain if every frame changed.
    std::atomic<uint32_t> _frames{0};
    std::atomic<uint32_t> _frame_us_sum{0};
    std::atomic<uint32_t> _frame_us_max{0};
    int64_t _refr_t0_us  = 0;      // LVGL task only
    bool _refr_rendered  = false;  // LVGL task only
    uint32_t _fps_window_ms = 0;
    float _fps = 0.0f;
    float _frame_ms_avg = 0.0f;
    float _frame_ms_max = 0.0f;
    uint32_t _perf_log_ms = 0;

    RateLimiter _render_rate{0.0f};
    RateLimiter _status_rate{0.0f};
    RateLimiter _net_rate{0.0f};
    RateLimiter _body_state_rate{0.0f};
    RateLimiter _snapshot_rate{0.0f};
    RateLimiter _touch_rate{0.0f};
    RateLimiter _plot_rate{0.0f};
    uint32_t _last_ping_ms = 0;
};
