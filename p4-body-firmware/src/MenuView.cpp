#include "MenuView.h"

#include "BodyFonts.h"

#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace {

constexpr uint32_t kBg        = 0x0E1216;
constexpr uint32_t kPanel     = 0x161C24;
constexpr uint32_t kText      = 0xC8D2DC;
constexpr uint32_t kHeading   = 0x6FA8FF;
constexpr uint32_t kAccent    = 0x2B5C99;
constexpr uint32_t kGrid      = 0x2A3440;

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

// A filled (or outlined) rounded box: the pieces of the logo.
lv_obj_t* shape(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, uint32_t fill,
                int32_t border_w = 0)
{
    lv_obj_t* o = plain(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    if (border_w > 0) {
        lv_obj_set_style_border_width(o, border_w, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(fill), 0);
    } else {
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(o, lv_color_hex(fill), 0);
    }
    return o;
}

// The project's logo, `size` px square (the shapes of shared/web/logo.svg, a 100-unit square):
// a navy tile, a mint visor outline, two mint eyes with navy pupils looking up and right.
void logo(lv_obj_t* parent, int32_t x, int32_t y, int32_t size)
{
    constexpr uint32_t kNavy = 0x0B1B4D, kMint = 0x7FE6B3;
    auto u = [size](float v) { return static_cast<int32_t>(v * static_cast<float>(size) / 100.0f + 0.5f); };
    lv_obj_t* tile = shape(parent, x, y, size, size, u(20), kNavy);
    shape(tile, u(11.75f), u(28.75f), u(76.5f), u(44.5f), LV_RADIUS_CIRCLE, kMint, u(5.5f));  // the visor
    for (const float cx : {36.0f, 64.0f}) {
        shape(tile, u(cx - 10), u(41), u(20), u(20), LV_RADIUS_CIRCLE, kMint);    // an eye
        shape(tile, u(cx + 1), u(43.5f), u(8), u(8), LV_RADIUS_CIRCLE, kNavy);  // its pupil
    }
}

}  // namespace

void MenuView::create(lv_obj_t* layer, int32_t w, int32_t h, float plot_range_mm)
{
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

    logo(_root, m, 8, 56);
    lv_obj_t* title = label(_root, &body_font_36, 0xFFFFFF, "Body menu");
    lv_obj_set_pos(title, m + 56 + 16, 14);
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
    const int32_t plot_h  = landscape ? 150 : 260;  // 150: room for the camera row
    _plot.create(_root, right_x, right_y, right_w, plot_h, plot_range_mm);

    lv_obj_t* controls = plain(_root);
    lv_obj_set_pos(controls, right_x, right_y + plot_h + 12);
    lv_obj_set_size(controls, right_w, h - (right_y + plot_h + 12) - m);
    column(controls, 10);

    _volume     = sliderRow(controls, "Volume", 0, 100, &_volume_value);
    _brightness = sliderRow(controls, "Brightness", 5, 100, &_brightness_value);
    lv_obj_t* switches = plain(controls);
    lv_obj_set_size(switches, LV_PCT(100), 48);
    row(switches, 16);
    _mute       = switchRow(switches, LV_SYMBOL_MUTE " Mute");
    _privacy    = switchRow(switches, LV_SYMBOL_EYE_CLOSE " Privacy");
    _small_talk = switchRow(switches, "Small talk");
    // Green when on, like a normal setting (mute and privacy are red).
    lv_obj_set_style_bg_color(_small_talk, lv_color_hex(0x2E9E5E),
                              static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | LV_STATE_CHECKED);

    lv_obj_t* bar = plain(controls);
    lv_obj_set_size(bar, LV_PCT(100), 48);
    row(bar, 16);
    lv_obj_set_width(label(bar, &body_font_16, kText, "Status"), 58);
    _status_bar = lv_dropdown_create(bar);
    // The same order as proto::StatusLayout.
    lv_dropdown_set_options(_status_bar,
                            "Full: Wi-Fi, network, address, cost, Pi, ms, fps\n"
                            "Standard: Wi-Fi, cost, Pi, ms, fps\n"
                            "Simple: Wi-Fi, cost, Pi\n"
                            "Clock: time, Wi-Fi, cost, Pi\n"
                            "Network: Wi-Fi, network, address, signal, Pi, ms\n"
                            "Minimal: voice mode only");
    lv_dropdown_set_dir(_status_bar, landscape ? LV_DIR_TOP : LV_DIR_BOTTOM);
    lv_obj_set_flex_grow(_status_bar, 1);
    lv_obj_set_height(_status_bar, 44);
    lv_obj_set_style_text_font(_status_bar, &body_font_16, 0);
    lv_obj_add_event_cb(_status_bar, onEvent, LV_EVENT_VALUE_CHANGED, this);
    // Follow people (2026-12-07): the head turns to the nearest person; the Pi keeps it in step with the
    // head (listen_state `follow`), disabled while there is no head. Green when on, like small talk.
    _follow = switchRow(bar, "Follow people");
    lv_obj_set_style_bg_color(_follow, lv_color_hex(0x2E9E5E),
                              static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | LV_STATE_CHECKED);

    lv_obj_t* cal = plain(controls);
    lv_obj_set_size(cal, LV_PCT(100), 56);
    row(cal, 12);
    _cal_near = button(cal, "Calibrate radar at 70 cm", (right_w - 12) / 2, 52);  // where the user sits
    _cal_far  = button(cal, "at 1 m", (right_w - 12) / 2, 52);

    // The body camera (2026-12-04): the Pi takes the picture and Claude answers.
    lv_obj_t* cam = plain(controls);
    lv_obj_set_size(cam, LV_PCT(100), 56);
    row(cam, 12);
    // Three in the row since 2026-12-07: hold the head still (red while on, like privacy).
    const int32_t third = (right_w - 24) / 3;
    _cam_what = button(cam, BODY_SYMBOL_CAMERA " What is this?", third, 52);
    _cam_scan = button(cam, BODY_SYMBOL_CAMERA " Scan", third, 52);
    _still    = button(cam, "Head still", third, 52);
    lv_obj_add_flag(_still, LV_OBJ_FLAG_CHECKABLE);
    lv_obj_set_style_bg_color(_still, lv_color_hex(0xD04040), LV_STATE_CHECKED);
    lv_obj_remove_event_cb(_still, onEvent);
    lv_obj_add_event_cb(_still, onEvent, LV_EVENT_VALUE_CHANGED, this);

    lv_obj_set_hidden(_root, true);
}

