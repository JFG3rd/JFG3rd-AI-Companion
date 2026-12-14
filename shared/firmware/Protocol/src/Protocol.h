// Pi <-> device WebSocket protocol, version 1. See /PROTOCOL.md.
//
// Shared by the StackChan head (CoreS3) and the body display (ESP32-P4).
// Pure C++ + ArduinoJson so it builds for both devices and the native test
// environment. Compatibility rules implemented here:
//   * unknown fields are ignored;
//   * unknown message types parse successfully as InType::Unknown (never an error);
//   * types reserved for later milestones parse as InType::Reserved.
#pragma once

#include <cstddef>
#include <cstdint>

namespace proto {

constexpr int kVersion        = 1;
constexpr int kMinVersion     = 1;  // oldest protocol this firmware can speak
constexpr int kMaxVersion     = 1;  // newest protocol this firmware can speak
constexpr size_t kMaxMessage  = 1024;
constexpr size_t kRequestIdLen = 40;
constexpr size_t kTypeNameLen  = 24;

// Card limits, identical to the Pi (protocol.py CARD_*). Lengths include the NUL.
constexpr size_t kCardIdLen      = 24;   // id: 1..23 characters
constexpr size_t kCardTitleLen   = 49;   // title: <= 48 bytes UTF-8
constexpr size_t kCardTextLen    = 481;  // text: <= 480 bytes UTF-8
constexpr uint32_t kCardTtlMaxS  = 3600;
constexpr float kDefaultIntensity = 0.7f;  // emotion without "intensity"

// ---------------------------------------------------------------- inbound (Pi -> device)

enum class InType : uint8_t {
    Unknown,
    Reserved,  // defined for a later milestone
    HelloAck,
    Ping,
    Pong,
    Look,
    Head,
    Auto,
    SelfTest,
    GetDiag,
    Emotion,       // every device
    Gesture,       // every device: an expressive movement (e.g. "tantrum"), played on top of the emotion
    FaceStyle,     // head (and body: skin colour): the face's look; read with parseFaceStyle()
    BodyStyle,     // body: figure, outfit and its colours; read with parseBodyStyle()
    DisplayShow,   // body only; the card itself is read with parseDisplayCard()
    DisplayClear,  // body only
    RadarCal,      // head: radar mounting calibration; read with parseRadarCal()
    Track,         // head: follow people on/off and where their faces are; read with parseTrack()
    Mouth,         // head: how far the mouth is open while the robot speaks (lip-sync), ~25 per second
    RadarView,     // body: marks on the live radar plot of a "radar" card; read with parseRadarView()
    ListenState,   // body (head later): what the listening is doing; read with parseListenState()
    TopTouch,      // head: the touch sensor on top's sensitivity; read with parseTopTouch()
    Privacy,       // body: the Pi asks for privacy on (a voice command); read with parsePrivacyRequest()
    Caption,       // body: a caption under the figure; read with parseCaption()
    Cost,          // body: what Claude has cost, for the status bar; read with parseCost()
    StatusBar,     // body: what the status bar shows, and the local time zone; read with parseStatusBar()
    Speech,        // head: the robot starts speaking, a new sentence starts, it stops (Inbound::speech)
    CameraKey,     // body: the key the camera routes require; read with parseCameraKey()
    Cert,          // head, body (M1.4): the device's certificate from the robot CA; parseCert()
    AuthConfig,    // head, body (M1.4): the one login of the three pages; parseAuthConfig()
    Face,          // head: a face the Pi found in the head camera (eye contact); parseFace()
    Still,         // head: hold still (no head motion at all) on/off, saved; parseStill() (2026-12-07)
};

// speech (Pi -> head): timed to the body's playback, like `mouth`.
enum class SpeechState : uint8_t { Start, Phrase, Stop };

// Appended values only: the order is shared with the face and body enums.
enum class Emotion : uint8_t { Neutral, Happy, Sad, Surprised, Curious, Thinking, Sleepy, Excited, Angry };
enum class Gesture : uint8_t { Tantrum, Thinking, Nod, Shake, Tilt, Recoil, LeanIn, LookAway };

enum class ParseResult : uint8_t {
    Ok,
    Malformed,    // not JSON / not an object
    MissingType,  // object without a string "type"
};

struct Inbound {
    InType type = InType::Unknown;
    bool valid  = true;  // false when a known type lacks required fields
    char type_name[kTypeNameLen]   = "";
    char request_id[kRequestIdLen] = "";  // empty when absent
    int v          = 0;
    uint32_t seq   = 0;
    uint32_t t_ms  = 0;

