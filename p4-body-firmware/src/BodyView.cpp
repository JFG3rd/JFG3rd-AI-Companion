#include "BodyView.h"

#include "Config.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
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

uint32_t lighten(uint32_t rgb, int pct)  // pct % of the way to white
{
    auto ch = [&](int sh) { const uint32_t c = (rgb >> sh) & 0xFF; return (c + (255 - c) * pct / 100) << sh; };
    return ch(16) | ch(8) | ch(0);
}

uint32_t luma(uint32_t rgb)
{
    return (((rgb >> 16) & 0xFF) * 299 + ((rgb >> 8) & 0xFF) * 587 + (rgb & 0xFF) * 114) / 1000;
}

// Seams, buttons and ribbing on a shirt: darker on a light shirt, lighter on a dark one.
uint32_t detailColor(uint32_t top)
{
    return luma(top) < 80 ? lighten(top, 45) : shade(top, 62);
}

// A tie that goes with the shirt (2026-12-14): the shirt's complementary hue, rich, darker than a light
// shirt and brighter than a dark one; on a white, grey or black shirt a classic deep red (or gold on black).
uint32_t tieColor(uint32_t top)
{
    const float r = ((top >> 16) & 0xFF) / 255.0f, g = ((top >> 8) & 0xFF) / 255.0f, b = (top & 0xFF) / 255.0f;
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    if (mx <= 0.0f || d / mx < 0.2f) return mx < 0.3f ? 0xC9A227 : 0xA31E2E;
    float h = 0.0f;  // degrees
    if (mx == r) h = 60.0f * std::fmod((g - b) / d, 6.0f);
    else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
    else h = 60.0f * ((r - g) / d + 4.0f);
    h = std::fmod(h + 180.0f + 360.0f, 360.0f);
    const float s = 0.75f, v = mx > 0.6f ? 0.55f : 0.85f;
    const float c = v * s, x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f)), m = v - c;
    float rr = 0, gg = 0, bb = 0;
    switch (static_cast<int>(h / 60.0f) % 6) {
        case 0: rr = c; gg = x; break;
        case 1: rr = x; gg = c; break;
        case 2: gg = c; bb = x; break;
        case 3: gg = x; bb = c; break;
        case 4: rr = x; bb = c; break;
        default: rr = c; bb = x; break;
    }
    auto ch = [&](float f) { return static_cast<uint32_t>(std::lround((f + m) * 255.0f)) & 0xFF; };
    return ch(rr) << 16 | ch(gg) << 8 | ch(bb);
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

