// App: wires the modules together and runs the cooperative main loop.
// Owns no hardware logic itself: radar, motion, networking and rendering live
// in their libraries; App only routes data between them at configured rates.
#pragma once

#include <Arduino.h>

#include "BlinkEngine.h"
#include "ExpressionMixer.h"
#include "EyeContact.h"
#include "FaceEngine.h"
#include "GazeController.h"
#include "HeadCamera.h"
#include "IdleBehaviour.h"
#include "Gestures.h"
#include "SpeechBehaviour.h"
#include "MotionController.h"
#include "Protocol.h"
#include "RadarCalibration.h"
#include "RadarTracker.h"
#include "ScreenTask.h"
#include "SpatialAttention.h"
#include "RateLimiter.h"
#include "StackChanHeadActuator.h"
#include <atomic>

#include "StatusView.h"
#include "DeviceTrust.h"
#include "WebPortal.h"
#include "WebSocketBridge.h"
#include "WifiStore.h"

class App {
public:
    App();
    void begin();
    void tick();

private:
    void handleNetworkEvents(uint32_t now);
    void handleInbound(const proto::Inbound& in, uint32_t now);
    void handleOta(uint32_t now);
    void sendHello(uint32_t now);
    void sendPresence(uint32_t now);
    void sendState(uint32_t now);
    void readPower();
    void sendDiag(uint32_t now, const char* request_id);
    void sendAck(const proto::Inbound& in, bool ok, const char* error, uint32_t now);
    void sendLinkPing(uint32_t now);
    void logRadar(uint32_t now);
    void renderStatus();
    void renderFace(uint32_t now, bool force);
    void applySpeech(face::FaceParams& p, uint32_t now);
    void applyMoodToLife();
    void updateIdle(uint32_t now);
    // Sleepy (the Pi's mood, or the idle drowsy/asleep): the head and the eyes hold still.
    bool sleepy() const { return _mixer.mood() == face::Mood::Sleepy; }
    void wakeUp(uint32_t now);         // a poke while sleepy: awake, surprised, no longer sleepy
    void startSurprise(uint32_t now);  // the wake-up look (WAKE_SURPRISE_MS)
    void updateListenFace(uint32_t now);
    void pollTouch(uint32_t now);
    void updateLeds(uint32_t now);
    void applyTopTouch(int sensitivity, bool save);
    void onSpeech(proto::SpeechState s, uint32_t now);
    // soft: the thinking turn, a speech beat or look aside; any other gesture takes over from it.
    bool playGesture(gestures::Gesture g, float intensity, uint32_t now, bool soft = false);
    void loadFaceStyle();
    void saveFaceStyle(const FaceStyle& st);
    void updateAttention(uint32_t now);
    void updateGaze(uint32_t now);
    void applyTrack(bool has_enabled, bool enabled, bool has_face_rise, int16_t face_rise_mm, uint32_t now);
    void portalStatus(JsonDocument& doc);
    const char* portalTrack(JsonObjectConst body);
    const char* portalHead(const char* action);
    void loadTrackSettings();
    void saveTrackSettings();
    proto::AttentionReport attentionReport() const;
    void loadRadarCal();
    void saveRadarCal();
    RadarCalibration radarCalDefaults() const;
    bool transmit(size_t len);

    proto::RadarDiagReport radarDiag() const;