    // hello_ack
    bool accepted = false;
    int proto     = 0;
    bool pairing  = false;  // not accepted: "pairing" (M1.4), the CA is in "ca" (parsePairingCa())
    // pong
    uint32_t echo_t_ms = 0;
    // look: normalized gaze target, x -1 left .. +1 right, y -1 down .. +1 up
    float x = 0.0f;
    float y = 0.0f;
    // head: explicit pose in degrees; speed 0..1
    float yaw_deg   = 0.0f;
    float pitch_deg = 0.0f;
    float speed     = 0.5f;
    // emotion / gesture: valid only with a known name; intensity clamped to 0..1
    Emotion emotion   = Emotion::Neutral;
    Gesture gesture   = Gesture::Tantrum;
    float intensity   = kDefaultIntensity;
    bool has_valence  = false;
    float valence     = 0.0f;  // -1..1
    bool has_arousal  = false;
    float arousal     = 0.0f;  // 0..1
    // mouth: 0 closed .. 1 wide open (valid only with a number)
    float mouth_open = 0.0f;
    SpeechState speech = SpeechState::Stop;  // speech: start | phrase | stop
    // display_show / display_clear: optional card id (empty = none; display_clear then clears any card)
    char card_id[kCardIdLen] = "";

    bool hasRequestId() const { return request_id[0] != '\0'; }
};

ParseResult parse(const char* json, size_t len, Inbound& out);
const char* toString(InType t);
const char* toString(Emotion e);
bool emotionFromString(const char* name, Emotion& out);
const char* toString(Gesture g);
bool gestureFromString(const char* name, Gesture& out);

// display_show carries up to ~560 bytes of card, too much for Inbound (which the
// head also uses), so the body reads the card in a second pass.
// Text: information. Prompt: a question with up to kCardMaxActions buttons; a tap
// on one sends card_action (encodeCardAction) with the card id and the action id.
// Image: a card the Pi drew; the body fetches <path>?w=&h= from the Pi (w*h*2 bytes of RGB565).
enum class CardKind : uint8_t { Text, Prompt, Image };
constexpr size_t kCardPathLen = 48;  // "/card/" + an 8..40 character token

constexpr size_t kCardMaxActions    = 3;
constexpr size_t kCardActionIdLen   = 24;  // [a-z0-9_], <= 23 characters
constexpr size_t kCardActionLabelLen = 25; // <= 24 bytes UTF-8

struct CardAction {
    char id[kCardActionIdLen]       = "";
    char label[kCardActionLabelLen] = "";
};

struct DisplayCard {
    CardKind kind            = CardKind::Text;
    char id[kCardIdLen]      = "";
    char title[kCardTitleLen] = "";
    char text[kCardTextLen]  = "";
    uint32_t ttl_s           = 0;  // 0 = until cleared or replaced
    CardAction actions[kCardMaxActions];
    uint8_t action_count     = 0;  // Prompt: 1..kCardMaxActions; Text: 0
    bool radar               = false;  // show the live radar plot beside the card (radar calibration)
    char path[kCardPathLen]  = "";     // Image: where to fetch it on the Pi
    bool full                = false;  // Image: full screen
};

enum class CardResult : uint8_t {
    Ok,
    Malformed,    // not a display_show object
    Unsupported,  // card kind this firmware cannot draw -> ack error "unsupported_card"
    Invalid,      // missing text or a field out of range -> ack error "invalid_fields"
};

CardResult parseDisplayCard(const char* json, size_t len, DisplayCard& out);

// face_style: how the head's face looks. Every field is optional; only the
// ones present change (has_* tells which). Colours are 0xRRGGBB. The enums
// are appended-only: their order is shared with FaceEngine.
enum class FaceShape : uint8_t { Full, Oval, Round, Square, Helmet };
enum class HairStyle : uint8_t { None, Short, Bangs, Long, Bun, Spiky };
enum class NoseShape : uint8_t { None, Button, Dot, Triangle, Round, Natural };

struct FaceStyleUpdate {
    bool has_face       = false;  uint32_t face       = 0;  // the face (skin); the whole screen with shape "full"
    bool has_background = false;  uint32_t background = 0;  // around a shaped face
    bool has_eyes       = false;  uint32_t eyes       = 0;  // eye whites
    bool has_pupils     = false;  uint32_t pupils     = 0;
    bool has_features   = false;  uint32_t features   = 0;  // brows, nose, mouth
    bool has_hair_color = false;  uint32_t hair_color = 0;
    bool has_shape      = false;  FaceShape shape     = FaceShape::Full;
    bool has_hair       = false;  HairStyle hair      = HairStyle::None;
    bool has_brows      = false;  bool brows          = true;
    bool has_nose       = false;  NoseShape nose      = NoseShape::Button;
    bool has_lashes     = false;  bool lashes         = false;
    bool has_lips       = false;  uint32_t lips       = 0;  // mouth colour
    bool has_size       = false;  uint8_t size_pct    = 95; // the face's size on the screen, 60..100 % (both)
    bool has_width      = false;  uint8_t width_pct   = 95; // or width and height separately
    bool has_height     = false;  uint8_t height_pct  = 95;
    bool has_shell      = false;  uint32_t shell      = 0;  // shape "helmet": the head's shell ...
    bool has_accent     = false;  uint32_t accent     = 0;  // ... its stripe and ear bolts
    bool has_nose_size  = false;  uint16_t nose_size  = 100; // the nose's size, 50..250 %
    bool reset          = false;  // back to the defaults first, then apply the rest
};
// False (ack "invalid_fields") for anything malformed: a colour that is not
// "#RRGGBB", an unknown shape/hair/nose name, a non-boolean brows, or no field
// at all. Nothing is applied then. `nose` also accepts true (button) / false (none).
bool parseFaceStyle(const char* json, size_t len, FaceStyleUpdate& out);
constexpr int kNoseSizeMin = 50, kNoseSizeMax = 250;  // face_style nose_size, %
// body_style: the body display's figure and clothes. Optional fields as above.
enum class Figure : uint8_t { Neutral, Masculine, Feminine, Robot, Modern };
enum class Outfit : uint8_t { Pants, Skirt, Dress };
// The shirt with pants or a skirt (2026-12-14; a dress and the robots have none): plain (the classic look),
// a buttoned long-sleeve or short-sleeve shirt, a shirt with a tie in a colour that goes with it, a
// turtleneck sweater, a short-sleeve T-shirt.
enum class Shirt : uint8_t { Plain, LongSleeve, ShortSleeve, Tie, Turtleneck, TShirt };

struct BodyStyleUpdate {
    bool has_figure = false;  Figure figure = Figure::Neutral;
    bool has_outfit = false;  Outfit outfit = Outfit::Pants;
    bool has_shirt  = false;  Shirt shirt   = Shirt::Plain;
    bool has_top    = false;  uint32_t top    = 0;  // shirt / top of the dress
    bool has_bottom = false;  uint32_t bottom = 0;  // pants / skirt (a dress uses `top`)
    bool has_scale  = false;  uint8_t scale_pct = 95; // the figure's size around its neck, 70..110 %
    // Landscape: how far left of the arm-fit place the body sits, 0..40 mm (under the real head; the
    // body's own setting, not part of a look: a reset leaves it).
    bool has_shift  = false;  uint8_t shift_mm = 26;
    // The figure's proportions in % of the standard shape (2026-12-12): also the body's own
    // settings (the panel's sliders), kept through look resets. Order as kBodyShapeFields.
    bool has_shape[5] = {};   uint8_t shape[5] = {100, 100, 100, 100, 100};
    // The beating heart on the chest shown or not (2026-12-14): the body's own setting, kept through reset.
    bool has_heart  = false;  bool heart = true;
    bool reset      = false;
};
constexpr int kBodyShiftMaxMm = 40;
// body_style's proportion fields: their names, ranges (%) and index in BodyStyleUpdate::shape.
struct BodyShapeField {
    const char* name;
    uint8_t min_pct, max_pct;
};
enum BodyShapeIndex : uint8_t { kTorsoLength, kTorsoWidth, kLegLength, kLegWidth, kHipWidth, kBodyShapeCount };
constexpr BodyShapeField kBodyShapeFields[kBodyShapeCount] = {
    {"torso_length", 80, 120}, {"torso_width", 80, 120}, {"leg_length", 80, 120},
    {"leg_width", 70, 130},    {"hip_width", 80, 130}};
bool parseBodyStyle(const char* json, size_t len, BodyStyleUpdate& out);

// radar_cal: where the radar sits relative to the head, so targets can be
// turned into body coordinates (+x = the robot's right, +y = ahead, origin
// under the head's yaw axis): p = R(aim) * (x_sign * x, y) + offset.
// Optional fields as above; out-of-range values fail the whole message.
constexpr float kRadarCalAimMaxDeg      = 45.0f;
constexpr int32_t kRadarCalOffsetMaxMm  = 2000;
constexpr int32_t kRadarCalHeightMaxMm  = 2000;

struct RadarCalUpdate {
    bool has_x_sign    = false;  int8_t x_sign       = 1;     // +1 or -1
    bool has_aim_deg   = false;  float aim_deg       = 0.0f;  // radar turned toward the robot's left (+)
    bool has_offset_x  = false;  int16_t offset_x_mm = 0;     // radar position seen from the head: + = right
    bool has_offset_y  = false;  int16_t offset_y_mm = 0;     // + = in front of the head
    bool has_height    = false;  int16_t height_mm   = 0;     // radar below the head's eyes (+), for pitch later
    bool reset         = false;
};
bool parseRadarCal(const char* json, size_t len, RadarCalUpdate& out);

// track: whether the head follows people (radar attention), and how far above
// the robot's eyes their faces are (negative = below). Optional fields; saved.
constexpr int32_t kFaceRiseMaxMm = 1000;

struct TrackUpdate {
    bool has_enabled   = false;  bool enabled         = false;
    bool has_face_rise = false;  int16_t face_rise_mm = 0;
};
bool parseTrack(const char* json, size_t len, TrackUpdate& out);

// still (Pi -> head, 2026-12-07): {"on": true} holds the head where it is and refuses every movement
// (following, eye contact, gestures, speech beats, `head`, the self-test, the homing at start) until
// {"on": false}. The eyes still move. Saved on the head.
bool parseStill(const char* json, size_t len, bool& on);

// face (Pi -> head, no ack; eye contact, 2026-12-06): a face the Pi found in a frame of the head's live view.
// x, y: its centre, -1..1 from the image centre (x to the image's right, y down); size: its width as a share
// of the image width; yaw/pitch/ms: the stamp the head put on that frame (its pose and clock). seen == false:
// no face in the latest frame (the rest is then not read).
struct FaceUpdate {
    bool seen       = false;
    float x         = 0.0f;
    float y         = 0.0f;
    float size      = 0.0f;
    float score     = 0.0f;
    float yaw_deg   = 0.0f;
    float pitch_deg = 0.0f;
    uint32_t ms     = 0;
};
bool parseFace(const char* json, size_t len, FaceUpdate& out);

// radar_view (Pi -> body): what the Pi makes of the radar, drawn over the body's
// own live plot on a "radar" card. Raw sensor coordinates in mm. Each field is
// optional; a message replaces all marks (an absent field clears it).
constexpr size_t kRadarPathMax = 24;
struct RadarViewUpdate {
    int16_t path[kRadarPathMax][2] = {};  // the person's path so far
    uint8_t path_count = 0;
    bool has_you       = false;            // where the Pi thinks the person is now
    int16_t you[2]     = {};
    bool has_line      = false;            // a fitted line, from one end to the other
    int16_t line[2][2] = {};
};
bool parseRadarView(const char* json, size_t len, RadarViewUpdate& out);

// listen_state (Pi -> body): the listening service's state and mode, for the status bar.
enum class ListenActivity : uint8_t { Idle, Waiting, Listening, Thinking };
enum class ListenMode : uint8_t { Tap, Wake, Always };
constexpr size_t kListenPhraseLen = 25;  // 24 bytes + NUL
struct ListenStateUpdate {
    ListenActivity state = ListenActivity::Idle;
    ListenMode mode      = ListenMode::Tap;
    char phrase[kListenPhraseLen] = "";  // the wake phrase (mode wake), else empty
    int8_t small_talk = -1;  // Claude's small talk: 1 on, 0 off, -1 not said (the body's menu switch)
    int8_t muted      = -1;  // the body's speaker mute: 1 on, 0 off, -1 not said (the head shows a symbol)
    int8_t follow     = -1;  // the head follows people: 1 on, 0 off, -1 not said (no head; the body's menu switch)
    int8_t still      = -1;  // the head holds still: 1 on, 0 off, -1 not said (no head; the body's menu button)
};
bool parseListenState(const char* json, size_t len, ListenStateUpdate& out);

// top_touch (Pi -> head): the sensitivity of the touch sensor on top of the head, 1..16
// (1 = least sensitive). The head saves it and reports it in `state`.
constexpr int kTopTouchMin = 1;
constexpr int kTopTouchMax = 16;
bool parseTopTouch(const char* json, size_t len, int& sensitivity);

// privacy (Pi -> body): the Pi may switch privacy ON (a voice command), never off: that stays the
// body's red key. True only for {"on": true}.
bool parsePrivacyRequest(const char* json, size_t len);
// privacy (Pi -> head, acked; 2026-12-06): the body's privacy state, which the head follows (it closes its
// camera and shows a mark). Both values are valid; false if `on` is missing or not a bool.
bool parsePrivacyState(const char* json, size_t len, bool& on);

// camera_key (Pi -> body, acked): the key every camera route requires (header X-Camera-Key), 32
// lowercase hex digits. Copies it into out (kCameraKeyLen + 1); false if missing or malformed.
constexpr size_t kCameraKeyLen = 32;
bool parseCameraKey(const char* json, size_t len, char* out, size_t cap);

// ---------------------------------------------------------------- pairing and logins (M1.4)
// Certificates travel as base64 DER (a device message is at most kMaxMessage bytes).
constexpr size_t kDerMax = 1024;  // a certificate's DER (the robot's are ~450-550 bytes)

// hello_ack {accepted:false, error:"pairing", ca}: the robot CA (DER) to pin and to work out the
// pairing code with. False if missing or malformed.
bool parsePairingCa(const char* json, size_t len, uint8_t* der, size_t cap, size_t& der_len);

// cert {kind:"device", der}: the device's own certificate (its HTTPS page, its client certificate).
bool parseCert(const char* json, size_t len, uint8_t* der, size_t cap, size_t& der_len);

// auth_config: the login settings (hex as sent) and the three page addresses ("" when absent).
constexpr size_t kPeerUrlLen = 64;
struct AuthConfig {
    uint32_t gen = 0;
    char key[65]  = "";
    char salt[65] = "";
    uint32_t rounds = 0;
    char hash[65] = "";
    char peer_panel[kPeerUrlLen] = "";
    char peer_head[kPeerUrlLen]  = "";
    char peer_body[kPeerUrlLen]  = "";
    int64_t now = 0;  // the Pi's clock (Unix seconds), for a device whose clock is not set
};
bool parseAuthConfig(const char* json, size_t len, AuthConfig& out);

// base64 (standard alphabet, padding optional) -> bytes; false if malformed or too long.
bool base64Decode(const char* in, size_t in_len, uint8_t* out, size_t cap, size_t& out_len);
// bytes -> base64 with padding and a NUL; false if out is too small.
bool base64Encode(const uint8_t* in, size_t in_len, char* out, size_t cap);

// caption (Pi -> body): what the robot says, or what it heard ("you"), under the body figure.
// At most 200 bytes (longer is refused, never cut); empty clears; ttl_s 1..60 (default 8).
constexpr size_t kCaptionLen = 201;
struct CaptionUpdate {
    char text[kCaptionLen] = "";
    bool you               = false;
    bool comic             = false;  // style "comic": a speech bubble (robot) or a narration box (you)
    uint16_t ttl_s         = 8;
};
bool parseCaption(const char* json, size_t len, CaptionUpdate& out);

// cost (Pi -> body): what Claude has cost, for the status bar: a short text (e.g. "$18.40",
// at most 15 bytes; longer is refused; empty hides it) and a level: ok, near (amber), over (red).
constexpr size_t kCostLen = 16;
enum class CostLevel : uint8_t { Ok, Near, Over };
struct CostUpdate {
    char text[kCostLen] = "";
    CostLevel level     = CostLevel::Ok;
};
bool parseCost(const char* json, size_t len, CostUpdate& out);

// status_bar (Pi -> body, acked): what the body's status bar shows (a layout, also chosen in the body's
// menu) and the local time zone (a POSIX TZ string, for the clock). Both optional; at least one.
// The voice input mode beside the Talk button and Privacy (when on) are always shown.
enum class StatusLayout : uint8_t {
    Full,      // Wi-Fi, network name, address, Claude cost, Pi, round trip, fps
    Standard,  // Wi-Fi, Claude cost, Pi, round trip, fps
    Simple,    // Wi-Fi, Claude cost, Pi
    Clock,     // the time, Wi-Fi, Claude cost, Pi
    Network,   // Wi-Fi, network name, address, signal, Pi, round trip
    Minimal,   // nothing more
};
constexpr size_t kStatusLayouts = 6;
extern const char* const kStatusLayoutNames[kStatusLayouts];  // "full", "standard", ...
constexpr size_t kTzLen = 48;
struct StatusBarUpdate {
    int8_t layout = -1;   // StatusLayout, -1 = unchanged
    char tz[kTzLen] = "";  // "" = unchanged
};
bool parseStatusBar(const char* json, size_t len, StatusBarUpdate& out);

// "#RRGGBB" (case-insensitive) -> 0xRRGGBB.
bool parseHexColor(const char* s, uint32_t& out);
// Ack error string for a failed parseDisplayCard(), or nullptr for Ok.
const char* ackError(CardResult r);

// ---------------------------------------------------------------- outbound (device -> Pi)
// All encoders return the number of bytes written (excluding NUL), or 0 if
// the buffer was too small.

struct HelloInfo {
    const char* device_id        = "";
    const char* firmware         = "";
    const char* const* caps      = nullptr;
    size_t caps_count            = 0;
    const char* role             = nullptr;  // "head" | "body"; nullptr leaves it out (= head)
    const char* name             = nullptr;  // M1.4: the device's network name (its .local name)
    const char* csr              = nullptr;  // M1.4: base64 DER signing request (pairing); nullptr: none
};

struct TargetReport {
    bool valid             = false;
    int16_t x_mm           = 0;  // body frame (calibrated)
    int16_t y_mm           = 0;
    int16_t speed_cm_s     = 0;
    uint16_t resolution_mm = 0;
    int16_t raw_x_mm       = 0;  // as the sensor reports it (for calibrating); last, so older
    int16_t raw_y_mm       = 0;  // {valid, x, y, speed, res} initializers keep their meaning
};

struct PresenceReport {
    uint8_t count       = 0;
    int8_t active       = -1;  // slot index or -1
    bool provisional    = true;  // M1: nearest-target placeholder selection
    bool calibrated     = false; // a radar_cal has been saved on the head
    TargetReport targets[3];
};

struct RadarDiagReport {
    const char* status             = "NO_DATA";
    uint32_t bytes_received        = 0;
    uint32_t valid_frames          = 0;
    uint32_t invalid_frames        = 0;
    uint32_t resync_count          = 0;
    uint32_t last_frame_age_ms     = 0;  // UINT32_MAX when no frame yet
    float frame_rate_hz            = 0.0f;
    uint8_t detected_target_count  = 0;
};

struct LinkDiagReport {
    uint32_t ws_connects  = 0;
    int32_t rtt_ms        = -1;  // -1 = not measured yet
    uint32_t tx_dropped   = 0;
    uint32_t rx_dropped   = 0;
};

struct RadarCalReport {
    bool present        = false;  // false leaves "radar_cal" out of state
    bool calibrated     = false;
    int8_t x_sign       = 1;
    float aim_deg       = 0.0f;
    int16_t offset_x_mm = 0;
    int16_t offset_y_mm = 0;
    int16_t height_mm   = 0;
};

struct AttentionReport {
    bool present         = false;  // false leaves "attention" out of state
    bool enabled         = false;  // the `track` setting
    const char* state    = "no_target";
    bool has_target      = false;
    uint8_t track        = 0;
    int16_t x_mm         = 0;      // where the head attends to (body frame)
    int16_t y_mm         = 0;
    int16_t vx_mm_s      = 0;
    int16_t vy_mm_s      = 0;
    uint8_t tracks       = 0;
    uint8_t ghosts       = 0;      // learned ghost spots
    float yaw_deg        = 0.0f;   // the direction of attention
    float pitch_deg      = 0.0f;
    int16_t face_rise_mm = 0;
};

// The head's power (2026-12-06: it lost power twice while on a USB charger). Negative: not known.
struct PowerReport {
    bool present        = false;
    int32_t usb_mv      = -1;  // the CoreS3's USB-C input (AXP2101 VBUS)
    int32_t battery_mv  = -1;  // the CoreS3's own battery
    int32_t battery_pct = -1;
    int8_t charging     = -1;  // 1 charging, 0 not, -1 not known
    int32_t base_mv     = -1;  // the StackChan base's battery (INA226)
    int32_t base_ma     = 0;   // its current (positive: discharging; 270 mA on battery alone, 2026-12-06)
};

struct StateReport {
    const char* owner      = "AUTO_TRACK";
    bool tracking          = false;
    bool speaking          = false;
    bool selftest_active   = false;
    bool ota_active        = false;
    float head_yaw_deg     = 0.0f;
    float head_pitch_deg   = 0.0f;
    bool torque_enabled    = false;
    int32_t wifi_rssi      = 0;
    uint32_t uptime_ms     = 0;
    uint32_t free_heap     = 0;
    RadarCalReport radar_cal;
    AttentionReport attention;
    const char* idle       = nullptr;  // "awake" | "drowsy" | "asleep" | "waking"; nullptr leaves it out
    int8_t top_touch       = 0;        // the top touch sensor's sensitivity 1..16; 0 leaves it out
    PowerReport power;                 // present == false leaves it out
    int8_t privacy         = -1;       // 1 on, 0 off (as the Pi said), -1 not heard yet: left out
    bool eye_present       = false;    // eye contact (M9 slice 2): left out when false
    bool eye_active        = false;    // a fresh face near the radar target is steering
    float eye_yaw_deg      = 0.0f;     // the correction added to the radar direction
    float eye_pitch_deg    = 0.0f;
    int8_t still           = -1;       // 1 the head holds still (`still`), 0 it may move, -1 left out
};

enum class BodyScreen : uint8_t { Body, Card, Setup };
enum class BodyNet : uint8_t { None, Wifi, Eth, Ap };  // None leaves net, wifi_rssi and ip out

struct BodyStateReport {
    BodyScreen screen      = BodyScreen::Body;
    Emotion emotion        = Emotion::Neutral;
    const char* card_id    = nullptr;  // nullptr or "" leaves it out
    bool privacy           = false;
    float fps              = 0.0f;
    uint32_t free_heap     = 0;
    uint32_t free_psram    = 0;
    uint32_t uptime_ms     = 0;
    BodyNet net            = BodyNet::None;
    int32_t wifi_rssi      = 0;        // sent only with BodyNet::Wifi
    const char* ip         = nullptr;  // nullptr or "" leaves it out
    uint32_t touches       = 0;
    int8_t figure          = -1;       // proto::Figure of the body's look, -1 leaves "figure"/"scale" out
    uint8_t scale_pct      = 0;
    const char* reset_reason = nullptr;  // why the board last started (nullptr leaves it out)
    int8_t volume          = -1;       // speaker volume 0..100; -1 leaves "volume"/"muted" out
    int8_t volume_max      = -1;       // the codec's volume at 100 % (20..100; 2026-12-07); -1 leaves it out
    bool muted             = false;    // the body's speaker mute
    int8_t status_bar      = -1;       // StatusLayout of the status bar, -1 leaves it out
    int8_t shift_mm        = -1;       // the body's landscape position (body_style shift), -1 leaves it out
    bool has_shape         = false;    // the figure's proportions (body_style torso_length ...), in %
    uint8_t shape[5]       = {100, 100, 100, 100, 100};
    int8_t heart           = -1;       // the heart shown (1) or hidden (0, body_style heart), -1 leaves it out
    LinkDiagReport link;
};

enum class TouchGesture : uint8_t { Tap, LongPress, SwipeLeft, SwipeRight };
// Face: a poke on the head's screen (the head sends touch too; M4, 2026-12-05).
enum class TouchRegion : uint8_t { Heart, Torso, ArmLeft, ArmRight, Card, None, Face };
enum class ButtonKey : uint8_t { Talk, Privacy };
enum class ButtonAction : uint8_t { Click, LongPress };

size_t encodeHello(char* buf, size_t cap, const HelloInfo& info, uint32_t seq, uint32_t t_ms);
size_t encodePresence(char* buf, size_t cap, const PresenceReport& p, uint32_t seq, uint32_t t_ms);
size_t encodeState(char* buf, size_t cap, const StateReport& s, uint32_t seq, uint32_t t_ms);
size_t encodeDiag(char* buf, size_t cap, const RadarDiagReport& radar, const LinkDiagReport& link,
                  const char* request_id, uint32_t seq, uint32_t t_ms);
size_t encodePing(char* buf, size_t cap, const char* request_id, uint32_t seq, uint32_t t_ms);
size_t encodePong(char* buf, size_t cap, const char* request_id, uint32_t echo_t_ms, uint32_t seq, uint32_t t_ms);
size_t encodeAck(char* buf, size_t cap, const char* request_id, const char* for_type, bool ok, const char* error,
                 uint32_t seq, uint32_t t_ms);

// Body display (role "body").
size_t encodeBodyState(char* buf, size_t cap, const BodyStateReport& s, uint32_t seq, uint32_t t_ms);
// x/y in screen pixels; a negative value leaves the coordinates out.
size_t encodeTouch(char* buf, size_t cap, TouchGesture gesture, TouchRegion region, int32_t x, int32_t y,
                   uint32_t seq, uint32_t t_ms);
size_t encodeButton(char* buf, size_t cap, ButtonKey key, ButtonAction action, uint32_t seq, uint32_t t_ms);
size_t encodePrivacy(char* buf, size_t cap, bool on, uint32_t seq, uint32_t t_ms);
// A button on a prompt card was tapped.
size_t encodeCardAction(char* buf, size_t cap, const char* card_id, const char* action, uint32_t seq,
                        uint32_t t_ms);

}  // namespace proto
