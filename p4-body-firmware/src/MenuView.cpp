#include "MenuView.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

constexpr uint32_t kBg        = 0x0E1216;
constexpr uint32_t kPanel     = 0x161C24;
constexpr uint32_t kText      = 0xC8D2DC;
constexpr uint32_t kHeading   = 0x6FA8FF;
constexpr uint32_t kAccent    = 0x2B5C99;
constexpr uint32_t kGrid      = 0x2A3440;
constexpr uint32_t kTargetColors[ld2450::kMaxTargets] = {0x3CDC78, 0x3CC8F0, 0xF0A03C};

// A container with no style, no scrolling and no clicks of its own.
lv_obj_t* plain(lv_obj_t* parent)
{
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    return o;
}

lv_obj_t* label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* text = "")
{
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    return l;
}

// Only touch a label when its text changes: set_text always invalidates.
void setText(lv_obj_t* l, const char* text)
{
    if (std::strcmp(lv_label_get_text(l), text) != 0) {
        lv_label_set_text(l, text);
    }
}

void column(lv_obj_t* o, int32_t gap)
{
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(o, gap, 0);
}

void row(lv_obj_t* o, int32_t gap)
{
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
}

void setValueText(lv_obj_t* value, int32_t v)
{
    char t[8];
    std::snprintf(t, sizeof(t), "%ld %%", static_cast<long>(v));
    setText(value, t);
}

}  // namespace

void MenuView::create(lv_obj_t* layer, int32_t w, int32_t h, float plot_range_mm)
{
    _range_mm = plot_range_mm;
    const bool landscape = w >= h;
    constexpr int32_t m = 16, top = 72;

    // The root takes every touch on the menu, so nothing reaches the body underneath.
    _root = lv_obj_create(layer);
    lv_obj_remove_style_all(_root);
    lv_obj_set_pos(_root, 0, 0);
    lv_obj_set_size(_root, w, h);
    lv_obj_set_style_bg_opa(_root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(_root, lv_color_hex(kBg), 0);
    lv_obj_set_clickable(_root, true);
    lv_obj_set_scrollable(_root, false);

    lv_obj_t* title = label(_root, &lv_font_montserrat_36, 0xFFFFFF, LV_SYMBOL_LIST "  Body menu");
    lv_obj_set_pos(title, m + 4, 14);
    _close = button(_root, LV_SYMBOL_CLOSE "  Close", 170, 52);
    lv_obj_set_pos(_close, w - m - 170, 10);

    // Left (or top in portrait): the status, in sections.
    const int32_t left_w = landscape ? 420 : w - 2 * m;
    const int32_t left_h = landscape ? h - top - m : 440;
    lv_obj_t* status = plain(_root);
    lv_obj_set_pos(status, m, top);
    lv_obj_set_size(status, left_w, left_h);
    lv_obj_set_style_bg_opa(status, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(status, lv_color_hex(kPanel), 0);
    lv_obj_set_style_radius(status, 12, 0);
    lv_obj_set_style_pad_all(status, 14, 0);
    column(status, 10);

    lv_obj_t* s = section(status, "Device");
    _device = line(s);
    _uptime = line(s);
    _health = line(s);
    s        = section(status, "Network");
    _network = line(s);
    _pi      = line(s);
    _head    = line(s);
    s      = section(status, "Radar");
    _radar = line(s);
    s      = section(status, "Speaker");
    _audio = line(s);

    // Right (or below): the radar plot, then the controls.
    const int32_t right_x = landscape ? m + left_w + m : m;
    const int32_t right_y = landscape ? top : top + left_h + m;
    const int32_t right_w = w - right_x - m;
    const int32_t plot_h  = landscape ? 236 : 260;
    _plot = plain(_root);
    lv_obj_set_pos(_plot, right_x, right_y);
    lv_obj_set_size(_plot, right_w, plot_h);
    buildPlot(_plot, right_w, plot_h);

    lv_obj_t* controls = plain(_root);
    lv_obj_set_pos(controls, right_x, right_y + plot_h + 12);
    lv_obj_set_size(controls, right_w, h - (right_y + plot_h + 12) - m);
    column(controls, 10);

    _volume     = sliderRow(controls, "Volume", 0, 100, &_volume_value);
    _brightness = sliderRow(controls, "Brightness", 5, 100, &_brightness_value);
    lv_obj_t* switches = plain(controls);
    lv_obj_set_size(switches, LV_PCT(100), 48);
    row(switches, 16);
    _mute = switchRow(switches, LV_SYMBOL_MUTE " Speaker mute");
    _privacy = switchRow(switches, LV_SYMBOL_EYE_CLOSE " Privacy (mic off)");

    lv_obj_t* cal = plain(controls);
    lv_obj_set_size(cal, LV_PCT(100), 56);
    row(cal, 12);
    _cal_100 = button(cal, "Calibrate radar at 1 m", (right_w - 12) / 2, 52);
    _cal_150 = button(cal, "at 1.5 m", (right_w - 12) / 2, 52);

    lv_obj_set_hidden(_root, true);
}

lv_obj_t* MenuView::section(lv_obj_t* parent, const char* title)
{
    lv_obj_t* box = plain(parent);
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    column(box, 2);
    label(box, &lv_font_montserrat_14, kHeading, title);
    return box;
}

lv_obj_t* MenuView::line(lv_obj_t* parent)
{
    lv_obj_t* l = label(parent, &lv_font_montserrat_16, kText);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}

lv_obj_t* MenuView::sliderRow(lv_obj_t* parent, const char* name, int32_t min, int32_t max, lv_obj_t** value)
{
    lv_obj_t* r = plain(parent);
    lv_obj_set_size(r, LV_PCT(100), 48);
    row(r, 16);
    lv_obj_t* n = label(r, &lv_font_montserrat_16, kText, name);
    lv_obj_set_width(n, 110);

    lv_obj_t* sl = lv_slider_create(r);
    lv_slider_set_range(sl, min, max);
    lv_obj_set_height(sl, 14);
    lv_obj_set_flex_grow(sl, 1);
    lv_obj_set_style_bg_color(sl, lv_color_hex(kGrid), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(0x3C78FF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sl, 8, LV_PART_KNOB);  // a knob big enough for a finger
    lv_obj_set_ext_click_area(sl, 16);
    lv_obj_add_event_cb(sl, onEvent, LV_EVENT_VALUE_CHANGED, this);

    *value = label(r, &lv_font_montserrat_16, 0xFFFFFF, "");
    lv_obj_set_width(*value, 64);
    return sl;
}

lv_obj_t* MenuView::switchRow(lv_obj_t* parent, const char* name)
{
    lv_obj_t* sw = lv_switch_create(parent);
    lv_obj_set_size(sw, 76, 40);
    lv_obj_set_style_bg_color(sw, lv_color_hex(kGrid), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0xD04040), static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, onEvent, LV_EVENT_VALUE_CHANGED, this);
    label(parent, &lv_font_montserrat_16, kText, name);
    return sw;
}

lv_obj_t* MenuView::button(lv_obj_t* parent, const char* text, int32_t w, int32_t h)
{
    lv_obj_t* b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(kAccent), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x30363E), LV_STATE_DISABLED);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_t* l = label(b, &lv_font_montserrat_16, 0xFFFFFF, text);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, onEvent, LV_EVENT_CLICKED, this);
    return b;
}

