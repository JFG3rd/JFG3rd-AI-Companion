// BodyLayout: where the torso, heart, arms, card and status bar go for a given
// screen size, and which body part a touch landed on.
//
// Works for both orientations, which are decided at bring-up: landscape
// 1024x600 (native) puts the card to the right of the body, portrait 600x1024
// puts it underneath. Pure C++ for the native tests.
#pragma once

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
    Rect status;           // top bar (StatusOverlay)
    Rect body_area;        // where the figure lives
    Rect torso;            // at rest (no breathing)
    Point shoulder_left;   // screen-left shoulder
    Point shoulder_right;
    int32_t arm_length = 0;
    int32_t arm_width  = 0;
    Point heart_center;
    int32_t heart_radius = 0;  // at rest (heart_scale 1)
    Rect card;
    Rect arm_hit_left;     // generous boxes covering each arm's whole swing
    Rect arm_hit_right;
};

BodyLayout makeLayout(int32_t width, int32_t height);

// Where an arm's hand is for a given angle (0 = straight down, 90 = outward).
// left = the screen-left arm, which swings toward smaller x.
Point armEnd(Point shoulder, float angle_deg, int32_t length, bool left);

// Priority: card (only while visible) > heart > torso > arms > none.
Region hitTest(const BodyLayout& l, int32_t x, int32_t y, bool card_visible);

}  // namespace body
