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

// Same order as proto::Figure / proto::Outfit / proto::Shirt (checked in App.cpp).
enum class Figure : uint8_t { Neutral, Masculine, Feminine, Robot, Modern };
enum class Outfit : uint8_t { Pants, Skirt, Dress };
// The shirt over pants or a skirt (2026-12-14): plain (the classic look), buttoned long or short sleeves
// (a collar and a button placket), a shirt with a tie in a colour that goes with the top, a turtleneck
// sweater (a rolled collar up the neck, long sleeves), a T-shirt (a round neckline, short sleeves). A dress
// and the robots have none.
enum class Shirt : uint8_t { Plain, LongSleeve, ShortSleeve, Tie, Turtleneck, TShirt };

struct BodyLook {
    Figure figure   = Figure::Neutral;
    Outfit outfit   = Outfit::Pants;
    uint32_t top    = 0x1E88E5;  // shirt, or the whole dress
    uint32_t bottom = 0x283593;  // pants or skirt
    uint8_t scale_pct = 95;      // the figure's size around its neck (70..110 %), to fit the real head
    Shirt shirt     = Shirt::Plain;  // in the struct's padding: a look saved before it loads as it was
};

class BodyView {
public:
    // (Re)builds the figure on `screen`; call again after a look change.
    // hip_width: the panel's hip slider (0.8..1.3 of the figure's own hips).
    void create(lv_obj_t* screen, const body::BodyLayout& layout, const BodyLook& look, uint32_t skin,
                float hip_width = 1.0f);
    // Hide the whole figure (a full-screen card is shown).
    void setHidden(bool hidden);
    // The beating heart shown or not (the panel's switch, 2026-12-14); kept through rebuilds.
    void setHeartShown(bool shown);
    // Hands and neck in the face's skin colour (0xRRGGBB). A very dark colour
    // (the classic black face) keeps the light-grey robot hands: black hands
    // would vanish on the dark screen.
    void setSkin(uint32_t rgb);
    static constexpr uint32_t kRobotSkin = 0xDCE2EA;
    void update(const body::Pose& pose);

private:
    // A filled polygon with a bold outline, drawn by LVGL (rectangles cannot
    // taper, and the torso has a waist). Points are relative to the object.
    template <int N>
    struct PolyN {
        static constexpr int kMax = N;
        lv_obj_t* obj = nullptr;
        lv_point_precise_t pts[kMax + 1];  // +1: the outline closes on the first point
        int n = 0;
        uint32_t fill = 0, edge = 0;
        int32_t edge_w = 0;
        uint32_t open = 0;  // outline edges left out: bit i = pts[i] to pts[i+1]
    };
    using Poly     = PolyN<24>;
    template <class P>
    static void drawPoly(lv_event_t* e);
    template <class P>
    lv_obj_t* makePoly(lv_obj_t* screen, P& p, uint32_t fill, uint32_t edge, int32_t edge_w);
    void setShirt(int32_t chest_w);
    float eggWidth(int32_t chest_w) const;  // the modern robot's egg
    float eggHeight() const;
    static void eggPoints(Poly& p, float W, float Hh);
    lv_obj_t* part(lv_obj_t* screen, const body::Rect& r, uint32_t color, int32_t radius, uint32_t edge,
                   int32_t edge_w);

    // An arm: the upper arm behind the shirt (whose outline leaves the shoulders
    // open, so the sleeve grows out of the shoulder; 2026-12-12), the forearm and
    // the hand in front of the body (a hand on the
    // chin, fists on the hips, a forearm across the belly show over the torso).
    // The hand is shaped and turns with the forearm: a mitten with a thumb, a
    // two-finger gripper on the robot, a paddle end on the modern robot (lines, cheap to redraw).
    struct Arm {
        lv_obj_t* line = nullptr;  // the upper arm
        lv_obj_t* sleeve = nullptr;  // a short sleeve over the (bare) upper arm
        lv_point_precise_t spts[2];
        lv_obj_t* fore = nullptr;  // the forearm
        lv_obj_t* hand[3] = {};    // lines, back to front: the palm last (on top)
        lv_point_precise_t hpts[3][2];
        int32_t hand_w[3] = {};
        int hand_n = 0;
        lv_point_precise_t pts[2];
        lv_point_precise_t fpts[2];
        body::Point last_s{INT32_MIN, INT32_MIN};
        body::Point last_e{INT32_MIN, INT32_MIN};
        body::Point last_h{INT32_MIN, INT32_MIN};
        body::Point drawn_h{INT32_MIN / 2, INT32_MIN / 2};  // where the hand was last drawn
        int32_t last_a = INT32_MIN;  // the forearm's angle as drawn, in 4 degree steps
    };
    lv_obj_t* makeArmLine(lv_obj_t* screen, uint32_t color);
    void makeHand(lv_obj_t* screen, Arm& arm);
    void placeHand(Arm& arm, body::Point at, float fore_deg, bool left);
    float handScale() const;
    void setSegment(lv_obj_t* line, lv_point_precise_t* pts, body::Point a, body::Point b, int32_t width = 0);
    void updateArm(Arm& arm, body::Point shoulder, float shoulder_deg, float elbow_deg, bool left);
    // The upper body's parts, moved together when it dips (body_dy_px).
    void markUpper(lv_obj_t* o)
    {
        if (o && _upper_count < static_cast<int>(sizeof(_upper) / sizeof(_upper[0]))) _upper[_upper_count++] = o;
    }
    lv_obj_t* _upper[40] = {};
    int _upper_count = 0;
    int32_t _dy = 0;           // the dip as drawn
    int32_t _arm_w = 0;        // the arm lines' width

    body::BodyLayout _l;
    BodyLook _look;
    float _waist = 0.72f;        // waist and hip widths as shares of the chest (from the figure)
    float _hips_w = 0.90f;
    bool _robot = false;         // the robot figure
    bool _modern = false;        // the modern robot figure (egg on a base)
    float _heart_k = 1.0f;       // heart size (a small light on the modern robot)
    Poly _collar;                // the modern robot's collar band
    // The shirt's details (2026-12-14): the collar's wings, the tie's knot and blade, the T-shirt's neckline.
    PolyN<4> _wing[2];
    PolyN<4> _knot;
    PolyN<6> _tie;
    lv_obj_t* _neckline = nullptr;
    lv_obj_t* _details[8] = {};  // the polygons and the neckline above, hidden with the rest
    int _detail_count = 0;
    bool _short_sleeves = false;
    bool _heart_on = true;
    bool _hidden = false;
    void makeShirtDetails(lv_obj_t* screen);
    Poly _shade;                 // the modern robot's shaded side (it is turned ~15 degrees)
    body::Point _sh_left, _sh_right;  // where the arms attach (the layout's, or on the egg)
    int32_t _arm_len = 0;
    lv_obj_t* _lights[3] = {};   // the robot's status lights at the waist (they blink)
    uint8_t _lights_on = 0xFF;   // bit per light, as last drawn
    lv_obj_t* _neck  = nullptr;
    Poly _shirt;                 // breathes: the chest widens
    Poly _hips;                  // pants from the waist to the hips, or the skirt
    lv_obj_t* _heart = nullptr;
    lv_obj_t* _parts[28] = {};   // legs, shoes, soles, belt/sash, buckle, robot panels: static, hidden with the rest
    int _part_count = 0;
    lv_obj_t* _legs[2] = {};     // skin-coloured under a skirt or dress
    Arm _left;
    Arm _right;
    int32_t _torso_w = -1;
    int32_t _heart_d = -1;
    uint32_t _heart_rgb = 0xFFFFFFFF;
    int32_t _glow = -1;
};
