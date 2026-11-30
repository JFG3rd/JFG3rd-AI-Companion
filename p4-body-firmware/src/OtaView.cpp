#include "OtaView.h"

#include <cstdio>

void OtaView::create(lv_obj_t* layer, int32_t w, int32_t h)
{
    _root = lv_obj_create(layer);
    lv_obj_remove_style_all(_root);
    lv_obj_set_pos(_root, 0, 0);
    lv_obj_set_size(_root, w, h);
    lv_obj_set_style_bg_opa(_root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(_root, lv_color_hex(0x0A1A33), 0);
    lv_obj_set_clickable(_root, true);  // swallows touches: nothing to press during an update
    lv_obj_set_scrollable(_root, false);
    lv_obj_set_flex_flow(_root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(_root, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(_root, 24, 0);

    _title = lv_label_create(_root);
    lv_obj_set_style_text_font(_title, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(_title, lv_color_hex(0xFFFFFF), 0);

    _bar = lv_bar_create(_root);
    lv_obj_set_size(_bar, w * 6 / 10, 28);
    lv_bar_set_range(_bar, 0, 100);
    lv_obj_set_style_bg_color(_bar, lv_color_hex(0x22344F), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(_bar, lv_color_hex(0x3C78FF), LV_PART_INDICATOR);
    lv_obj_set_style_radius(_bar, 14, LV_PART_MAIN);
    lv_obj_set_style_radius(_bar, 14, LV_PART_INDICATOR);

    _pct = lv_label_create(_root);
    lv_obj_set_style_text_font(_pct, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(_pct, lv_color_hex(0xFFFFFF), 0);

    _note = lv_label_create(_root);
    lv_obj_set_style_text_font(_note, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(_note, lv_color_hex(0xC8D2DC), 0);
    lv_obj_set_style_text_align(_note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(_note, w * 8 / 10);
    lv_label_set_long_mode(_note, LV_LABEL_LONG_WRAP);

    lv_obj_set_hidden(_root, true);
}

void OtaView::show(State state, size_t got, size_t total)
{
    if (!_root) {
        return;
    }
    const int pct = total ? static_cast<int>(got * 100 / total) : 0;
    if (state == _state && (state != State::Receiving || pct == _shown_pct)) {
        return;  // nothing new: keep the screen still
    }
    if (state != _state) {
        _state = state;
        lv_obj_set_hidden(_root, state == State::Hidden);
        switch (state) {
            case State::Receiving:
                lv_label_set_text(_title, LV_SYMBOL_DOWNLOAD "  Updating firmware");
                lv_label_set_text(_note, "Keep the body switched on. It restarts by itself when the update is in.");
                break;
            case State::Done:
                lv_label_set_text(_title, LV_SYMBOL_OK "  Update installed");
                lv_label_set_text(_note, "Restarting now; back in about 15 seconds.");
                break;
            case State::Failed:
                lv_label_set_text(_title, LV_SYMBOL_WARNING "  Update failed");
                lv_label_set_text(_note, "Nothing changed: the body keeps its current firmware.");
                break;
            case State::Hidden:
            default:
                return;
        }
    }
    _shown_pct = pct;
    lv_bar_set_value(_bar, pct, LV_ANIM_OFF);
    char t[8];
    std::snprintf(t, sizeof(t), "%d %%", pct);
    lv_label_set_text(_pct, t);
}
