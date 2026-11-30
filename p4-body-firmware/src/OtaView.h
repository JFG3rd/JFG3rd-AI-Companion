// OtaView: the full-screen notice while new firmware arrives over Wi-Fi, on
// LVGL's top layer above everything else (the menu included). Shows the
// progress, then "restarting" or why it failed. Every call must hold the LVGL
// lock.
#pragma once

#include <cstddef>

#include "lvgl.h"

class OtaView {
public:
    enum class State { Hidden, Receiving, Done, Failed };

    void create(lv_obj_t* layer, int32_t w, int32_t h);
    void show(State state, size_t got, size_t total);

private:
    lv_obj_t* _root  = nullptr;
    lv_obj_t* _title = nullptr;
    lv_obj_t* _bar   = nullptr;
    lv_obj_t* _pct   = nullptr;
    lv_obj_t* _note  = nullptr;
    State _state     = State::Hidden;
    int _shown_pct   = -1;
};
