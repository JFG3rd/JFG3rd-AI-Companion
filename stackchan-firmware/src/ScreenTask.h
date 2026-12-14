// ScreenTask: the one task that draws on the head's display.
//
// Drawing a face frame takes 30-40 ms on the CoreS3, which used to stall the
// main loop (radar, gaze, network) for that long. The loop now only computes
// what to show and publishes it; this task, on the other core, draws the
// newest frame it was given (older ones are simply replaced, never queued).
// Nothing else may touch M5GFX: the face, the status screen and face style
// changes all go through here.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdint>

#include "FaceEngine.h"
#include "FaceParams.h"
#include "StatusView.h"

class ScreenTask {
public:
    bool begin(FaceEngine& face, StatusView& view, int core, uint32_t stack, UBaseType_t priority);

    // The newest face frame (per-eye closure in FaceParams' eyes is applied by FaceEngine).
    // `marks`: FaceEngine::kMark* (muted, privacy, camera), drawn right of the face.
    void showFace(const face::FaceParams& p, float closure, uint8_t marks = 0);
    // The status screen; `ip` is copied (the caller's buffer may go away).
    void showStatus(const StatusModel& m, const char* ip);
    // Applied before the next frame, which is then drawn in full.
    void setStyle(const FaceStyle& st);

    // The screen as it is now (the combined screenshot, 2026-12-13), RGB565 big-endian into `dst`; from
    // any task but this one, which makes it between frames. 200 with w and h set; 409: the status screen
    // is up (no picture of it); 503: no frame yet; 504: the task did not get to it within `timeout_ms`.
    int grab(uint8_t* dst, size_t cap, int& w, int& h, uint32_t timeout_ms);

    // Frames drawn and the slowest one since the last call (then reset).
    uint32_t takeFrames() { return _frames.exchange(0); }
    uint32_t takeSlowestUs() { return _slowest_us.exchange(0); }
    // Face frames since the last call: their total time, the part spent pushing, the pixels pushed.
    void takeFaceTotals(uint32_t& frames, uint32_t& total_us, uint32_t& push_us, uint32_t& pixels)
    {
        frames   = _face_frames.exchange(0);
        total_us = _face_us.exchange(0);
        push_us  = _push_us.exchange(0);
        pixels   = _push_px.exchange(0);
    }

private:
    static void entry(void* arg);
    void run();

    struct Request {
        bool status = false;
        face::FaceParams params;
        float closure = 0.0f;
        uint8_t marks = 0;
        StatusModel model;
        char ip[16] = "";
    };

    FaceEngine* _face        = nullptr;
    StatusView* _view        = nullptr;
    TaskHandle_t _task       = nullptr;
    SemaphoreHandle_t _mutex = nullptr;
    Request _pending;
    bool _have_pending       = false;
    FaceStyle _style;
    bool _style_pending      = false;
    // A screenshot asked for: taken under _mutex, so the asker can give up without the buffer going away
    // while it is being written.
    SemaphoreHandle_t _grab_one  = nullptr;  // one screenshot at a time
    SemaphoreHandle_t _grab_done = nullptr;
    uint8_t* _grab_dst  = nullptr;
    size_t _grab_cap    = 0;
    int _grab_result    = 0, _grab_w = 0, _grab_h = 0;
    bool _showing_status = true;  // the task's own: the status screen is up
    std::atomic<uint32_t> _frames{0};
    std::atomic<uint32_t> _slowest_us{0};
    std::atomic<uint32_t> _face_frames{0}, _face_us{0}, _push_us{0}, _push_px{0};
};
