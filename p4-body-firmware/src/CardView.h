// CardView: the text card (display_show card:"text"). Every call must hold the
// LVGL lock. Lifetime (ttl, clear by id) is decided by body::CardModel.
//
// Fonts are LVGL's Montserrat, which covers ASCII and Latin-1 only: other
// characters show as boxes until a font with more glyphs is added.
#pragma once

#include "BodyLayout.h"
#include "lvgl.h"

class CardView {
public:
    void create(lv_obj_t* screen);
    // Show in `where`: layout.card beside the body, or layout.card_full.
    void show(const char* title, const char* text, const body::Rect& where);
    void hide();

private:
    lv_obj_t* _panel = nullptr;
    lv_obj_t* _title = nullptr;
    lv_obj_t* _text  = nullptr;
};
