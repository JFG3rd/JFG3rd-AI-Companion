#include "ScreenTask.h"

#include "RunLog.h"

#include <esp_log.h>
#include <esp_timer.h>

#include <cstdio>

namespace {
const char* TAG = "screen";
}

bool ScreenTask::begin(FaceEngine& face, StatusView& view, int core, uint32_t stack, UBaseType_t priority)
{
    _face  = &face;
    _view  = &view;
    _mutex     = xSemaphoreCreateMutex();
    _grab_one  = xSemaphoreCreateMutex();
    _grab_done = xSemaphoreCreateBinary();
    if (!_mutex || !_grab_one || !_grab_done) return false;
    if (xTaskCreatePinnedToCore(entry, "screen", stack, this, priority, &_task, core) != pdPASS) {
        ESP_LOGE(TAG, "could not start the screen task");
        return false;
    }
    return true;
}

void ScreenTask::showFace(const face::FaceParams& p, float closure, uint8_t marks)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    _pending.status  = false;
    _pending.marks   = marks;
    _pending.params  = p;
    _pending.closure = closure;
    _have_pending    = true;
    xSemaphoreGive(_mutex);
    xTaskNotifyGive(_task);
}

int ScreenTask::grab(uint8_t* dst, size_t cap, int& w, int& h, uint32_t timeout_ms)
{
    if (!_task || !dst) return 503;
    xSemaphoreTake(_grab_one, portMAX_DELAY);
    xSemaphoreTake(_grab_done, 0);  // nothing left over from one given up on
    xSemaphoreTake(_mutex, portMAX_DELAY);
    _grab_dst    = dst;
    _grab_cap    = cap;
    _grab_result = 504;
    xSemaphoreGive(_mutex);
    xTaskNotifyGive(_task);
    xSemaphoreTake(_grab_done, pdMS_TO_TICKS(timeout_ms));
    xSemaphoreTake(_mutex, portMAX_DELAY);  // the task is not writing into dst now, and will not
    _grab_dst      = nullptr;
    const int code = _grab_result;
    w              = _grab_w;
    h              = _grab_h;
    xSemaphoreGive(_mutex);
    xSemaphoreGive(_grab_one);
    return code;
}

void ScreenTask::showStatus(const StatusModel& m, const char* ip)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    _pending.status = true;
    _pending.model  = m;
    std::snprintf(_pending.ip, sizeof(_pending.ip), "%s", ip ? ip : "");
    _have_pending = true;
    xSemaphoreGive(_mutex);
    xTaskNotifyGive(_task);
}

void ScreenTask::setStyle(const FaceStyle& st)
{
    xSemaphoreTake(_mutex, portMAX_DELAY);
    _style         = st;
    _style_pending = true;
    xSemaphoreGive(_mutex);
    xTaskNotifyGive(_task);
}

void ScreenTask::entry(void* arg)
{
    static_cast<ScreenTask*>(arg)->run();
}

void ScreenTask::run()
{
    Request req;
    FaceStyle style;
    bool last_status = true;  // the first face frame is drawn in full
    runlog::watchTask();      // a screen task stuck for 30 s (a lock never released): panic, dump
    for (;;) {
        runlog::feed();
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        bool have = false, restyle = false;
        xSemaphoreTake(_mutex, portMAX_DELAY);
        if (_grab_dst) {  // the screen as the last frame left it, before the next one
            if (_showing_status) {
                _grab_result = 409;
            } else {
                _grab_result = _face->snapshot(_grab_dst, _grab_cap, _grab_w, _grab_h) ? 200 : 503;
            }
            _grab_dst = nullptr;
            xSemaphoreGive(_grab_done);
        }
        if (_have_pending) {
            req           = _pending;
            _have_pending = false;
            have          = true;
        }
        if (_style_pending) {
            style          = _style;
            _style_pending = false;
            restyle        = true;
        }
        xSemaphoreGive(_mutex);

        if (restyle) _face->setStyle(style);  // FaceEngine redraws everything on the next frame
        if (!have) continue;

        const int64_t t0 = esp_timer_get_time();
        bool drawn       = false;
        if (req.status) {
            req.model.ip = req.ip;  // our own copy of the string
            _view->render(req.model);
            drawn = true;
        } else {
            _face->setMarks(req.marks);
            drawn = _face->render(req.params, req.closure, last_status);
            if (drawn) {
                ++_face_frames;
                _face_us += _face->lastFrameUs();
                _push_us += _face->lastPushUs();
                _push_px += _face->lastPushPixels();
            }
        }
        last_status = req.status;
        if (drawn) _showing_status = req.status;
        if (drawn) {
            ++_frames;
            const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - t0);
            uint32_t prev     = _slowest_us.load();
            while (us > prev && !_slowest_us.compare_exchange_weak(prev, us)) {
            }
        }
        vTaskDelay(1);  // let the idle task run (task watchdog), even when frames keep coming
    }
}
