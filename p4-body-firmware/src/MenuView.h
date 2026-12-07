// MenuView: the body's own menu, full screen on LVGL's top layer (it survives
// the screen rebuild after a look change). Left: the body's status, like the
// head's status screen (device, network, Pi, head, radar, audio). Right: a
// top-down plot of the radar targets, and the body's controls (speaker volume
// and mute, privacy, brightness, radar calibration).
//
// Every call must hold the LVGL lock. The widgets' own events run in the LVGL
// task, which holds the lock too: they only record what changed, and the app
// collects it with take() during its render.
#pragma once

#include <cstdint>

#include "LD2450Parser.h"
#include "RadarPlot.h"
#include "lvgl.h"

struct MenuInfo {
    char device[96]      = "";  // board, firmware, slot, build date
    char network[128]    = "";  // Wi-Fi line and signal
    char pi[96]          = "";
    char head[64]        = "";
    char uptime[64]      = "";  // uptime and why the board last started
    char health[64]      = "";  // fps and free memory
    char audio[64]       = "";  // the voice link
    char radar[128]      = "";  // status, rate, frame counts, forwarding
    ld2450::Frame frame;        // targets to plot (sensor coordinates)
    bool radar_live      = false;  // the frame is fresh: plot its targets
    uint8_t volume       = 70;
    bool muted           = false;
    bool privacy         = false;
    uint8_t brightness   = 100;
    bool session         = false;  // calibration needs the Pi
    uint8_t status_layout = 0;     // proto::StatusLayout
    int8_t small_talk     = -1;    // 1 on, 0 off, -1 unknown (no Pi): the switch is disabled
    int8_t follow         = -1;    // the head follows people: 1 on, 0 off, -1 unknown (no head): disabled
    int8_t still          = -1;    // the head holds still: 1 on, 0 off, -1 unknown (no head): disabled
    bool camera           = false; // a camera is there (and the Pi): its buttons work
};

// What the user changed since the last take(); -1 = unchanged.
struct MenuChanges {
    bool close        = false;
    int volume        = -1;
    int brightness    = -1;
    int muted         = -1;
    int privacy       = -1;
    int status_layout = -1;  // proto::StatusLayout chosen in the menu
    int small_talk    = -1;  // the small talk switch: 1 on, 0 off
    int follow        = -1;  // the follow people switch: 1 on, 0 off
    int still         = -1;  // the head still button: 1 hold still, 0 move again
    int calibrate_cm  = 0;   // 70 or 100: start the radar calibration with the line that far away
    int camera        = 0;   // 1 "What is this?", 2 "Scan" (the Pi takes the picture)
    bool touched      = false;  // any interaction (keeps the menu open)
};

class MenuView {
public:
    void create(lv_obj_t* layer, int32_t w, int32_t h, float plot_range_mm);
    void setOpen(bool open);
    bool open() const { return _open; }
    void update(const MenuInfo& m);
    MenuChanges take();

private:
    static void onEvent(lv_event_t* e);
    lv_obj_t* section(lv_obj_t* parent, const char* title);  // returns the column to add lines to
    lv_obj_t* line(lv_obj_t* parent);
    lv_obj_t* sliderRow(lv_obj_t* parent, const char* name, int32_t min, int32_t max, lv_obj_t** value);
    lv_obj_t* switchRow(lv_obj_t* parent, const char* name);
    lv_obj_t* button(lv_obj_t* parent, const char* text, int32_t w, int32_t h);

    bool _open = false;
    MenuChanges _changes;

    lv_obj_t* _root   = nullptr;
    lv_obj_t* _close  = nullptr;
    lv_obj_t* _device = nullptr;
    lv_obj_t* _network = nullptr;
    lv_obj_t* _pi     = nullptr;
    lv_obj_t* _head   = nullptr;
    lv_obj_t* _uptime = nullptr;
    lv_obj_t* _health = nullptr;
    lv_obj_t* _audio  = nullptr;
    lv_obj_t* _radar  = nullptr;

    RadarPlot _plot;

    lv_obj_t* _volume = nullptr;
    lv_obj_t* _volume_value = nullptr;
    lv_obj_t* _brightness = nullptr;
    lv_obj_t* _brightness_value = nullptr;
    lv_obj_t* _mute    = nullptr;
    lv_obj_t* _privacy = nullptr;
    lv_obj_t* _cal_near = nullptr;
    lv_obj_t* _cal_far = nullptr;
    lv_obj_t* _cam_what = nullptr;
    lv_obj_t* _cam_scan = nullptr;
    lv_obj_t* _status_bar = nullptr;  // the status bar's layout (a drop-down)
    lv_obj_t* _small_talk = nullptr;  // Claude's small talk (the Pi's setting)
    lv_obj_t* _follow     = nullptr;  // the head follows people (the head's setting, via the Pi)
    lv_obj_t* _still      = nullptr;  // hold the head still (a toggle button; the head's setting, via the Pi)
};
