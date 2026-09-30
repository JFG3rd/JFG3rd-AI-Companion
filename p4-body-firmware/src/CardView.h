// CardView: the card (display_show card:"text", or card:"prompt" with up to
// three buttons along its bottom, placed by body::promptButtons()). Every call
// must hold the LVGL lock. Lifetime (ttl, clear by id) is decided by
// body::CardModel; taps are hit-tested by the app task with promptButtonAt().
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
    // labels: n button labels (0 = a text card). pressed: the button to show as
    // tapped (-1 none) until the next show.
    void show(const char* title, const char* text, const body::Rect& where, const char* const* labels = nullptr,
              int n = 0, int pressed = -1);
    void hide();

private:
    lv_obj_t* _panel = nullptr;
    lv_obj_t* _title = nullptr;
    lv_obj_t* _text  = nullptr;
    lv_obj_t* _buttons[body::kMaxPromptButtons] = {};
    lv_obj_t* _button_labels[body::kMaxPromptButtons] = {};
};
