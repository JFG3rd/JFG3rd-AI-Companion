// CaptionView: captions under the body figure (user, 2026-12-01): what the robot says and
// what it heard ("You: ..."), centred under the figure just above the status bar, the box
// as wide as the text needs. Two styles (the panel's choice, sent with each caption):
//   plain  a dark strip, white text (blue for what it heard);
//   comic  a white speech bubble with a black outline and a tail up to the robot for what it
//          says, and a pale yellow narration box for what it heard.
// Up to four lines; a longer text ends in "...". Every call must hold the LVGL lock.
#pragma once

#include "BodyLayout.h"
#include "lvgl.h"

class CaptionView {
public:
    void create(lv_obj_t* screen, const body::BodyLayout& layout);
    void show(const char* text, bool you, bool comic);
    void hide();

private:
    lv_obj_t* _tail  = nullptr;  // a diamond behind the bubble's top edge: its upper half is the tail
    lv_obj_t* _box   = nullptr;
    lv_obj_t* _label = nullptr;
    body::Rect _area;
    int32_t _center_x = 0;  // under the figure's neck
    bool _shown       = false;
};