void BodyView::create(lv_obj_t* screen, const body::BodyLayout& layout, const BodyLook& look, uint32_t skin,
                      float hip_width)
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
    _left  = Arm{};
    _right = Arm{};
    _upper_count = 0;
    _dy = 0;
    _robot   = look.figure == Figure::Robot;
    _modern  = look.figure == Figure::Modern;
    _heart_k = _modern ? 0.55f : 1.0f;
    _hips.obj = _collar.obj = _shade.obj = nullptr;
    _wing[0].obj = _wing[1].obj = _knot.obj = _tie.obj = nullptr;
    _neckline     = nullptr;
    _detail_count = 0;
    _hidden       = false;
    _short_sleeves = !_robot && !_modern && look.outfit != Outfit::Dress &&
                     (look.shirt == Shirt::ShortSleeve || look.shirt == Shirt::TShirt);
    _sh_left  = _l.shoulder_left;
    _sh_right = _l.shoulder_right;
    _arm_len  = _modern ? _l.arm_length * 3 / 4 : _l.arm_length;  // short paddles
    switch (look.figure) {
        case Figure::Feminine:  _waist = 0.60f; _hips_w = 1.14f; break;  // hourglass (more hip: user, 2026-12-12)
        case Figure::Masculine: _waist = 0.84f; _hips_w = 0.86f; break;  // straight
        case Figure::Robot:     _waist = 0.90f; _hips_w = 0.92f; break;  // a box
        case Figure::Modern:    _waist = 1.00f; _hips_w = 1.00f; break;  // an egg (setShirt)
        case Figure::Neutral:
        default:                _waist = 0.72f; _hips_w = 0.90f; break;
    }
    // The hip slider; never narrower than the waist (the pants would taper the wrong way).
    _hips_w = std::max(_waist + 0.04f, _hips_w * std::clamp(hip_width, 0.8f, 1.3f));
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
    // The modern robot's arms are wide paddles in the accent colour.
    _arm_w = _modern ? _l.arm_width * 3 / 2 : _l.arm_width;
    const uint32_t sleeve = _modern ? look.bottom : top;
    for (Arm* arm : {&_left, &_right}) {
        arm->line = makeArmLine(screen, sleeve);
        if (_short_sleeves) {  // the bare upper arm (skin: setSkin), a wider sleeve over its top half
            arm->sleeve = makeArmLine(screen, top);
            lv_obj_set_style_line_width(arm->sleeve, _arm_w + 6, 0);
        }
        if (_modern) {  // the paddles stay in one layer: the left behind the egg, the right in front
            arm->fore = makeArmLine(screen, sleeve);
            makeHand(screen, *arm);
        }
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
        // The hips may be wider than the torso (feminine): the object spans them.
        const float x0 = std::min(static_cast<float>(_l.hips.x), c - hw - 2.0f);
        const lv_point_precise_t pts[] = {{c - ww - x0, 0}, {c + ww - x0, 0}, {c + hw - x0, h * 0.55f},
                                          {c + hw - x0, h}, {c - hw - x0, h}, {c - hw - x0, h * 0.55f}};
        _hips.n = 6;
        std::copy(std::begin(pts), std::end(pts), _hips.pts);
        makePoly(screen, _hips, bottom, shade(bottom, 55), 4);
        markUpper(_hips.obj);
        lv_obj_set_pos(_hips.obj, static_cast<int32_t>(x0), static_cast<int32_t>(y0));
        lv_obj_set_size(_hips.obj, static_cast<int32_t>(2.0f * (c - x0)) + 1, _l.hips.h);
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
        markUpper(_hips.obj);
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
    markUpper(_shirt.obj);
    setShirt(_l.shirt.w);
    if (!_robot && !_modern && look.outfit != Outfit::Dress) makeShirtDetails(screen);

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
        for (lv_obj_t* o : {_right.line, _right.fore, _right.hand[0], _right.hand[1], _right.hand[2]}) {
            if (o) lv_obj_move_foreground(o);
        }
        const int32_t jd = _l.arm_width * 3 / 2 + 6;
        part(screen, {_sh_right.x - jd / 2, _sh_right.y - jd / 2, jd, jd}, shade(look.bottom, 75), LV_RADIUS_CIRCLE,
             shade(look.bottom, 55), 2);
    }

    if (_robot) {
        // The chest panel the heart glows in, and a vent below it.
        const int32_t pw = _l.heart_radius * 3, ph = _l.heart_radius * 3;
        markUpper(part(screen, {_l.heart_center.x - pw / 2, _l.heart_center.y - ph / 2, pw, ph}, kPanel, 8, shade(top, 50), 3));
        const int32_t vw = pw * 2 / 3, vy = _l.heart_center.y + ph / 2 + 8;
        for (int i = 0; i < 3; ++i) {
            markUpper(part(screen, {_l.heart_center.x - vw / 2, vy + i * 7, vw, 3}, shade(top, 45), 1, 0, 0));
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
        markUpper(part(screen, band, shade(bottom, 60), 3, shade(bottom, 40), 2));
        const int32_t ld = std::max<int32_t>(6, band.h - 4);
        for (int i = 0; i < 3; ++i) {
            const int32_t lx = band.x + band.w / 2 + (i - 1) * (ld + 6) - ld / 2;
            _lights[i] = part(screen, {lx, band.y + (band.h - ld) / 2, ld, ld}, kLights[i], LV_RADIUS_CIRCLE, 0, 0);
            markUpper(_lights[i]);
        }
    } else if (pants) {
        markUpper(part(screen, band, kBelt, 3, 0, 0));
        const int32_t bw = std::max<int32_t>(10, _l.belt.h * 2);
        markUpper(part(screen, {band.x + (band.w - bw) / 2, band.y - 2, bw, band.h + 4}, kBuckle, 3, 0x9C7A00, 2));
    } else {
        markUpper(part(screen, band, shade(look.outfit == Outfit::Dress ? top : bottom, 70), 3, 0, 0));
    }

    _heart = makeShape(screen, 0xE6465A, LV_RADIUS_CIRCLE);
    lv_obj_set_style_shadow_spread(_heart, 2, 0);
    lv_obj_set_style_shadow_opa(_heart, LV_OPA_70, 0);
    markUpper(_heart);
    lv_obj_set_hidden(_heart, !_heart_on);

    if (!_modern) {
        // The forearms and hands last: in front of the body.
        for (Arm* arm : {&_left, &_right}) {
            arm->fore = makeArmLine(screen, sleeve);
            makeHand(screen, *arm);
        }
    }

    setSkin(skin);
}

