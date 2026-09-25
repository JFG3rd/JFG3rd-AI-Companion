#include "BodyView.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace {

// Bold colours, so the body holds its own next to the white StackChan head.
constexpr uint32_t kShirt       = 0x1E88E5;  // vivid blue
constexpr uint32_t kShirtEdge   = 0x0D47A1;
constexpr uint32_t kPants       = 0x283593;  // navy denim
constexpr uint32_t kPantsEdge   = 0x121858;
constexpr uint32_t kBelt        = 0x1A1A1A;
constexpr uint32_t kBuckle      = 0xFFC928;
constexpr uint32_t kShoe        = 0xE53935;  // red sneakers
constexpr uint32_t kSole        = 0xF5F5F5;
constexpr uint32_t kRobot       = 0xDCE2EA;  // hands and neck: the head's white plastic
constexpr uint32_t kRobotEdge   = 0x9AA5B4;
constexpr float kWaist          = 0.72f;  // waist width as a share of the chest
constexpr float kHipsW          = 0.90f;  // hip width as a share of the chest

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

    // Legs and shoes first: the hips cover the top of the legs.
    auto part = [&](const body::Rect& r, uint32_t color, int32_t radius, uint32_t edge, int32_t edge_w) {
        lv_obj_t* o = makeShape(screen, color, radius);
        lv_obj_set_pos(o, r.x, r.y);
        lv_obj_set_size(o, r.w, r.h);
        if (edge_w > 0) {
            lv_obj_set_style_border_width(o, edge_w, 0);
            lv_obj_set_style_border_color(o, lv_color_hex(edge), 0);
        }
        _parts[_part_count++] = o;
        return o;
    };
    for (const body::Rect* leg : {&_l.leg_left, &_l.leg_right}) {
        part(*leg, kPants, 6, kPantsEdge, 3);
    }
    for (const body::Rect* shoe : {&_l.shoe_left, &_l.shoe_right}) {
        part(*shoe, kShoe, shoe->h / 2, 0x8E1B18, 2);
        const body::Rect sole = {shoe->x + 3, shoe->bottom() - 5, shoe->w - 6, 4};
        part(sole, kSole, 2, 0, 0);
    }

    // Sleeves (arms in the shirt colour) before the shirt, which covers the shoulders.
    for (Arm* arm : {&_left, &_right}) {
        arm->line = lv_line_create(screen);
        lv_obj_set_style_line_width(arm->line, _l.arm_width, 0);
        lv_obj_set_style_line_color(arm->line, lv_color_hex(kShirt), 0);
        lv_obj_set_style_line_rounded(arm->line, true, 0);
        lv_obj_set_clickable(arm->line, false);
        const int32_t hand = _l.arm_width + _l.arm_width / 2;
        arm->hand = makeShape(screen, kRobot, LV_RADIUS_CIRCLE);
        lv_obj_set_style_border_width(arm->hand, 2, 0);
        lv_obj_set_style_border_color(arm->hand, lv_color_hex(kRobotEdge), 0);
        lv_obj_set_size(arm->hand, hand, hand);
    }

    // Neck: where the StackChan head sits on the body.
    // Neck: where the StackChan head sits, touching the top edge.
    _neck = makeShape(screen, kRobot, 6);
    lv_obj_set_style_border_width(_neck, 2, 0);
    lv_obj_set_style_border_color(_neck, lv_color_hex(kRobotEdge), 0);
    lv_obj_set_size(_neck, _l.neck.w, _l.neck.h);
    lv_obj_set_pos(_neck, _l.neck.x, _l.neck.y);

    // Pants from the waist out to the hips, then the shirt tapering down to the
    // waist over its top edge, then the belt on the seam.
    {
        const float w = static_cast<float>(_l.hips.w), h = static_cast<float>(_l.hips.h);
        const float c = w / 2.0f, ww = w * kWaist / 2.0f, hw = w * kHipsW / 2.0f;
        const lv_point_precise_t pts[] = {{c - ww, 0}, {c + ww, 0}, {c + hw, h * 0.55f}, {c + hw, h},
                                          {c - hw, h}, {c - hw, h * 0.55f}};
        _hips.n = 6;
        std::copy(std::begin(pts), std::end(pts), _hips.pts);
        makePoly(screen, _hips, kPants, kPantsEdge, 4);
        lv_obj_set_pos(_hips.obj, _l.hips.x, _l.hips.y);
        lv_obj_set_size(_hips.obj, _l.hips.w, _l.hips.h);
    }
    makePoly(screen, _shirt, kShirt, kShirtEdge, 4);
    setShirt(_l.shirt.w);
    const int32_t waist = static_cast<int32_t>(_l.torso.w * kWaist);
    const body::Rect belt = {_l.torso.x + (_l.torso.w - waist) / 2, _l.belt.y, waist, _l.belt.h};
    part(belt, kBelt, 3, 0, 0);
    const int32_t bw = std::max<int32_t>(10, _l.belt.h * 2);
    part({belt.x + (belt.w - bw) / 2, belt.y - 2, bw, belt.h + 4}, kBuckle, 3, 0x9C7A00, 2);

    _heart = makeShape(screen, 0xE6465A, LV_RADIUS_CIRCLE);
    lv_obj_set_style_shadow_spread(_heart, 2, 0);
    lv_obj_set_style_shadow_opa(_heart, LV_OPA_70, 0);
}