    HardwareSerial _radar_port;
    RadarTracker _radar;
    StackChanHeadActuator _actuator;
    MotionController _motion;
    GazeController _gaze;
    WifiStore _wifi;  // the saved networks: before _bridge and _portal, which use it
    WebSocketBridge _bridge;
    WebPortal _portal;
    DeviceTrust _trust;                   // M1.4: key, pinned CA, certificate, pairing
    std::atomic<bool> _forget_pi{false};  // set from the portal (main loop), taken in tick()
    void applyTrust();                    // the credentials to the link, the certificate to HTTPS
    StatusView _view;
    FaceEngine _face;
    ScreenTask _screen;           // draws the face and the status screen on the other core
    FaceStyle _face_style;        // the style in use (the screen task applies it)
    proto::ListenStateUpdate _listen;  // the Pi's listening (listen_state): the LEDs go green while it listens
    proto::ListenActivity _listen_face = proto::ListenActivity::Idle;  // what the face last showed
    uint32_t _listen_at   = 0;         // when it last said; quiet for 15 s = not listening
    int64_t _led_color    = -1;        // the colour last written to the LEDs (-1 = none yet)
    uint32_t _last_top_tap_ms = 0;     // the touch sensor on top: taps closer than 0.8 s are one
    uint32_t _top_pressed_ms  = 0;     // when the current touch on top began (0 = none)
    uint8_t _top_zones        = 0;     // zones the current touch reached (bit 0 front, 1 middle, 2 back)
    int _top_touch            = 0;     // its sensitivity 1..16 (saved; applyTopTouch)
    RadarCalibration _radar_cal;  // sensor -> body coordinates (radar_cal from the Pi, saved in NVS)
    attention::SpatialAttention _attention;  // who to look at (fed once per radar frame)
    face::ExpressionMixer _mixer;
    face::BlinkEngine _blink;
    gestures::SpeechBehaviour _speech_beh;  // beats and blinks while the robot speaks (slice E)
    Keyframe _beat_frames[4];
    face::IdleGaze _idle_gaze;
    face::IdleBehaviour _idle;           // drowsy / asleep / waking when nobody interacts
    face::Mood _pi_mood   = face::Mood::Neutral;  // the mood the Pi last set (restored after waking)
    float _pi_intensity   = 0.7f;
    uint32_t _wake_until_ms = 0;  // the wake-up surprise ends (0 = none)
    // Lip-sync (`mouth` from the Pi): the last level, when it came, the smoothed mouth.
    float _mouth_target       = 0.0f;
    uint32_t _mouth_at        = 0;
    float _mouth              = 0.0f;
    uint32_t _mouth_render_ms = 0;
    attention::State _idle_seen = attention::State::NoTarget;  // attention state at the last idle update
    Keyframe _gesture_frames[gestures::kMaxFrames];
    gestures::Gesture _gesture_kind = gestures::Gesture::Thinking;  // the one playing (or last played)
    bool _gesture_soft              = false;  // it may be cut short by another (playGesture)
    int _gesture_side               = 1;      // tilt and look_away alternate sides

    RateLimiter _rate_radar_read;
    RateLimiter _rate_radar_process;
    RateLimiter _rate_presence_occupied;
    RateLimiter _rate_presence_empty;
    RateLimiter _rate_gaze;
    RateLimiter _rate_display;
    RateLimiter _rate_ws_telemetry;
    RateLimiter _rate_link_ping;
    RateLimiter _rate_power;
    proto::PowerReport _power;  // the last reading (readPower), for state and /api/status
    HeadCamera _camera;         // the GC0308 in the face (2026-12-06)
    eyecontact::EyeContact _eye;  // faces from the Pi fine-tune the aim (M9 slice 2)
    int _selftest_runs_seen = 0;  // self-tests already logged
    uint32_t _int_min_now   = UINT32_MAX;  // internal RAM low-water mark, this 10 s window
    uint32_t _int_min_last  = 0;           // ... and the last finished one
    uint32_t _int_window_at = 0;
    uint32_t _eye_at = 0;         // the last gaze update with eye contact (for dt)
    int8_t _privacy = -1;       // the body's privacy as the Pi said on this session: 1, 0, -1 not heard
    bool _cam_link  = false;    // the trusted Pi link, as the camera last saw it
    RateLimiter _rate_radar_log;
    RateLimiter _rate_face;
    RateLimiter _rate_touch;

    char _device_id[24] = "";
    char _tx[proto::kMaxMessage];
    char _rx[proto::kMaxMessage];
    uint32_t _seq = 0;

    bool _session          = false;  // hello_ack accepted
    bool _ota_active       = false;
    int32_t _rtt_ms        = -1;
    uint32_t _ping_counter = 0;
    uint32_t _unknown_msgs = 0;
    uint32_t _last_unknown_log_ms = 0;
    // The face is the default screen; a tap shows the status screen for a while.
    uint32_t _status_until_ms = 0;
    bool _status_shown        = false;
    uint32_t _loop_us_max     = 0;  // slowest main-loop pass since the last log
    uint32_t _runlog_ms = 0;  // the last RunLog breadcrumb
    // Following people (the `track` setting, saved in NVS). Off until switched on.
    bool _track_enabled       = false;
    int16_t _face_rise_mm     = 0;      // set from Config / NVS in loadTrackSettings()
    uint32_t _radar_frames_fed = 0;     // radar frames already given to the attention
    MotionOwner _gaze_owner   = MotionOwner::AutoTrack;  // owner at the last gaze update
    bool _head_tracked        = false;  // tracking moved the head (ease it back when everyone left)
    uint32_t _manual_at       = 0;      // last look/head command: manual control expires (MANUAL_RELEASE_MS)
    bool _eyes_steered        = false;  // the gaze model drives the eyes (else idle glances)
    float _eye_x = 0.0f, _eye_y = 0.0f;
};