lv_obj_t* MenuView::section(lv_obj_t* parent, const char* title)
{
    lv_obj_t* box = plain(parent);
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    column(box, 2);
    label(box, &body_font_14, kHeading, title);
    return box;
}

lv_obj_t* MenuView::line(lv_obj_t* parent)
{
    lv_obj_t* l = label(parent, &body_font_16, kText);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}

lv_obj_t* MenuView::sliderRow(lv_obj_t* parent, const char* name, int32_t min, int32_t max, lv_obj_t** value)
{
    lv_obj_t* r = plain(parent);
    lv_obj_set_size(r, LV_PCT(100), 48);
    row(r, 16);
    lv_obj_t* n = label(r, &body_font_16, kText, name);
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

    *value = label(r, &body_font_16, 0xFFFFFF, "");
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
    label(parent, &body_font_16, kText, name);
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
    lv_obj_t* l = label(b, &body_font_16, 0xFFFFFF, text);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, onEvent, LV_EVENT_CLICKED, this);
    return b;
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
    if (m.small_talk < 0) {
        lv_obj_add_state(_small_talk, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(_small_talk, LV_STATE_DISABLED);
        if (!lv_obj_has_state(_small_talk, LV_STATE_PRESSED) &&
            lv_obj_has_state(_small_talk, LV_STATE_CHECKED) != (m.small_talk == 1)) {
            lv_obj_set_state(_small_talk, LV_STATE_CHECKED, m.small_talk == 1);
        }
    }
    if (m.still < 0) {
        lv_obj_add_state(_still, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(_still, LV_STATE_DISABLED);
        if (!lv_obj_has_state(_still, LV_STATE_PRESSED) &&
            lv_obj_has_state(_still, LV_STATE_CHECKED) != (m.still == 1)) {
            lv_obj_set_state(_still, LV_STATE_CHECKED, m.still == 1);
        }
    }
    lv_obj_t* still_label = lv_obj_get_child(_still, 0);
    const char* still_text = m.still == 1 ? "Head still: on" : "Head still";
    if (std::strcmp(lv_label_get_text(still_label), still_text) != 0) lv_label_set_text(still_label, still_text);
    if (m.follow < 0) {
        lv_obj_add_state(_follow, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(_follow, LV_STATE_DISABLED);
        if (!lv_obj_has_state(_follow, LV_STATE_PRESSED) &&
            lv_obj_has_state(_follow, LV_STATE_CHECKED) != (m.follow == 1)) {
            lv_obj_set_state(_follow, LV_STATE_CHECKED, m.follow == 1);
        }
    }
    if (!lv_dropdown_is_open(_status_bar) && lv_dropdown_get_selected(_status_bar) != m.status_layout) {
        lv_dropdown_set_selected(_status_bar, m.status_layout);
    }
    if (lv_obj_has_state(_mute, LV_STATE_CHECKED) != m.muted) {
        lv_obj_set_state(_mute, LV_STATE_CHECKED, m.muted);
    }
    if (lv_obj_has_state(_privacy, LV_STATE_CHECKED) != m.privacy) {
        lv_obj_set_state(_privacy, LV_STATE_CHECKED, m.privacy);
    }
    lv_obj_set_state(_cal_near, LV_STATE_DISABLED, !m.session);
    lv_obj_set_state(_cam_what, LV_STATE_DISABLED, !m.camera);
    lv_obj_set_state(_cam_scan, LV_STATE_DISABLED, !m.camera);
    lv_obj_set_state(_cal_far, LV_STATE_DISABLED, !m.session);
    _plot.setTargets(m.frame, m.radar_live);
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
    } else if (t == self->_small_talk) {
        c.small_talk = lv_obj_has_state(t, LV_STATE_CHECKED) ? 1 : 0;
    } else if (t == self->_follow) {
        c.follow = lv_obj_has_state(t, LV_STATE_CHECKED) ? 1 : 0;
    } else if (t == self->_still) {
        c.still = lv_obj_has_state(t, LV_STATE_CHECKED) ? 1 : 0;
    } else if (t == self->_status_bar) {
        c.status_layout = static_cast<int>(lv_dropdown_get_selected(t));
    } else if (t == self->_cam_what) {
        c.camera = 1;
    } else if (t == self->_cam_scan) {
        c.camera = 2;
    } else if (t == self->_cal_near) {
        c.calibrate_cm = 70;
    } else if (t == self->_cal_far) {
        c.calibrate_cm = 100;
    }
}
