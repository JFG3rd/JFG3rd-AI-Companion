// BodyView: draws body::Pose with LVGL — torso, neck, two arms with hands,
// and the glowing heart. Every call must hold the LVGL lock.
//
// Simple bold shapes, sized by BodyLayout for either orientation. The look is
// a BodyLook (set by the Pi's body_style, saved on the body): a figure
// (neutral, masculine, feminine: the waist and hip widths) and an outfit
// (pants with a belt; a skirt or a dress with the legs below in the skin
// colour), in a top and a bottom colour. Hands and neck follow the face's skin
// colour. The robot figure is a machine instead: boxy plating in the top
// colour, a chest panel with the heart as its glowing core, joints and legs in
// the bottom colour, grippers, knee joints and block feet; no outfit, no skin.
// The modern robot is a companion bot: a glossy egg in the top colour sitting on
// a round base, a collar with a drip and paddle arms in the bottom (accent)
// colour, the heart as a small indicator light. Updates are skipped when nothing moved by a whole pixel, so a
// resting body invalidates little more than the beating heart.
#pragma once

#include "BodyLayout.h"
#include "BodyModel.h"
#include "lvgl.h"

// Same order as proto::Figure / proto::Outfit (checked in App.cpp).
enum class Figure : uint8_t { Neutral, Masculine, Feminine, Robot, Modern };
enum class Outfit : uint8_t { Pants, Skirt, Dress };

struct BodyLook {
    Figure figure   = Figure::Neutral;
    Outfit outfit   = Outfit::Pants;
    uint32_t top    = 0x1E88E5;  // shirt, or the whole dress
    uint32_t bottom = 0x283593;  // pants or skirt
    uint8_t scale_pct = 95;      // the figure's size around its neck (70..110 %), to fit the real head
};

class BodyView {
public:
    // (Re)builds the figure on `screen`; call again after a look change.
    void create(lv_obj_t* screen, const body::BodyLayout& layout, const BodyLook& look, uint32_t skin);
    // Hide the whole figure (a full-screen card is shown).
    void setHidden(bool hidden);
    // Hands and neck in the face's skin colour (0xRRGGBB). A very dark colour
    // (the classic black face) keeps the light-grey robot hands: black hands
    // would vanish on the dark screen.
    void setSkin(uint32_t rgb);
    static constexpr uint32_t kRobotSkin = 0xDCE2EA;
    void update(const body::Pose& pose);

private:
    // A filled polygon with a bold outline, drawn by LVGL (rectangles cannot
    // taper, and the torso has a waist). Points are relative to the object.
    struct Poly {
        static constexpr int kMax = 24;
        lv_obj_t* obj = nullptr;
        lv_point_precise_t pts[kMax + 1];  // +1: the outline closes on the first point
        int n = 0;
        uint32_t fill = 0, edge = 0;
        int32_t edge_w = 0;
    };
    static void drawPoly(lv_event_t* e);
    lv_obj_t* makePoly(lv_obj_t* screen, Poly& p, uint32_t fill, uint32_t edge, int32_t edge_w);
    void setShirt(int32_t chest_w);
    float eggWidth(int32_t chest_w) const;  // the modern robot's egg
    float eggHeight() const;
    static void eggPoints(Poly& p, float W, float Hh);
    lv_obj_t* part(lv_obj_t* screen, const body::Rect& r, uint32_t color, int32_t radius, uint32_t edge,
                   int32_t edge_w);

    struct Arm {
        lv_obj_t* line = nullptr;
        lv_obj_t* hand = nullptr;
        lv_point_precise_t pts[2];
        int32_t last_x = INT32_MIN;
        int32_t last_y = INT32_MIN;
    };
    void updateArm(Arm& arm, body::Point shoulder, float angle_deg, bool left);

    body::BodyLayout _l;
    BodyLook _look;
    float _waist = 0.72f;        // waist and hip widths as shares of the chest (from the figure)
    float _hips_w = 0.90f;
    bool _robot = false;         // the robot figure
    bool _modern = false;        // the modern robot figure (egg on a base)
    float _heart_k = 1.0f;       // heart size (a small light on the modern robot)
    Poly _collar;                // the modern robot's collar band
    Poly _shade;                 // the modern robot's shaded side (it is turned ~15 degrees)
    body::Point _sh_left, _sh_right;  // where the arms attach (the layout's, or on the egg)
    int32_t _arm_len = 0;
    lv_obj_t* _lights[3] = {};   // the robot's status lights at the waist (they blink)
    uint8_t _lights_on = 0xFF;   // bit per light, as last drawn
    lv_obj_t* _neck  = nullptr;
    Poly _shirt;                 // breathes: the chest widens
    Poly _hips;                  // pants from the waist to the hips, or the skirt
    lv_obj_t* _heart = nullptr;
    lv_obj_t* _parts[16] = {};   // legs, shoes, soles, belt/sash, buckle, robot panels: static, hidden with the rest
    int _part_count = 0;
    lv_obj_t* _legs[2] = {};     // skin-coloured under a skirt or dress
    Arm _left;
    Arm _right;
    int32_t _torso_w = -1;
    int32_t _heart_d = -1;
    uint32_t _heart_rgb = 0xFFFFFFFF;
    int32_t _glow = -1;
};
