// BodyView: draws body::Pose with LVGL — torso, neck, two arms with hands,
// and the glowing heart. Every call must hold the LVGL lock.
//
// Simple bold shapes, sized by BodyLayout for either orientation: a blue shirt
// with sleeves, navy pants with legs, a belt, red sneakers, light-grey robot
// hands and neck (matching the StackChan's white head). Updates are skipped when nothing moved by a whole pixel, so a
// resting body invalidates little more than the beating heart.
#pragma once

#include "BodyLayout.h"
#include "BodyModel.h"
#include "lvgl.h"

class BodyView {
public:
    void create(lv_obj_t* screen, const body::BodyLayout& layout);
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
        static constexpr int kMax = 16;
        lv_obj_t* obj = nullptr;
        lv_point_precise_t pts[kMax + 1];  // +1: the outline closes on the first point
        int n = 0;
        uint32_t fill = 0, edge = 0;
        int32_t edge_w = 0;
    };
    static void drawPoly(lv_event_t* e);
    lv_obj_t* makePoly(lv_obj_t* screen, Poly& p, uint32_t fill, uint32_t edge, int32_t edge_w);
    void setShirt(int32_t chest_w);

    struct Arm {
        lv_obj_t* line = nullptr;
        lv_obj_t* hand = nullptr;
        lv_point_precise_t pts[2];
        int32_t last_x = INT32_MIN;
        int32_t last_y = INT32_MIN;
    };
    void updateArm(Arm& arm, body::Point shoulder, float angle_deg, bool left);

    body::BodyLayout _l;
    lv_obj_t* _neck  = nullptr;
    Poly _shirt;                 // breathes: the chest widens
    Poly _hips;                  // pants from the waist to the hips
    lv_obj_t* _heart = nullptr;
    lv_obj_t* _parts[9] = {};    // legs, shoes, soles, hips, belt, buckle: static, hidden with the rest
    int _part_count = 0;
    Arm _left;
    Arm _right;
    int32_t _torso_w = -1;
    int32_t _heart_d = -1;
    uint32_t _heart_rgb = 0xFFFFFFFF;
    int32_t _glow = -1;
};
