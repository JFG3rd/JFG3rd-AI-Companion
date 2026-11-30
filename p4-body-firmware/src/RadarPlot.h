// RadarPlot: a top-down view of what the LD2450 sees, from the sensor at the
// bottom centre (raw sensor coordinates, rings at fixed distances, its ~±60°
// field of view). Draws the live targets, and optionally the marks the Pi sends
// during the radar calibration (radar_view): the person's path, where it thinks
// the person is, and the fitted line. Used by the menu and the radar card.
// Every call must hold the LVGL lock.
#pragma once

#include <cstdint>

#include "LD2450Parser.h"
#include "Protocol.h"
#include "lvgl.h"

class RadarPlot {
public:
    void create(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, int32_t h, float range_mm);
    void setHidden(bool hidden);
    // live = the frame is fresh; otherwise no targets are drawn.
    void setTargets(const ld2450::Frame& frame, bool live);
    void setMarks(const proto::RadarViewUpdate& marks);

private:
    lv_point_precise_t toPlot(int32_t x_mm, int32_t y_mm) const;

    lv_obj_t* _root    = nullptr;
    lv_obj_t* _caption = nullptr;
    lv_obj_t* _targets[ld2450::kMaxTargets] = {};
    lv_obj_t* _path    = nullptr;
    lv_obj_t* _line    = nullptr;
    lv_obj_t* _you     = nullptr;
    // lv_line keeps a pointer to its points: they live here.
    lv_point_precise_t _fov[2][2] = {};
    lv_point_precise_t _path_pts[proto::kRadarPathMax] = {};
    lv_point_precise_t _line_pts[2] = {};
    float _range_mm   = 6000.0f;
    int32_t _w = 0, _h = 0;
    int32_t _sensor_x = 0, _sensor_y = 0;
    float _px_per_mm  = 0.0f;
    int _people       = -1;  // caption last written
};