// Top-down view from the sensor (bottom centre): a ring every metre and the
// LD2450's field of view (about +/-60 degrees). Targets are moved in update().
void MenuView::buildPlot(lv_obj_t* p, int32_t w, int32_t h)
{
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x0A0D10), 0);
    lv_obj_set_style_radius(p, 12, 0);
    lv_obj_set_style_clip_corner(p, true, 0);

    _sensor_x  = w / 2;
    _sensor_y  = h - 12;
    _px_per_mm = static_cast<float>(_sensor_y - 12) / _range_mm;
    for (float r = 1000.0f; r <= _range_mm + 1.0f; r += 1000.0f) {
        const int32_t rp = static_cast<int32_t>(r * _px_per_mm);
        lv_obj_t* ring   = plain(p);
        lv_obj_set_pos(ring, _sensor_x - rp, _sensor_y - rp);
        lv_obj_set_size(ring, 2 * rp, 2 * rp);
        lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(ring, 1, 0);
        lv_obj_set_style_border_color(ring, lv_color_hex(kGrid), 0);
    }
    const float reach = _range_mm * _px_per_mm;
    for (int side = 0; side < 2; ++side) {
        const float dx = (side == 0 ? -1.0f : 1.0f) * reach * 0.866f;
        _fov[side][0]  = {static_cast<lv_value_precise_t>(_sensor_x), static_cast<lv_value_precise_t>(_sensor_y)};
        _fov[side][1]  = {static_cast<lv_value_precise_t>(_sensor_x + dx),
                          static_cast<lv_value_precise_t>(_sensor_y - reach * 0.5f)};
        lv_obj_t* l    = lv_line_create(p);
        lv_line_set_points(l, _fov[side], 2);
        lv_obj_set_style_line_color(l, lv_color_hex(kGrid), 0);
        lv_obj_set_style_line_width(l, 1, 0);
        lv_obj_set_clickable(l, false);
    }
    lv_obj_t* sensor = plain(p);
    lv_obj_set_pos(sensor, _sensor_x - 6, _sensor_y - 4);
    lv_obj_set_size(sensor, 12, 8);
    lv_obj_set_style_bg_opa(sensor, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sensor, lv_color_hex(0xFFFFFF), 0);

    for (size_t i = 0; i < ld2450::kMaxTargets; ++i) {
        _targets[i] = plain(p);
        lv_obj_set_size(_targets[i], 18, 18);
        lv_obj_set_style_radius(_targets[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(_targets[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(_targets[i], lv_color_hex(kTargetColors[i]), 0);
        lv_obj_set_hidden(_targets[i], true);
    }
    _plot_caption = label(p, &lv_font_montserrat_14, 0x8090A0);
    lv_obj_set_pos(_plot_caption, 12, 8);
}

void MenuView::setOpen(bool open)
{
    _open = open;
    if (_root) {
        lv_obj_set_hidden(_root, !open);
    }
    _changes = MenuChanges{};  // nothing carried over from an earlier opening
}

void MenuView::update(const MenuInfo& m)
{
    if (!_root || !_open) {
        return;
    }
    setText(_device, m.device);
    setText(_uptime, m.uptime);
    setText(_health, m.health);
    setText(_network, m.network);
    setText(_pi, m.pi);
    setText(_head, m.head);
    setText(_radar, m.radar);
    setText(_audio, m.audio);

    // A control being touched keeps the user's value; otherwise show the current one
    // (the Pi may have changed the volume meanwhile: the last change wins).
    if (!lv_obj_has_state(_volume, LV_STATE_PRESSED)) {
        lv_slider_set_value(_volume, m.volume, LV_ANIM_OFF);
    }
    setValueText(_volume_value, lv_slider_get_value(_volume));
    if (!lv_obj_has_state(_brightness, LV_STATE_PRESSED)) {
        lv_slider_set_value(_brightness, m.brightness, LV_ANIM_OFF);
    }
    setValueText(_brightness_value, lv_slider_get_value(_brightness));
    if (lv_obj_has_state(_mute, LV_STATE_CHECKED) != m.muted) {
        lv_obj_set_state(_mute, LV_STATE_CHECKED, m.muted);
    }
    if (lv_obj_has_state(_privacy, LV_STATE_CHECKED) != m.privacy) {
        lv_obj_set_state(_privacy, LV_STATE_CHECKED, m.privacy);
    }
    lv_obj_set_state(_cal_100, LV_STATE_DISABLED, !m.session);
    lv_obj_set_state(_cal_150, LV_STATE_DISABLED, !m.session);
    updatePlot(m);
}

void MenuView::updatePlot(const MenuInfo& m)
{
    int people = 0;
    for (size_t i = 0; i < ld2450::kMaxTargets; ++i) {
        const ld2450::Target& t = m.frame.targets[i];
        const bool show         = m.radar_live && t.valid;
        lv_obj_set_hidden(_targets[i], !show);
        if (!show) {
            continue;
        }
        ++people;
        // A target beyond the plot is pinned to its edge rather than lost.
        const int32_t w = lv_obj_get_width(_plot);
        int32_t px      = _sensor_x + static_cast<int32_t>(static_cast<float>(t.x_mm) * _px_per_mm);
        int32_t py      = _sensor_y - static_cast<int32_t>(static_cast<float>(t.y_mm) * _px_per_mm);
        px = px < 9 ? 9 : (px > w - 9 ? w - 9 : px);
        py = py < 9 ? 9 : (py > _sensor_y ? _sensor_y : py);
        lv_obj_set_pos(_targets[i], px - 9, py - 9);
    }
    char caption[64];
    if (!m.radar_live) {
        std::snprintf(caption, sizeof(caption), "Radar: no data   (%.0f m)", static_cast<double>(_range_mm / 1000.0f));
    } else {
        std::snprintf(caption, sizeof(caption), "%d %s   (%.0f m, seen from the sensor)", people,
                      people == 1 ? "person" : "people", static_cast<double>(_range_mm / 1000.0f));
    }
    setText(_plot_caption, caption);
}

MenuChanges MenuView::take()
{
    const MenuChanges c = _changes;
    _changes            = MenuChanges{};
    return c;
}

// LVGL task (holds the LVGL lock): record only.
void MenuView::onEvent(lv_event_t* e)
{
    auto* self      = static_cast<MenuView*>(lv_event_get_user_data(e));
    lv_obj_t* t     = lv_event_get_target_obj(e);
    MenuChanges& c  = self->_changes;
    c.touched       = true;
    if (t == self->_close) {
        c.close = true;
    } else if (t == self->_volume) {
        c.volume = lv_slider_get_value(t);
        setValueText(self->_volume_value, c.volume);
    } else if (t == self->_brightness) {
        c.brightness = lv_slider_get_value(t);
        setValueText(self->_brightness_value, c.brightness);
    } else if (t == self->_mute) {
        c.muted = lv_obj_has_state(t, LV_STATE_CHECKED) ? 1 : 0;
    } else if (t == self->_privacy) {
        c.privacy = lv_obj_has_state(t, LV_STATE_CHECKED) ? 1 : 0;
    } else if (t == self->_cal_100) {
        c.calibrate_cm = 100;
    } else if (t == self->_cal_150) {
        c.calibrate_cm = 150;
    }
}