template <class P>
lv_obj_t* BodyView::makePoly(lv_obj_t* screen, P& p, uint32_t fill, uint32_t edge, int32_t edge_w)
{
    p.obj    = makeShape(screen, 0, 0);
    p.fill   = fill;
    p.edge   = edge;
    p.edge_w = edge_w;
    lv_obj_set_style_bg_opa(p.obj, LV_OPA_TRANSP, 0);  // drawPoly paints the shape itself
    lv_obj_add_event_cb(p.obj, drawPoly<P>, LV_EVENT_DRAW_MAIN, &p);
    return p.obj;
}

// LVGL draw callback: a triangle fan from the centroid (the shapes are
// convex), then the outline as one closed polyline.
template <class P>
void BodyView::drawPoly(lv_event_t* e)
{
    const P& p        = *static_cast<const P*>(lv_event_get_user_data(e));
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

    if (p.edge_w <= 0) {
        return;
    }
    lv_point_precise_t outline[P::kMax + 1];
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
    // The outline in runs of drawn edges (bit i of `open` leaves edge i, pts[i] to pts[i+1], out).
    int i = 0;
    while (i < p.n) {
        if (p.open & (1u << i)) {
            ++i;
            continue;
        }
        const int start = i;
        while (i < p.n && !(p.open & (1u << i))) ++i;
        l.points    = &outline[start];
        l.point_cnt = static_cast<uint32_t>(i - start + 1);
        lv_draw_line(layer, &l);
    }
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
    p.n    = kN;
    p.open = 0;  // the egg is outlined all round (the shirt's open shoulders stay off it after a look change)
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
    // No outline over the shoulders and down the upper sides: the arms (no outline,
    // the same colour) grow out of the shoulders; the edge shows only from the
    // armpit down, where an arm parts from the body (2026-12-12: outlined all round,
    // the arms looked pinned on).
    _shirt.open = (1u << 1) | (1u << 2) | (1u << 3) | (1u << 7) | (1u << 8) | (1u << 9);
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
        return;
    }
    const uint32_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    if ((r * 299 + g * 587 + b * 114) / 1000 < 60) {
        rgb = kRobotSkin;
    }
    const uint32_t edge = (((rgb >> 16) & 0xFF) * 7 / 10) << 16 | (((rgb >> 8) & 0xFF) * 7 / 10) << 8 | (rgb & 0xFF) * 7 / 10;
    const bool legs_show = _look.outfit != Outfit::Pants;  // bare legs under a skirt or dress
    for (lv_obj_t* o : {_neck, legs_show ? _legs[0] : nullptr, legs_show ? _legs[1] : nullptr}) {
        if (o == nullptr) continue;
        lv_obj_set_style_bg_color(o, lv_color_hex(rgb), 0);
        lv_obj_set_style_border_color(o, lv_color_hex(edge), 0);
    }
    for (Arm* arm : {&_left, &_right}) {  // short sleeves: the arms bare
        if (!_short_sleeves) break;
        for (lv_obj_t* o : {arm->line, arm->fore}) {
            if (o) lv_obj_set_style_line_color(o, lv_color_hex(rgb), 0);
        }
    }
    for (Arm* arm : {&_left, &_right}) {  // the thumb and the palm in the skin colour, the palm's edge darker
        if (arm->hand_n < 3) continue;
        lv_obj_set_style_line_color(arm->hand[0], lv_color_hex(rgb), 0);
        lv_obj_set_style_line_color(arm->hand[1], lv_color_hex(edge), 0);
        lv_obj_set_style_line_color(arm->hand[2], lv_color_hex(rgb), 0);
    }
}

