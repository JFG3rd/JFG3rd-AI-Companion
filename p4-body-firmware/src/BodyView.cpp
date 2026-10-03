#include "BodyView.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace {

// Bold colours, so the body holds its own next to the white StackChan head.
constexpr uint32_t kBelt        = 0x1A1A1A;
constexpr uint32_t kBuckle      = 0xFFC928;
constexpr uint32_t kShoe        = 0xE53935;  // red sneakers
constexpr uint32_t kSole        = 0xF5F5F5;
constexpr uint32_t kRobot       = 0xDCE2EA;  // hands and neck: the head's white plastic
constexpr uint32_t kRobotEdge   = 0x9AA5B4;
// The robot figure's details.
constexpr uint32_t kPanel       = 0x1F2A33;  // the chest panel the heart glows in
constexpr uint32_t kGripper     = 0x37474F;
constexpr uint32_t kFoot        = 0x263238;
constexpr uint32_t kLights[3]   = {0x29B6F6, 0xFFCA28, 0x66BB6A};  // status lights at the waist

uint32_t shade(uint32_t rgb, int pct)  // pct % of each channel: outlines
{
    return (((rgb >> 16) & 0xFF) * pct / 100) << 16 | (((rgb >> 8) & 0xFF) * pct / 100) << 8 | (rgb & 0xFF) * pct / 100;
}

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

lv_obj_t* BodyView::part(lv_obj_t* screen, const body::Rect& r, uint32_t color, int32_t radius, uint32_t edge,
                          int32_t edge_w)
{
    lv_obj_t* o = makeShape(screen, color, radius);
    lv_obj_set_pos(o, r.x, r.y);
    lv_obj_set_size(o, r.w, r.h);
    if (edge_w > 0) {
        lv_obj_set_style_border_width(o, edge_w, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(edge), 0);
    }
    if (_part_count < static_cast<int>(sizeof(_parts) / sizeof(_parts[0]))) {
        _parts[_part_count++] = o;
    }
    return o;
}

