// BodyLayout: where the torso, heart, arms, cards and status bar go for a given
// screen size, and which body part a touch landed on.
//
// The body never moves: the StackChan head is mounted on it. It sits as high
// as possible (the neck touches the top edge, where the head is), on the left
// in landscape with the card to its right, and at the top in portrait with the
// card underneath. A text too long for that card is shown full screen instead,
// with the body hidden until the card goes (see cardFits()). The status bar is
// along the bottom. Pure C++ for the native tests.
#pragma once

#include <cstddef>
#include <cstdint>

namespace body {

struct Point {
    int32_t x = 0;
    int32_t y = 0;
};

struct Rect {
    int32_t x = 0;
    int32_t y = 0;
    int32_t w = 0;
    int32_t h = 0;
    bool contains(int32_t px, int32_t py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    int32_t right() const { return x + w; }
    int32_t bottom() const { return y + h; }
};

// Same members as proto::TouchRegion (checked in App.cpp).
enum class Region : uint8_t { Heart, Torso, ArmLeft, ArmRight, Card, None };

constexpr int32_t kStatusBarHeight = 36;

struct BodyLayout {
    int32_t width   = 0;
    int32_t height  = 0;
    bool portrait   = false;
    Rect status;           // bottom bar (StatusOverlay)
    Rect menu_button;      // "Menu" at the right end of the status bar: opens the body's own menu
    Rect talk_button;      // "Talk" just left of it: the same as the Talk keycap (listen to one sentence)
    Rect body_area;        // where the figure lives
    Rect neck;             // on top of the torso, touching the top edge: the head sits here
    Rect torso;            // shirt + hips, at rest (no breathing)
    Rect shirt;            // upper torso (breathes)
    Rect hips;             // lower torso: the top of the pants
    Rect belt;             // across the shirt/pants seam
    Rect leg_left;         // pants legs below the hips
    Rect leg_right;
    Rect shoe_left;
    Rect shoe_right;
    Point shoulder_left;   // screen-left shoulder
    Point shoulder_right;
    int32_t arm_length = 0;
    int32_t arm_width  = 0;
    Point heart_center;
    int32_t heart_radius = 0;  // at rest (heart_scale 1)
    Rect card;             // beside (landscape) or below (portrait) the body
    Rect card_full;        // everything above the status bar: long texts, body hidden
    Rect caption;          // captions: the most room they may take, bottom-aligned above the status bar
};

constexpr float kPxPerMm = 6.68f;  // the 7" 1024x600 panel
constexpr int32_t kDefaultShiftMm = 26;  // landscape: the body under the real head (user, 2026-12-03)
constexpr int32_t kLandscapeShiftLeft = 174;  // kDefaultShiftMm in pixels
constexpr int32_t kCaptionMaxH = 4 * 29 + 16;  // four lines of the 24 px font plus padding

inline int32_t shiftPx(int32_t mm) { return static_cast<int32_t>(static_cast<float>(mm) * kPxPerMm + 0.5f); }

// figure_scale (0.5..1.2) sizes the figure around its neck, which stays put
// under the real head; the card and the status bar don't change. shift_px moves the body left in
// landscape from where a horizontal left arm just fits (never so far that the torso leaves the screen).
// shape: the figure's proportions (the panel's sliders, 1.0 = the standard shape). The torso's and
// the legs' lengths add; only at the status bar (portrait: the card below) the legs give way.
struct BodyShape {
    float torso_length = 1.0f;  // 0.8..1.2
    float torso_width  = 1.0f;  // 0.8..1.2
    float leg_length   = 1.0f;  // 0.8..1.2
    float leg_width    = 1.0f;  // 0.7..1.3
};
BodyLayout makeLayout(int32_t width, int32_t height, float figure_scale = 1.0f,
                      int32_t shift_px = kLandscapeShiftLeft, const BodyShape& shape = {});

// Whether a card with this much text fits `card` (in the 24 px card font), or
// needs card_full. An estimate from average glyph size, deliberately
// pessimistic: a false "does not fit" costs a full-screen card, a false
// "fits" cuts text off.
bool cardFits(const Rect& card, size_t title_bytes, size_t text_bytes);

// Prompt cards (display_show card:"prompt") put up to kMaxPromptButtons big
// buttons in a row along the bottom of `card`; the card's text sits above them
// (kPromptButtonsHeight from the bottom). The same rects draw and hit-test.
constexpr int kMaxPromptButtons      = 3;
constexpr int32_t kPromptButtonH     = 72;  // a comfortable finger target
constexpr int32_t kPromptPad         = 20;  // the card's padding
constexpr int32_t kPromptGap         = 16;
constexpr int32_t kPromptButtonsHeight = kPromptButtonH + 2 * kPromptPad;
// Fills out[0..n-1]; returns n clamped to 0..kMaxPromptButtons.
int promptButtons(const Rect& card, int n, Rect out[kMaxPromptButtons]);
// Index of the button at (x, y), or -1.
int promptButtonAt(const Rect& card, int n, int32_t x, int32_t y);

// Whether a tap opens the menu: the Menu button, with slack above it (the bar
// is thin; fingers land a little high).
constexpr int32_t kMenuButtonW    = 150;
constexpr int32_t kTalkButtonW    = 130;
constexpr int32_t kButtonGap      = 8;
constexpr int32_t kMenuHitSlackUp = 40;
bool menuHit(const BodyLayout& l, int32_t x, int32_t y);
bool talkHit(const BodyLayout& l, int32_t x, int32_t y);  // the same slack

// Where an arm's hand is for a given angle (0 = straight down, 90 = outward).
// left = the screen-left arm, which swings toward smaller x.
Point armEnd(Point shoulder, float angle_deg, int32_t length, bool left);

// An arm with an elbow (2026-12-11): the upper arm is kUpperArmShare of
// `length`, the forearm the rest; the elbow angle turns the forearm on from the
// upper arm's direction (see BodyModel.h). A straight arm ends where armEnd() says.
constexpr float kUpperArmShare = 0.52f;
// The torso's width as a share of the width the arms and the neck are sized for.
constexpr float kTorsoSlim = 0.90f;
struct ArmJoints {
    Point elbow;
    Point hand;
};
ArmJoints armJoints(Point shoulder, float shoulder_deg, float elbow_deg, int32_t length, bool left);

// Priority: card (the rect on screen, or nullptr) > heart > torso (shirt,
// pants, legs, shoes) > arms > none. An arm (both segments) is hit within one
// arm width of where it is drawn right now.
Region hitTest(const BodyLayout& l, int32_t x, int32_t y, const Rect* card, float arm_left_deg,
               float arm_right_deg, float elbow_left_deg = 0.0f, float elbow_right_deg = 0.0f);

}  // namespace body