void BodyView::setHidden(bool hidden)
{
    for (lv_obj_t* o : {_neck, _shirt.obj, _hips.obj, _collar.obj}) {
        if (o) lv_obj_set_hidden(o, hidden);  // the modern robot has no hips, the others no collar
    }
    _hidden = hidden;
    if (_heart) lv_obj_set_hidden(_heart, hidden || !_heart_on);
    for (int i = 0; i < _detail_count; ++i) lv_obj_set_hidden(_details[i], hidden);
    for (Arm* arm : {&_left, &_right}) {
        for (lv_obj_t* o : {arm->line, arm->sleeve, arm->fore, arm->hand[0], arm->hand[1], arm->hand[2]}) {
            if (o) lv_obj_set_hidden(o, hidden);
        }
    }
    for (int i = 0; i < _part_count; ++i) {
        lv_obj_set_hidden(_parts[i], hidden);
    }
}

void BodyView::setHeartShown(bool shown)
{
    _heart_on = shown;
    if (_heart) lv_obj_set_hidden(_heart, _hidden || !shown);
}

// The shirt's details over the torso, by the look's shirt (2026-12-14). Sized by the neck, centred on it;
// all move with the upper body when it dips. Static: drawn once, not on every breath.
void BodyView::makeShirtDetails(lv_obj_t* screen)
{
    const Shirt shirt = _look.shirt;
    if (shirt == Shirt::Plain) return;
    const uint32_t top = _look.top, dc = detailColor(top);
    const float nw = static_cast<float>(_l.neck.w);
    const float cx = _l.neck.x + nw / 2.0f, y0 = static_cast<float>(_l.shirt.y);
    auto keep = [&](lv_obj_t* o) {
        markUpper(o);
        if (_detail_count < static_cast<int>(sizeof(_details) / sizeof(_details[0]))) _details[_detail_count++] = o;
    };
    // A polygon from screen points: the object spans them, with room for the outline.
    auto poly = [&](auto& p, std::initializer_list<lv_point_precise_t> pts, uint32_t fill, uint32_t edge) {
        constexpr int32_t pad = 2;
        float x0 = 1e9f, y0p = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const auto& q : pts) {
            x0 = std::min(x0, q.x); y0p = std::min(y0p, q.y);
            x1 = std::max(x1, q.x); y1 = std::max(y1, q.y);
        }
        p.n = 0;
        for (const auto& q : pts) p.pts[p.n++] = {q.x - x0 + pad, q.y - y0p + pad};
        p.open = 0;
        makePoly(screen, p, fill, edge, 2);
        lv_obj_set_pos(p.obj, static_cast<int32_t>(x0) - pad, static_cast<int32_t>(y0p) - pad);
        lv_obj_set_size(p.obj, static_cast<int32_t>(x1 - x0) + 2 * pad + 1, static_cast<int32_t>(y1 - y0p) + 2 * pad + 1);
        keep(p.obj);
    };
    const float belt_y = static_cast<float>(_l.belt.y);

    if (shirt == Shirt::LongSleeve || shirt == Shirt::ShortSleeve || shirt == Shirt::Tie) {
        // A button placket down the middle (under the tie, hidden but for the bottom).
        const float py0 = y0 + 0.55f * nw, py1 = belt_y - 2.0f;
        if (shirt != Shirt::Tie) {
            markUpper(part(screen, {static_cast<int32_t>(cx) - 1, static_cast<int32_t>(py0), 2,
                                    static_cast<int32_t>(py1 - py0)}, dc, 0, 0, 0));
            const int32_t bd = std::max<int32_t>(5, static_cast<int32_t>(nw / 7.0f));
            constexpr int kButtons = 5;
            const float by0 = y0 + 0.80f * nw, by1 = belt_y - bd - 6.0f;
            for (int i = 0; i < kButtons && by1 > by0; ++i) {
                const float by = by0 + (by1 - by0) * i / (kButtons - 1);
                markUpper(part(screen, {static_cast<int32_t>(cx) - bd / 2, static_cast<int32_t>(by) - bd / 2, bd, bd},
                               lighten(top, 30), LV_RADIUS_CIRCLE, dc, 1));
            }
        }
        // The collar: two pointed wings from the neck's sides down towards the middle.
        for (int i = 0; i < 2; ++i) {
            const float sx = i == 0 ? -1.0f : 1.0f;
            poly(_wing[i],
                 {{cx + sx * 0.78f * nw, y0 - 2.0f}, {cx + sx * 0.02f * nw, y0 - 2.0f}, {cx + sx * 0.16f * nw, y0 + 0.62f * nw},
                  {cx + sx * 0.64f * nw, y0 + 0.30f * nw}},
                 top, shade(top, 55));
        }
        if (shirt == Shirt::Tie) {
            const uint32_t tc = tieColor(top), te = shade(tc, 55);
            const float yk = y0 + 0.30f * nw, len = std::max(nw, (belt_y - yk) * 0.80f);
            poly(_tie,
                 {{cx - 0.10f * nw, yk - 2.0f}, {cx + 0.10f * nw, yk - 2.0f}, {cx + 0.24f * nw, yk + 0.86f * len},
                  {cx, yk + len}, {cx - 0.24f * nw, yk + 0.86f * len}},
                 tc, te);
            poly(_knot,
                 {{cx - 0.17f * nw, y0 - 1.0f}, {cx + 0.17f * nw, y0 - 1.0f}, {cx + 0.10f * nw, yk + 1.0f},
                  {cx - 0.10f * nw, yk + 1.0f}},
                 tc, te);
        }
    } else if (shirt == Shirt::Turtleneck) {
        // A rolled collar up the neck, with two folds.
        const int32_t h = std::max<int32_t>(10, std::min<int32_t>(_l.neck.h * 6 / 10, _l.neck.w * 7 / 10));
        const int32_t w = _l.neck.w + 12, x = static_cast<int32_t>(cx) - w / 2, y = _l.shirt.y - h + 6;
        markUpper(part(screen, {x, y, w, h}, top, 8, shade(top, 55), 2));
        for (int i = 1; i <= 2; ++i) {
            markUpper(part(screen, {x + 5, y + h * i / 3 - 1, w - 10, 2}, dc, 1, 0, 0));
        }
    } else if (shirt == Shirt::TShirt) {
        // A round ribbed neckline: the lower part of a circle just wider than the neck.
        const int32_t d = _l.neck.w + 16;
        lv_obj_t* a     = lv_arc_create(screen);
        lv_obj_remove_style_all(a);
        lv_obj_set_size(a, d, d);
        lv_obj_set_pos(a, static_cast<int32_t>(cx) - d / 2, _l.shirt.y - d * 18 / 100 - d / 2);
        lv_arc_set_bg_angles(a, 25, 155);
        lv_obj_set_style_arc_width(a, 5, LV_PART_MAIN);
        lv_obj_set_style_arc_color(a, lv_color_hex(dc), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(a, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
        lv_obj_set_style_arc_width(a, 0, LV_PART_INDICATOR);
        lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
        _neckline = a;
        keep(a);
    }
}

lv_obj_t* BodyView::makeArmLine(lv_obj_t* screen, uint32_t color)
{
    lv_obj_t* line = lv_line_create(screen);
    lv_obj_set_style_line_width(line, _arm_w, 0);
    lv_obj_set_style_line_color(line, lv_color_hex(color), 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_obj_set_clickable(line, false);
    return line;
}

// Position the line object on the segment's own bounding box so a moving arm
// only invalidates the area it actually covers. The size is set explicitly
// with the half line width on EVERY side: sized to its points, the object ends
// at the far end point and clips that end's round cap (seen on the P4X as a
// screen-right arm that stopped short of its hand).
void BodyView::setSegment(lv_obj_t* line, lv_point_precise_t* pts, body::Point a, body::Point b, int32_t width)
{
    const int32_t half = (width > 0 ? width : _arm_w) / 2 + 1;
    const int32_t x0   = std::min(a.x, b.x) - half;
    const int32_t y0   = std::min(a.y, b.y) - half;
    pts[0] = {static_cast<lv_value_precise_t>(a.x - x0), static_cast<lv_value_precise_t>(a.y - y0)};
    pts[1] = {static_cast<lv_value_precise_t>(b.x - x0), static_cast<lv_value_precise_t>(b.y - y0)};
    lv_obj_set_pos(line, x0, y0);
    lv_obj_set_size(line, std::abs(b.x - a.x) + 2 * half, std::abs(b.y - a.y) + 2 * half);
    lv_line_set_points(line, pts, 2);
}

void BodyView::updateArm(Arm& arm, body::Point shoulder, float shoulder_deg, float elbow_deg, bool left)
{
    const body::ArmJoints j = body::armJoints(shoulder, shoulder_deg, elbow_deg, _arm_len, left);
    auto same = [](body::Point a, body::Point b) { return a.x == b.x && a.y == b.y; };
    const bool upper = !same(shoulder, arm.last_s) || !same(j.elbow, arm.last_e);
    const bool fore  = !same(j.elbow, arm.last_e) || !same(j.hand, arm.last_h);
    if (upper) {
        setSegment(arm.line, arm.pts, shoulder, j.elbow);
        if (arm.sleeve) {  // the short sleeve over the upper arm's top half
            const body::Point mid = {shoulder.x + (j.elbow.x - shoulder.x) * 11 / 20, shoulder.y + (j.elbow.y - shoulder.y) * 11 / 20};
            setSegment(arm.sleeve, arm.spts, shoulder, mid, _arm_w + 6);
        }
    }
    if (fore) setSegment(arm.fore, arm.fpts, j.elbow, j.hand);
    // The hand turns with the forearm. Redrawn only after a 4 degree turn or a 2 px move:
    // drawn on every frame of the idle sway, the shaped hands took the frame from ~10 to
    // ~16 ms (2026-12-12); the palm overlaps the wrist, so the small lag doesn't show.
    const int32_t a = static_cast<int32_t>(std::lround((shoulder_deg + elbow_deg) / 4.0f)) * 4;
    if (a != arm.last_a || std::abs(j.hand.x - arm.drawn_h.x) >= 2 || std::abs(j.hand.y - arm.drawn_h.y) >= 2) {
        placeHand(arm, j.hand, static_cast<float>(a), left);
        arm.last_a  = a;
        arm.drawn_h = j.hand;
    }
    arm.last_s = shoulder;
    arm.last_e = j.elbow;
    arm.last_h = j.hand;
}

// The hand, built from the same cheap round-ended lines as the arms (filled
// polygons, redrawn as the hand turned, took the frame from ~10 to ~17 ms;
// 2026-12-12). Lines are placed in a frame along the forearm, in arm widths:
// y from the wrist (the forearm's end) out to the fingertips, x across it,
// positive towards the thumb (the body's side for a hanging arm).
namespace {
struct HandLine {
    float x0, y0, x1, y1;  // the line's ends
    float width;           // in arm widths, plus `extra` pixels (the dark edge under the palm)
    int32_t extra;
};
// A person: the thumb, the palm's dark edge, the palm (a mitten: a short wide line with round ends).
// It starts just past the sleeve's end, longer than wide; the thumb out on the inner side.
constexpr HandLine kPerson[] = {{0.38f, 0.46f, 0.60f, 0.72f, 0.30f, 0}, {0.0f, 0.44f, 0.0f, 0.92f, 0.82f, 4},
                                {0.0f, 0.44f, 0.0f, 0.92f, 0.82f, 0}};
// The robot: two fingers and the block of the wrist (square ends).
constexpr HandLine kRobotHand[] = {{0.30f, 0.30f, 0.30f, 1.00f, 0.26f, 0}, {-0.30f, 0.30f, -0.30f, 1.00f, 0.26f, 0},
                                   {0.0f, -0.20f, 0.0f, 0.42f, 1.05f, 0}};
// The modern robot: a paddle end, an oval along the arm.
constexpr HandLine kPaddle[] = {{0.0f, 0.30f, 0.0f, 0.62f, 1.40f, 0}};
}  // namespace

void BodyView::makeHand(lv_obj_t* screen, Arm& arm)
{
    const HandLine* lines = _modern ? kPaddle : (_robot ? kRobotHand : kPerson);
    arm.hand_n            = _modern ? 1 : 3;
    for (int i = 0; i < arm.hand_n; ++i) {
        uint32_t col = _modern ? _look.bottom : (_robot ? kGripper : kRobot);
        if (!_robot && !_modern && i == 1) col = kRobotEdge;  // the palm's edge
        if (_robot && i < 2) col = shade(_look.top, 70);      // metal fingers
        lv_obj_t* l = lv_line_create(screen);
        const int32_t w = static_cast<int32_t>(std::lround(lines[i].width * handScale())) + lines[i].extra;
        lv_obj_set_style_line_width(l, w, 0);
        lv_obj_set_style_line_color(l, lv_color_hex(col), 0);
        lv_obj_set_style_line_rounded(l, !_robot, 0);
        lv_obj_set_clickable(l, false);
        arm.hand[i]   = l;
        arm.hand_w[i] = w;
    }
}

float BodyView::handScale() const
{
    // A person's hand a little bigger than the arm is wide; the paddle and the gripper at the arm's width.
    return static_cast<float>(_arm_w) * (_robot || _modern ? 1.0f : 1.15f);
}

void BodyView::placeHand(Arm& arm, body::Point at, float fore_deg, bool left)
{
    const HandLine* lines = _modern ? kPaddle : (_robot ? kRobotHand : kPerson);
    // Same convention as body::armJoints: 0 degrees hangs down, the screen-left arm mirrored.
    const float sx = left ? -1.0f : 1.0f;
    const float r  = fore_deg * 3.14159265f / 180.0f;
    const float ux = sx * std::sin(r), uy = std::cos(r);   // along the forearm
    const float nx = -sx * std::cos(r), ny = std::sin(r);  // across, towards the thumb
    const float k  = handScale();
    auto pt = [&](float x, float y) {
        return body::Point{at.x + static_cast<int32_t>(std::lround(k * (x * nx + y * ux))),
                           at.y + static_cast<int32_t>(std::lround(k * (x * ny + y * uy)))};
    };
    for (int i = 0; i < arm.hand_n; ++i) {
        const HandLine& h = lines[i];
        setSegment(arm.hand[i], arm.hpts[i], pt(h.x0, h.y0), pt(h.x1, h.y1), arm.hand_w[i]);
    }
}

void BodyView::update(const body::Pose& pose)
{
    // The upper body dips (the knees bend): the torso, the belt and the heart move down
    // together, the neck stretches so it still meets the head, the shoulders go with it.
    const int32_t dy = (config::BODY_BOUNCE && !_modern) ? static_cast<int32_t>(std::lround(pose.body_dy_px)) : 0;
    if (dy != _dy) {
        _dy = dy;
        for (int i = 0; i < _upper_count; ++i) lv_obj_set_style_translate_y(_upper[i], dy, 0);
        lv_obj_set_height(_neck, _l.neck.h + dy);
    }
    const int32_t sy = dy + static_cast<int32_t>(std::lround(pose.shoulder_drop_px));
    updateArm(_left, {_sh_left.x, _sh_left.y + sy}, pose.arm_left_deg, pose.elbow_left_deg, true);
    updateArm(_right, {_sh_right.x, _sh_right.y + sy}, pose.arm_right_deg, pose.elbow_right_deg, false);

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