void BodyView::create(lv_obj_t* screen, const body::BodyLayout& layout, const BodyLook& look, uint32_t skin)
{
    // Fresh state: this may rebuild after a look change (the screen was cleaned).
    _l          = layout;
    _look       = look;
    _part_count = 0;
    _legs[0] = _legs[1] = nullptr;
    _torso_w = _heart_d = _glow = -1;
    _heart_rgb   = 0xFFFFFFFF;
    _lights[0] = _lights[1] = _lights[2] = nullptr;
    _lights_on = 0xFF;
    _left.last_x = _right.last_x = INT32_MIN;
    _robot   = look.figure == Figure::Robot;
    _modern  = look.figure == Figure::Modern;
    _heart_k = _modern ? 0.55f : 1.0f;
    _hips.obj = _collar.obj = _shade.obj = nullptr;
    _sh_left  = _l.shoulder_left;
    _sh_right = _l.shoulder_right;
    _arm_len  = _modern ? _l.arm_length * 3 / 4 : _l.arm_length;  // short paddles
    switch (look.figure) {
        case Figure::Feminine:  _waist = 0.60f; _hips_w = 0.98f; break;  // hourglass
        case Figure::Masculine: _waist = 0.84f; _hips_w = 0.86f; break;  // straight
        case Figure::Robot:     _waist = 0.90f; _hips_w = 0.92f; break;  // a box
        case Figure::Modern:    _waist = 1.00f; _hips_w = 1.00f; break;  // an egg (setShirt)
        case Figure::Neutral:
        default:                _waist = 0.72f; _hips_w = 0.90f; break;
    }
    const bool pants      = _robot || look.outfit == Outfit::Pants;  // a robot wears no skirt
    const uint32_t top    = look.top;
    const uint32_t bottom = !_robot && look.outfit == Outfit::Dress ? look.top : look.bottom;

    if (_modern) {
        // No legs: the egg sits on a round stand, drawn as a disc in perspective
        // (a darker rim below a lighter top) with the egg's shadow on it.
        const float W = eggWidth(_l.shirt.w), Hh = eggHeight();
        const int32_t cx = _l.shirt.x + _l.shirt.w / 2;
        const int32_t bw = static_cast<int32_t>(W * 1.45f), bh = std::max<int32_t>(16, static_cast<int32_t>(W * 0.16f));
        const int32_t by = _l.shirt.y + static_cast<int32_t>(Hh * 0.95f) - bh / 2;
        part(screen, {cx - bw / 2, by + bh / 3, bw, bh}, 0x9FB0B9, LV_RADIUS_CIRCLE, 0x7D909B, 2);   // the rim
        part(screen, {cx - bw / 2, by, bw, bh}, 0xDDE5E9, LV_RADIUS_CIRCLE, 0xB7C4CB, 2);            // the top
        const int32_t sw = static_cast<int32_t>(W * 0.7f);
        part(screen, {cx - sw / 2 + static_cast<int32_t>(W * 0.04f), by + bh / 5, sw, bh / 2}, 0xA9B8C0, LV_RADIUS_CIRCLE,
             0, 0);  // the egg's shadow
    } else if (_robot) {
        // Straight legs with a knee joint, on block feet.
        for (int i = 0; i < 2; ++i) {
            const body::Rect& leg = i == 0 ? _l.leg_left : _l.leg_right;
            const body::Rect r    = {leg.x + leg.w / 8, leg.y, leg.w * 3 / 4, leg.h};
            _legs[i]              = part(screen, r, bottom, 3, shade(bottom, 55), 3);
            const int32_t kd      = r.w + 6;
            part(screen, {r.x + r.w / 2 - kd / 2, r.y + r.h / 2 - kd / 2, kd, kd}, shade(bottom, 75), LV_RADIUS_CIRCLE,
                 shade(bottom, 45), 3);
        }
        for (const body::Rect* shoe : {&_l.shoe_left, &_l.shoe_right}) {
            part(screen, {shoe->x, shoe->y - 2, shoe->w, shoe->h + 2}, kFoot, 4, shade(top, 60), 2);
        }
    } else
    // Legs and shoes first: the hips or the skirt cover the top of the legs.
    for (int i = 0; i < 2; ++i) {
        const body::Rect& leg = i == 0 ? _l.leg_left : _l.leg_right;
        // Under a skirt or dress the legs show skin (slimmer); pants cover them.
        const body::Rect r    = pants ? leg : body::Rect{leg.x + leg.w / 6, leg.y, leg.w * 2 / 3, leg.h};
        _legs[i] = part(screen, r, pants ? bottom : kRobot, 6, pants ? shade(bottom, 55) : kRobotEdge, pants ? 3 : 2);
    }
    for (const body::Rect* shoe : {&_l.shoe_left, &_l.shoe_right}) {
        if (_robot || _modern) break;
        part(screen, *shoe, kShoe, shoe->h / 2, 0x8E1B18, 2);
        const body::Rect sole = {shoe->x + 3, shoe->bottom() - 5, shoe->w - 6, 4};
        part(screen, sole, kSole, 2, 0, 0);
    }

    // Sleeves (arms in the top colour) before the shirt, which covers the shoulders.
    for (Arm* arm : {&_left, &_right}) {
        arm->line = lv_line_create(screen);
        // The modern robot's arms are wide paddles in the accent colour.
        lv_obj_set_style_line_width(arm->line, _modern ? _l.arm_width * 3 / 2 : _l.arm_width, 0);
        lv_obj_set_style_line_color(arm->line, lv_color_hex(_modern ? look.bottom : top), 0);
        lv_obj_set_style_line_rounded(arm->line, true, 0);
        lv_obj_set_clickable(arm->line, false);
        const int32_t hand = _l.arm_width + _l.arm_width / 2;
        // A robot has square grippers; a person round hands.
        arm->hand = makeShape(screen, _robot ? kGripper : (_modern ? look.bottom : kRobot),
                              _robot ? 4 : LV_RADIUS_CIRCLE);
        lv_obj_set_style_border_width(arm->hand, _modern ? 0 : 2, 0);
        lv_obj_set_style_border_color(arm->hand, lv_color_hex(kRobotEdge), 0);
        lv_obj_set_size(arm->hand, _modern ? hand * 3 / 2 : hand, _modern ? hand * 2 : hand);  // a paddle end
    }

    // Neck: where the StackChan head sits, touching the top edge.
    _neck = makeShape(screen, kRobot, 6);
    lv_obj_set_style_border_width(_neck, 2, 0);
    lv_obj_set_style_border_color(_neck, lv_color_hex(kRobotEdge), 0);
    lv_obj_set_size(_neck, _l.neck.w, _l.neck.h);
    lv_obj_set_pos(_neck, _l.neck.x, _l.neck.y);

    // Below the waist: pants out to the hips, or a skirt flaring to a hem over
    // the thighs. Then the top tapering down to the waist over its edge.
    const float c  = _l.torso.x + _l.torso.w / 2.0f;
    const float ww = _l.torso.w * _waist / 2.0f;
    const float hw = _l.torso.w * _hips_w / 2.0f;
    if (_modern) {
        // No hips: the egg (the "shirt") goes all the way down to the base.
    } else if (pants) {
        const float y0 = static_cast<float>(_l.hips.y), h = static_cast<float>(_l.hips.h);
        const float x0 = static_cast<float>(_l.hips.x);
        const lv_point_precise_t pts[] = {{c - ww - x0, 0}, {c + ww - x0, 0}, {c + hw - x0, h * 0.55f},
                                          {c + hw - x0, h}, {c - hw - x0, h}, {c - hw - x0, h * 0.55f}};
        _hips.n = 6;
        std::copy(std::begin(pts), std::end(pts), _hips.pts);
        makePoly(screen, _hips, bottom, shade(bottom, 55), 4);
        lv_obj_set_pos(_hips.obj, static_cast<int32_t>(x0), static_cast<int32_t>(y0));
        lv_obj_set_size(_hips.obj, _l.hips.w, _l.hips.h);
    } else {
        const float top_y = static_cast<float>(_l.belt.y + _l.belt.h / 2);
        const float hem_y = _l.leg_left.y + _l.leg_left.h * 0.45f;
        const float hem   = hw * 1.18f;  // the hem flares past the hips
        const float x0    = c - hem - 2.0f;
        const float h     = hem_y - top_y;
        const lv_point_precise_t pts[] = {{c - ww - x0, 0},  {c + ww - x0, 0},  {c + hw - x0, h * 0.35f},
                                          {c + hem - x0, h}, {c - hem - x0, h}, {c - hw - x0, h * 0.35f}};
        _hips.n = 6;
        std::copy(std::begin(pts), std::end(pts), _hips.pts);
        makePoly(screen, _hips, bottom, shade(bottom, 55), 4);
        lv_obj_set_pos(_hips.obj, static_cast<int32_t>(x0), static_cast<int32_t>(top_y));
        lv_obj_set_size(_hips.obj, static_cast<int32_t>(2.0f * hem + 4.0f), static_cast<int32_t>(h) + 1);
    }
    if (_modern) {
        // The shaded side first: the egg is turned ~15 degrees, so a darker rim
        // shows along its right side, past the lit egg on top of it.
        const float W = eggWidth(_l.shirt.w), Hh = eggHeight();
        eggPoints(_shade, W, Hh);
        makePoly(screen, _shade, shade(top, 80), shade(top, 70), 2);
        lv_obj_set_pos(_shade.obj, _l.shirt.x + (_l.shirt.w - static_cast<int32_t>(W)) / 2, _l.shirt.y);
        lv_obj_set_size(_shade.obj, static_cast<int32_t>(W) + 1, static_cast<int32_t>(Hh) + 1);
    }
    makePoly(screen, _shirt, top, _modern ? shade(top, 88) : shade(top, 55), _modern ? 2 : 4);
    setShirt(_l.shirt.w);

    if (_modern) {
        // A collar band below the neck, following the top of the egg, and a drip.
        const float W = eggWidth(_l.shirt.w), Hh = eggHeight();
        const float x0 = _l.shirt.x + (_l.shirt.w - W) / 2.0f, y0 = static_cast<float>(_l.shirt.y);
        // Turned: the collar's middle sits left of the egg's middle.
        const lv_point_precise_t band[] = {{0.17f * W, 0.17f * Hh}, {0.22f * W, 0.10f * Hh}, {0.33f * W, 0.045f * Hh},
                                           {0.46f * W, 0.03f * Hh}, {0.60f * W, 0.045f * Hh}, {0.71f * W, 0.10f * Hh},
                                           {0.76f * W, 0.17f * Hh}};
        _collar.n = 7;
        std::copy(std::begin(band), std::end(band), _collar.pts);
        makePoly(screen, _collar, look.bottom, shade(look.bottom, 80), 1);
        lv_obj_set_pos(_collar.obj, static_cast<int32_t>(x0), static_cast<int32_t>(y0));
        lv_obj_set_size(_collar.obj, static_cast<int32_t>(W), static_cast<int32_t>(0.2f * Hh));
        const int32_t dw = static_cast<int32_t>(0.12f * W), dh = static_cast<int32_t>(0.20f * Hh);
        part(screen, {static_cast<int32_t>(x0 + 0.30f * W), static_cast<int32_t>(y0 + 0.10f * Hh), dw, dh}, look.bottom,
             LV_RADIUS_CIRCLE, 0, 0);

        // Arms attached at the egg's sides, a third of the way down: the
        // screen-left one behind the body, the screen-right one in front of it
        // (the body is turned), each on a round shoulder joint.
        const int32_t sy = static_cast<int32_t>(y0 + 0.30f * Hh);
        _sh_left  = {static_cast<int32_t>(x0 + 0.08f * W), sy};
        _sh_right = {static_cast<int32_t>(x0 + 0.86f * W), sy};
        for (lv_obj_t* o : {_right.line, _right.hand}) lv_obj_move_foreground(o);
        const int32_t jd = _l.arm_width * 3 / 2 + 6;
        part(screen, {_sh_right.x - jd / 2, _sh_right.y - jd / 2, jd, jd}, shade(look.bottom, 75), LV_RADIUS_CIRCLE,
             shade(look.bottom, 55), 2);
    }

    if (_robot) {
        // The chest panel the heart glows in, and a vent below it.
        const int32_t pw = _l.heart_radius * 3, ph = _l.heart_radius * 3;
        part(screen, {_l.heart_center.x - pw / 2, _l.heart_center.y - ph / 2, pw, ph}, kPanel, 8, shade(top, 50), 3);
        const int32_t vw = pw * 2 / 3, vy = _l.heart_center.y + ph / 2 + 8;
        for (int i = 0; i < 3; ++i) {
            part(screen, {_l.heart_center.x - vw / 2, vy + i * 7, vw, 3}, shade(top, 45), 1, 0, 0);
        }
    }

    // At the waist: a belt with a buckle over pants, a thin waistband over a
    // skirt, a sash in a darker shade on a dress.
    const int32_t waist   = static_cast<int32_t>(_l.torso.w * _waist);
    const body::Rect band = {_l.torso.x + (_l.torso.w - waist) / 2, _l.belt.y, waist, _l.belt.h};
    if (_modern) {
        // No belt on the egg.
    } else if (_robot) {
        // A joint band with three status lights.
        part(screen, band, shade(bottom, 60), 3, shade(bottom, 40), 2);
        const int32_t ld = std::max<int32_t>(6, band.h - 4);
        for (int i = 0; i < 3; ++i) {
            const int32_t lx = band.x + band.w / 2 + (i - 1) * (ld + 6) - ld / 2;
            _lights[i] = part(screen, {lx, band.y + (band.h - ld) / 2, ld, ld}, kLights[i], LV_RADIUS_CIRCLE, 0, 0);
        }
    } else if (pants) {
        part(screen, band, kBelt, 3, 0, 0);
        const int32_t bw = std::max<int32_t>(10, _l.belt.h * 2);
        part(screen, {band.x + (band.w - bw) / 2, band.y - 2, bw, band.h + 4}, kBuckle, 3, 0x9C7A00, 2);
    } else {
        part(screen, band, shade(look.outfit == Outfit::Dress ? top : bottom, 70), 3, 0, 0);
    }

    _heart = makeShape(screen, 0xE6465A, LV_RADIUS_CIRCLE);
    lv_obj_set_style_shadow_spread(_heart, 2, 0);
    lv_obj_set_style_shadow_opa(_heart, LV_OPA_70, 0);

    setSkin(skin);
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
    // Paint over the fan's inner edges: each triangle anti-aliases its own
    // edges against the background, which showed as thin "spokes".
    lv_draw_line_dsc_t spoke;
    lv_draw_line_dsc_init(&spoke);
    spoke.color = t.color;
    spoke.width = 2;
    spoke.opa   = LV_OPA_COVER;
    for (int i = 0; i < p.n; ++i) {
        spoke.p1 = {static_cast<lv_value_precise_t>(cx), static_cast<lv_value_precise_t>(cy)};
        spoke.p2 = {p.pts[i].x + a.x1, p.pts[i].y + a.y1};
        lv_draw_line(layer, &spoke);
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

float BodyView::eggWidth(int32_t chest_w) const
{
    return static_cast<float>(chest_w) * 1.3f;
}

float BodyView::eggHeight() const
{
    // Eilik's proportions (about 1.3 times as tall as wide), never past where the shoes would be.
    const float room = static_cast<float>(_l.shoe_left.y + _l.shoe_left.h / 2 - _l.shirt.y);
    return std::min(room, eggWidth(_l.shirt.w) * 1.3f);
}

// An egg in a W x H box: narrower at the top, widest a little below the middle.
void BodyView::eggPoints(Poly& p, float W, float Hh)
{
    constexpr int kN = 24;
    for (int i = 0; i < kN; ++i) {
        const float t  = 6.2831853f * i / kN;
        const float ux = std::sin(t), uy = -std::cos(t);  // from the top, clockwise
        p.pts[i]       = {W / 2.0f + (W / 2.0f) * 0.99f * ux * (1.0f + 0.12f * uy), Hh / 2.0f + (Hh / 2.0f) * uy};
    }
    p.n = kN;
}

// The shirt: rounded shoulders at `chest_w`, tapering to the waist at the belt.
// On the modern robot: a glossy egg, narrower at the top, from the neck to the base.
void BodyView::setShirt(int32_t chest_w)
{
    if (_modern) {
        // The lit egg, a little narrower than the shaded one below it and
        // aligned to its left: the shaded rim shows on the right.
        const float Wf = eggWidth(chest_w), Hh = eggHeight(), W = Wf * 0.93f;
        eggPoints(_shirt, W, Hh);
        lv_obj_set_pos(_shirt.obj, _l.shirt.x + (_l.shirt.w - static_cast<int32_t>(Wf)) / 2, _l.shirt.y);
        lv_obj_set_size(_shirt.obj, static_cast<int32_t>(W) + 1, static_cast<int32_t>(Hh) + 1);
        lv_obj_invalidate(_shirt.obj);
        return;
    }
    const float W  = static_cast<float>(chest_w);
    const float H  = static_cast<float>(_l.hips.y - _l.shirt.y + _l.belt.h / 2);  // down to the belt
    const float c  = W / 2.0f;
    const float ww = _l.torso.w * _waist / 2.0f;  // the waist does not breathe
    const float r  = W * (_robot ? 0.05f : 0.14f);  // shoulder rounding (square on a robot)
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
    if (_modern) {
        lv_obj_set_style_bg_color(_neck, lv_color_hex(_look.top), 0);
        lv_obj_set_style_border_color(_neck, lv_color_hex(0xB0BEC5), 0);
        return;  // the paddles keep their accent colour
    }
    if (_robot) {
        // A robot's neck and grippers are metal, whatever the face's skin.
        lv_obj_set_style_bg_color(_neck, lv_color_hex(_look.top), 0);
        lv_obj_set_style_border_color(_neck, lv_color_hex(shade(_look.top, 55)), 0);
        for (lv_obj_t* hand : {_left.hand, _right.hand}) {
            lv_obj_set_style_border_color(hand, lv_color_hex(shade(_look.top, 70)), 0);
        }
        return;
    }
    const uint32_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    if ((r * 299 + g * 587 + b * 114) / 1000 < 60) {
        rgb = kRobotSkin;
    }
    const uint32_t edge = (((rgb >> 16) & 0xFF) * 7 / 10) << 16 | (((rgb >> 8) & 0xFF) * 7 / 10) << 8 | (rgb & 0xFF) * 7 / 10;
    const bool legs_show = _look.outfit != Outfit::Pants;  // bare legs under a skirt or dress
    for (lv_obj_t* o : {_neck, _left.hand, _right.hand, legs_show ? _legs[0] : nullptr, legs_show ? _legs[1] : nullptr}) {
        if (o == nullptr) continue;
        lv_obj_set_style_bg_color(o, lv_color_hex(rgb), 0);
        lv_obj_set_style_border_color(o, lv_color_hex(edge), 0);
    }
}

void BodyView::setHidden(bool hidden)
{
    for (lv_obj_t* o : {_neck, _shirt.obj, _hips.obj, _collar.obj, _heart, _left.line, _left.hand, _right.line,
                        _right.hand}) {
        if (o) lv_obj_set_hidden(o, hidden);  // the modern robot has no hips, the others no collar
    }
    for (int i = 0; i < _part_count; ++i) {
        lv_obj_set_hidden(_parts[i], hidden);
    }
}

void BodyView::updateArm(Arm& arm, body::Point shoulder, float angle_deg, bool left)
{
    const body::Point hand = body::armEnd(shoulder, angle_deg, _arm_len, left);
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
    updateArm(_left, _sh_left, pose.arm_left_deg, true);
    updateArm(_right, _sh_right, pose.arm_right_deg, false);

    // Breathing: the chest widens by up to 5 %, around a fixed centre line. The
    // modern robot doesn't breathe: redrawing its whole egg on every breath cost
    // 20-30 ms a frame on the P4 (its heart light still pulses).
    const int32_t tw = _modern ? _l.shirt.w
                               : static_cast<int32_t>(std::lround(_l.shirt.w * (1.0f + 0.05f * pose.breath)));
    if (tw != _torso_w) {
        _torso_w = tw;
        setShirt(tw);
    }

    const int32_t d = static_cast<int32_t>(std::lround(2.0f * _l.heart_radius * _heart_k * pose.heart_scale));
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
    // The robot's status lights blink, each in its own rhythm (dimmed, never
    // quite off): a busy machine, not a strobe. Only these three dots redraw.
    if (_robot && _lights[0]) {
        static constexpr uint32_t kPeriodMs[3] = {1300, 700, 2100};
        static constexpr uint32_t kOnMs[3]     = {650, 150, 1500};
        const uint32_t t = lv_tick_get();
        uint8_t on       = 0;
        for (int i = 0; i < 3; ++i) {
            if ((t + i * 250u) % kPeriodMs[i] < kOnMs[i]) on |= static_cast<uint8_t>(1u << i);
        }
        if (on != _lights_on) {
            for (int i = 0; i < 3; ++i) {
                const bool lit = on & (1u << i);
                if (((_lights_on >> i) & 1u) != (lit ? 1u : 0u)) {
                    lv_obj_set_style_bg_opa(_lights[i], lit ? LV_OPA_COVER : LV_OPA_20, 0);
                }
            }
            _lights_on = on;
        }
    }

    // Glow in 2 px steps: shadows are the most expensive thing drawn here.
    const int32_t glow = 2 * static_cast<int32_t>(std::lround(pose.glow * 12.0f));
    if (glow != _glow) {
        _glow = glow;
        lv_obj_set_style_shadow_width(_heart, glow, 0);
    }
}
