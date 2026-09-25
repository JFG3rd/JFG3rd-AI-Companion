#include "BodyView.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace {

constexpr uint32_t kTorsoColor  = 0x2E3A4F;
constexpr uint32_t kBorderColor = 0x5B6E8C;
constexpr uint32_t kLimbColor   = 0x44536B;

lv_obj_t* makeShape(lv_obj_t* parent, uint32_t color, int32_t radius)
{
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_radius(o, radius, 0);
    // Touches go to the screen, which hit-tests with BodyLayout.
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    return o;
}

}  // namespace

void BodyView::create(lv_obj_t* screen, const body::BodyLayout& layout)
{
    _l = layout;

    // Arms first so the torso covers the shoulder joints.
    for (Arm* arm : {&_left, &_right}) {
        arm->line = lv_line_create(screen);
        lv_obj_set_style_line_width(arm->line, _l.arm_width, 0);
        lv_obj_set_style_line_color(arm->line, lv_color_hex(kLimbColor), 0);
        lv_obj_set_style_line_rounded(arm->line, true, 0);
        lv_obj_set_clickable(arm->line, false);
        const int32_t hand = _l.arm_width + _l.arm_width / 2;
        arm->hand = makeShape(screen, kBorderColor, LV_RADIUS_CIRCLE);
        lv_obj_set_size(arm->hand, hand, hand);
    }

    // Neck: where the StackChan head sits on the body.
    // Neck: where the StackChan head sits, touching the top edge.
    _neck = makeShape(screen, kLimbColor, 6);
    lv_obj_set_size(_neck, _l.neck.w, _l.neck.h);
    lv_obj_set_pos(_neck, _l.neck.x, _l.neck.y);

    _torso = makeShape(screen, kTorsoColor, _l.torso.w / 4);
    lv_obj_set_style_border_width(_torso, 3, 0);
    lv_obj_set_style_border_color(_torso, lv_color_hex(kBorderColor), 0);
    lv_obj_set_size(_torso, _l.torso.w, _l.torso.h);
    lv_obj_set_pos(_torso, _l.torso.x, _l.torso.y);

    _heart = makeShape(screen, 0xE6465A, LV_RADIUS_CIRCLE);
    lv_obj_set_style_shadow_spread(_heart, 2, 0);
    lv_obj_set_style_shadow_opa(_heart, LV_OPA_70, 0);
}

void BodyView::setHidden(bool hidden)
{
    for (lv_obj_t* o : {_neck, _torso, _heart, _left.line, _left.hand, _right.line, _right.hand}) {
        lv_obj_set_hidden(o, hidden);
    }
}

void BodyView::updateArm(Arm& arm, body::Point shoulder, float angle_deg, bool left)
{
    const body::Point hand = body::armEnd(shoulder, angle_deg, _l.arm_length, left);
    if (hand.x == arm.last_x && hand.y == arm.last_y) {
        return;
    }
    arm.last_x = hand.x;
    arm.last_y = hand.y;

    // Position the line object on the arm's own bounding box so a moving arm
    // only invalidates the area it actually covers. The size is set
    // explicitly with the half line width on EVERY side: sized to its points,
    // the object ends at the far end point and clips that end's round cap
    // (seen on the P4X as a screen-right arm that stopped short of its hand).
    const int32_t half = _l.arm_width / 2 + 1;
    const int32_t x0   = std::min(shoulder.x, hand.x) - half;
    const int32_t y0   = std::min(shoulder.y, hand.y) - half;
    arm.pts[0] = {static_cast<lv_value_precise_t>(shoulder.x - x0), static_cast<lv_value_precise_t>(shoulder.y - y0)};
    arm.pts[1] = {static_cast<lv_value_precise_t>(hand.x - x0), static_cast<lv_value_precise_t>(hand.y - y0)};
    lv_obj_set_pos(arm.line, x0, y0);
    lv_obj_set_size(arm.line, std::abs(hand.x - shoulder.x) + 2 * half, std::abs(hand.y - shoulder.y) + 2 * half);
    lv_line_set_points(arm.line, arm.pts, 2);

    const int32_t hs = lv_obj_get_width(arm.hand);
    lv_obj_set_pos(arm.hand, hand.x - hs / 2, hand.y - hs / 2);
}

void BodyView::update(const body::Pose& pose)
{
    updateArm(_left, _l.shoulder_left, pose.arm_left_deg, true);
    updateArm(_right, _l.shoulder_right, pose.arm_right_deg, false);

    // Breathing: the chest widens by up to 5 %, around a fixed centre line.
    const int32_t tw = static_cast<int32_t>(std::lround(_l.torso.w * (1.0f + 0.05f * pose.breath)));
    if (tw != _torso_w) {
        _torso_w = tw;
        lv_obj_set_width(_torso, tw);
        lv_obj_set_x(_torso, _l.torso.x + (_l.torso.w - tw) / 2);
    }

    const int32_t d = static_cast<int32_t>(std::lround(2.0f * _l.heart_radius * pose.heart_scale));
    if (d != _heart_d) {
        _heart_d = d;
        lv_obj_set_size(_heart, d, d);
        lv_obj_set_pos(_heart, _l.heart_center.x - d / 2, _l.heart_center.y - d / 2);
    }
    const uint32_t rgb = (uint32_t{pose.heart.r} << 16) | (uint32_t{pose.heart.g} << 8) | pose.heart.b;
    if (rgb != _heart_rgb) {
        _heart_rgb = rgb;
        lv_obj_set_style_bg_color(_heart, lv_color_hex(rgb), 0);
        lv_obj_set_style_shadow_color(_heart, lv_color_hex(rgb), 0);
    }
    // Glow in 2 px steps: shadows are the most expensive thing drawn here.
    const int32_t glow = 2 * static_cast<int32_t>(std::lround(pose.glow * 12.0f));
    if (glow != _glow) {
        _glow = glow;
        lv_obj_set_style_shadow_width(_heart, glow, 0);
    }
}
