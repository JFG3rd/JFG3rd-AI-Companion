// BodyView: draws body::Pose with LVGL — torso, neck, two arms with hands,
// and the glowing heart. Every call must hold the LVGL lock.
//
// Placeholder art for bring-up: simple shapes, sized by BodyLayout for either
// orientation. Updates are skipped when nothing moved by a whole pixel, so a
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
    void update(const body::Pose& pose);

private:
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
    lv_obj_t* _torso = nullptr;
    lv_obj_t* _heart = nullptr;
    Arm _left;
    Arm _right;
    int32_t _torso_w = -1;
    int32_t _heart_d = -1;
    uint32_t _heart_rgb = 0xFFFFFFFF;
    int32_t _glow = -1;
};