lv_obj_t* BodyView::makePoly(lv_obj_t* screen, Poly& p, uint32_t fill, uint32_t edge, int32_t edge_w)
{
    p.obj    = makeShape(screen, 0, 0);
    p.fill   = fill;
    p.edge   = edge;
    p.edge_w = edge_w;
    lv_obj_set_style_bg_opa(p.obj, LV_OPA_TRANSP, 0);  // drawPoly paints the shape itself
    lv_obj_add_event_cb(p.obj, drawPoly, LV_EVENT_DRAW_MAIN, &p);
    return p.obj;
}

// LVGL draw callback: a triangle fan from the centroid (the shapes are
// convex), then the outline as one closed polyline.
void BodyView::drawPoly(lv_event_t* e)
{
    const Poly& p     = *static_cast<const Poly*>(lv_event_get_user_data(e));
    lv_layer_t* layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(p.obj, &a);
    if (p.n < 3) {
        return;
    }
    float cx = 0.0f, cy = 0.0f;
    for (int i = 0; i < p.n; ++i) {
        cx += p.pts[i].x;
        cy += p.pts[i].y;
    }
    cx = cx / p.n + a.x1;
    cy = cy / p.n + a.y1;

    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_hex(p.fill);
    t.opa   = LV_OPA_COVER;
    for (int i = 0; i < p.n; ++i) {
        const lv_point_precise_t& p0 = p.pts[i];
        const lv_point_precise_t& p1 = p.pts[(i + 1) % p.n];
        t.p[0] = {static_cast<lv_value_precise_t>(cx), static_cast<lv_value_precise_t>(cy)};
        t.p[1] = {p0.x + a.x1, p0.y + a.y1};
        t.p[2] = {p1.x + a.x1, p1.y + a.y1};
        lv_draw_triangle(layer, &t);
    }

    lv_point_precise_t outline[Poly::kMax + 1];
    for (int i = 0; i <= p.n; ++i) {
        const lv_point_precise_t& q = p.pts[i % p.n];
        outline[i] = {q.x + a.x1, q.y + a.y1};
    }
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color       = lv_color_hex(p.edge);
    l.width       = p.edge_w;
    l.opa         = LV_OPA_COVER;
    l.round_start = 1;
    l.round_end   = 1;
    l.points      = outline;
    l.point_cnt   = p.n + 1;
    lv_draw_line(layer, &l);
}

// The shirt: rounded shoulders at `chest_w`, tapering to the waist at the belt.
void BodyView::setShirt(int32_t chest_w)
{
    const float W  = static_cast<float>(chest_w);
    const float H  = static_cast<float>(_l.hips.y - _l.shirt.y + _l.belt.h / 2);  // down to the belt
    const float c  = W / 2.0f;
    const float ww = _l.torso.w * kWaist / 2.0f;  // the waist does not breathe
    const float r  = W * 0.14f;                   // shoulder rounding
    const lv_point_precise_t pts[] = {
        {r, 0},          {W - r, 0},      {W - r * 0.3f, r * 0.3f}, {W, r},
        {W, H * 0.42f},  {c + ww, H},     {c - ww, H},              {0, H * 0.42f},
        {0, r},          {r * 0.3f, r * 0.3f},
    };
    _shirt.n = 10;
    std::copy(std::begin(pts), std::end(pts), _shirt.pts);
    lv_obj_set_pos(_shirt.obj, _l.shirt.x + (_l.shirt.w - chest_w) / 2, _l.shirt.y);
    lv_obj_set_size(_shirt.obj, chest_w, static_cast<int32_t>(H) + 1);
    lv_obj_invalidate(_shirt.obj);
}

void BodyView::setSkin(uint32_t rgb)
{
    const uint32_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    if ((r * 299 + g * 587 + b * 114) / 1000 < 60) {
        rgb = kRobotSkin;
    }
    const uint32_t edge = (((rgb >> 16) & 0xFF) * 7 / 10) << 16 | (((rgb >> 8) & 0xFF) * 7 / 10) << 8 | (rgb & 0xFF) * 7 / 10;
    for (lv_obj_t* o : {_neck, _left.hand, _right.hand}) {
        lv_obj_set_style_bg_color(o, lv_color_hex(rgb), 0);
        lv_obj_set_style_border_color(o, lv_color_hex(edge), 0);
    }
}

void BodyView::setHidden(bool hidden)
{
    for (lv_obj_t* o : {_neck, _shirt.obj, _hips.obj, _heart, _left.line, _left.hand, _right.line, _right.hand}) {
        lv_obj_set_hidden(o, hidden);
    }
    for (int i = 0; i < _part_count; ++i) {
        lv_obj_set_hidden(_parts[i], hidden);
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
    const int32_t tw = static_cast<int32_t>(std::lround(_l.shirt.w * (1.0f + 0.05f * pose.breath)));
    if (tw != _torso_w) {
        _torso_w = tw;
        setShirt(tw);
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
