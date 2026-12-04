#include "RadarPlot.h"

#include "BodyFonts.h"

#include <cstdio>

namespace {

constexpr uint32_t kGrid = 0x2A3440;
constexpr uint32_t kTargetColors[ld2450::kMaxTargets] = {0x3CDC78, 0x3CC8F0, 0xF0A03C};

lv_obj_t* plain(lv_obj_t* parent)
{
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    return o;
}

lv_obj_t* line(lv_obj_t* parent, uint32_t color, int32_t width)
{
    lv_obj_t* l = lv_line_create(parent);
    lv_obj_set_style_line_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_line_width(l, width, 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    lv_obj_set_clickable(l, false);
    return l;
}

}  // namespace

void RadarPlot::create(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, int32_t h, float range_mm)
{
    _range_mm = range_mm;
    _w        = w;
    _h        = h;
    _root     = plain(parent);
    lv_obj_set_pos(_root, x, y);
    lv_obj_set_size(_root, w, h);
    lv_obj_set_style_bg_opa(_root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(_root, lv_color_hex(0x0A0D10), 0);
    lv_obj_set_style_radius(_root, 12, 0);
    lv_obj_set_style_clip_corner(_root, true, 0);

    _sensor_x  = w / 2;
    _sensor_y  = h - 12;
    _px_per_mm = static_cast<float>(_sensor_y - 12) / _range_mm;

    // Rings every 0.5 m on a short plot, every metre on a long one, each labelled.
    const float step = _range_mm <= 3000.0f ? 500.0f : 1000.0f;
    for (float r = step; r <= _range_mm + 1.0f; r += step) {
        const int32_t rp = static_cast<int32_t>(r * _px_per_mm);
        lv_obj_t* ring   = plain(_root);
        lv_obj_set_pos(ring, _sensor_x - rp, _sensor_y - rp);
        lv_obj_set_size(ring, 2 * rp, 2 * rp);
        lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(ring, 1, 0);
        lv_obj_set_style_border_color(ring, lv_color_hex(kGrid), 0);
        lv_obj_t* label = lv_label_create(_root);
        lv_obj_set_style_text_font(label, &body_font_12, 0);
        lv_obj_set_style_text_color(label, lv_color_hex(0x506070), 0);
        char t[12];
        std::snprintf(t, sizeof(t), "%.1f m", static_cast<double>(r / 1000.0f));
        lv_label_set_text(label, t);
        lv_obj_set_pos(label, _sensor_x + 4, _sensor_y - rp + 2);
    }
    const float reach = _range_mm * _px_per_mm;
    for (int side = 0; side < 2; ++side) {
        const float dx = (side == 0 ? -1.0f : 1.0f) * reach * 0.866f;  // +/-60 degrees
        _fov[side][0]  = {static_cast<lv_value_precise_t>(_sensor_x), static_cast<lv_value_precise_t>(_sensor_y)};
        _fov[side][1]  = {static_cast<lv_value_precise_t>(_sensor_x + dx),
                          static_cast<lv_value_precise_t>(_sensor_y - reach * 0.5f)};
        lv_line_set_points(line(_root, kGrid, 1), _fov[side], 2);
    }
    lv_obj_t* sensor = plain(_root);
    lv_obj_set_pos(sensor, _sensor_x - 6, _sensor_y - 4);
    lv_obj_set_size(sensor, 12, 8);
    lv_obj_set_style_bg_opa(sensor, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sensor, lv_color_hex(0xFFFFFF), 0);

    // The Pi's marks, under the live targets.
    _line = line(_root, 0xF0D040, 3);
    lv_obj_set_hidden(_line, true);
    _path = line(_root, 0x8060F0, 4);
    lv_obj_set_hidden(_path, true);
    _you = plain(_root);
    lv_obj_set_size(_you, 34, 34);
    lv_obj_set_style_radius(_you, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(_you, 3, 0);
    lv_obj_set_style_border_color(_you, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_hidden(_you, true);

    for (size_t i = 0; i < ld2450::kMaxTargets; ++i) {
        _targets[i] = plain(_root);
        lv_obj_set_size(_targets[i], 18, 18);
        lv_obj_set_style_radius(_targets[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(_targets[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(_targets[i], lv_color_hex(kTargetColors[i]), 0);
        lv_obj_set_hidden(_targets[i], true);
    }
    _caption = lv_label_create(_root);
    lv_obj_set_style_text_font(_caption, &body_font_14, 0);
    lv_obj_set_style_text_color(_caption, lv_color_hex(0x8090A0), 0);
    lv_obj_set_pos(_caption, 12, 8);
    lv_label_set_text(_caption, "");
}

void RadarPlot::setHidden(bool hidden)
{
    if (_root) {
        lv_obj_set_hidden(_root, hidden);
    }
}

// A point beyond the plot is pinned to its edge rather than lost.
lv_point_precise_t RadarPlot::toPlot(int32_t x_mm, int32_t y_mm) const
{
    int32_t px = _sensor_x + static_cast<int32_t>(static_cast<float>(x_mm) * _px_per_mm);
    int32_t py = _sensor_y - static_cast<int32_t>(static_cast<float>(y_mm) * _px_per_mm);
    px = px < 9 ? 9 : (px > _w - 9 ? _w - 9 : px);
    py = py < 9 ? 9 : (py > _sensor_y ? _sensor_y : py);
    return {static_cast<lv_value_precise_t>(px), static_cast<lv_value_precise_t>(py)};
}

void RadarPlot::setTargets(const ld2450::Frame& frame, bool live)
{
    if (!_root) {
        return;
    }
    int people = 0;
    for (size_t i = 0; i < ld2450::kMaxTargets; ++i) {
        const ld2450::Target& t = frame.targets[i];
        const bool show         = live && t.valid;
        lv_obj_set_hidden(_targets[i], !show);
        if (!show) {
            continue;
        }
        ++people;
        const lv_point_precise_t p = toPlot(t.x_mm, t.y_mm);
        lv_obj_set_pos(_targets[i], static_cast<int32_t>(p.x) - 9, static_cast<int32_t>(p.y) - 9);
    }
    const int shown = live ? people : -2;
    if (shown != _people) {
        _people = shown;
        char caption[64];
        if (!live) {
            std::snprintf(caption, sizeof(caption), "Radar: no data");
        } else {
            std::snprintf(caption, sizeof(caption), "%d %s seen (sensor view)", people,
                          people == 1 ? "target" : "targets");
        }
        lv_label_set_text(_caption, caption);
    }
}

void RadarPlot::setMarks(const proto::RadarViewUpdate& m)
{
    if (!_root) {
        return;
    }
    for (uint8_t i = 0; i < m.path_count; ++i) {
        _path_pts[i] = toPlot(m.path[i][0], m.path[i][1]);
    }
    lv_line_set_points(_path, _path_pts, m.path_count);
    lv_obj_set_hidden(_path, m.path_count < 2);
    if (m.has_line) {
        _line_pts[0] = toPlot(m.line[0][0], m.line[0][1]);
        _line_pts[1] = toPlot(m.line[1][0], m.line[1][1]);
        lv_line_set_points(_line, _line_pts, 2);
    }
    lv_obj_set_hidden(_line, !m.has_line);
    if (m.has_you) {
        const lv_point_precise_t p = toPlot(m.you[0], m.you[1]);
        lv_obj_set_pos(_you, static_cast<int32_t>(p.x) - 17, static_cast<int32_t>(p.y) - 17);
    }
    lv_obj_set_hidden(_you, !m.has_you);
}
