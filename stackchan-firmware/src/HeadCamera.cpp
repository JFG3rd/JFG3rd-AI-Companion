#include "HeadCamera.h"

#include <Arduino.h>
#include <driver/i2c_master.h>
#include <esp_cam_ctlr.h>
#include <esp_cam_ctlr_dvp.h>
#include <esp_cam_sensor.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_jpeg_enc.h>
#include <esp_log.h>
extern "C" {
#include <esp_sccb_i2c.h>  // no extern "C" guard of its own
}
#include <esp_sccb_intf.h>
#include <gc0308.h>

#include <cstdio>
#include <cstring>

#include "Config.h"

static const char* TAG = "HeadCamera";

namespace {

constexpr int kPhotoW = 640, kPhotoH = 480;
constexpr int kLiveW = 320, kLiveH = 240;
constexpr uint32_t kProbeAfterMs = 4000;  // look for the sensor a little after start (not during boot)

constexpr size_t kFrameBytes  = kPhotoW * kPhotoH * 2;  // YUV422 (YUYV): 2 bytes a pixel
constexpr size_t kPhotoJpegMax = 160 * 1024;

// A JPEG of a YUV422 (YUYV) image, the GC0308's only format in this framework build; out is PSRAM the
// caller frees.
bool encodeJpeg(const uint8_t* yuyv, int w, int h, int quality, uint8_t** out, size_t* out_len, size_t cap)
{
    jpeg_enc_config_t cfg = DEFAULT_JPEG_ENC_CONFIG();
    cfg.width       = w;
    cfg.height      = h;
    cfg.src_type    = JPEG_PIXEL_FORMAT_YCbYCr;  // YUYV
    cfg.subsampling = JPEG_SUBSAMPLE_420;
    cfg.quality     = static_cast<uint8_t>(quality);
    cfg.task_enable = false;
    jpeg_enc_handle_t enc = nullptr;
    if (jpeg_enc_open(&cfg, &enc) != JPEG_ERR_OK) return false;
    auto* buf = static_cast<uint8_t*>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM));
    int len   = 0;
    const bool ok = buf && jpeg_enc_process(enc, yuyv, w * h * 2, buf, static_cast<int>(cap), &len) == JPEG_ERR_OK &&
                    len > 0;
    jpeg_enc_close(enc);
    if (!ok) {
        free(buf);
        return false;
    }
    *out     = buf;
    *out_len = static_cast<size_t>(len);
    return true;
}

uint32_t nowMs() { return millis(); }

// Half the GC0308's pixel clock (register 0x28 bits 6:4 = 1, page 0; esp32-camera does the same on the
// ESP32): 640x480 at ~8 frames a second instead of 16. At full speed the DVP's DMA straight into PSRAM lost
// bytes whenever the display and Wi-Fi used PSRAM too (torn, shifted frames, 2026-12-06).
esp_err_t halvePixelClock(esp_cam_sensor_device_t* dev)
{
    esp_cam_sensor_reg_val_t page = {};
    page.regaddr = 0xfe;
    page.value   = 0x00;
    esp_err_t err = esp_cam_sensor_ioctl(dev, ESP_CAM_SENSOR_IOC_S_REG, &page);
    if (err != ESP_OK) return err;
    esp_cam_sensor_reg_val_t div = {};
    div.regaddr = 0x28;
    div.value   = 0x10;
    return esp_cam_sensor_ioctl(dev, ESP_CAM_SENSOR_IOC_S_REG, &div);
}

}  // namespace

// In the controller's interrupt: the buffer for the next frame (neither the one just finished, which
// becomes the newest, nor the one the task reads).
bool IRAM_ATTR HeadCamera::onNewTrans(void* t, void* self)
{
    auto* c     = static_cast<HeadCamera*>(self);
    auto* trans = static_cast<esp_cam_ctlr_trans_t*>(t);
    const int fill = c->_filling, busy = c->_busy;
    int pick       = 0;
    for (int k = 0; k < kBufs; ++k) {
        if (k != fill && k != busy) {
            pick = k;
            break;
        }
    }
    c->_filling   = pick;
    trans->buffer = c->_bufs[pick];
    trans->buflen = kFrameBytes;
    return false;
}

// In the controller's interrupt: a frame is complete.
bool IRAM_ATTR HeadCamera::onFinished(void* t, void* self)
{
    auto* c     = static_cast<HeadCamera*>(self);
    auto* trans = static_cast<esp_cam_ctlr_trans_t*>(t);
    if (trans->received_size < kFrameBytes) return false;  // a broken frame: skipped
    if (c->_skip > 0) {  // captured while the task was encoding: the DMA may have lost bytes
        c->_skip = c->_skip - 1;
        return false;
    }
    for (int k = 0; k < kBufs; ++k) {
        if (trans->buffer == c->_bufs[k]) c->_ready = k;
    }
    BaseType_t woken = pdFALSE;
    if (c->_task) vTaskNotifyGiveFromISR(c->_task, &woken);
    return woken == pdTRUE;
}

namespace {
bool IRAM_ATTR dvpNewTrans(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t* t, void* self);
bool IRAM_ATTR dvpFinished(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t* t, void* self);
}  // namespace

void HeadCamera::begin()
{
    _use  = xSemaphoreCreateBinary();
    _done = xSemaphoreCreateBinary();
    xSemaphoreGive(_use);
    _live_jpeg = static_cast<uint8_t*>(heap_caps_malloc(kLiveFrameMax, MALLOC_CAP_SPIRAM));
    _live_rgb  = static_cast<uint8_t*>(heap_caps_malloc(kLiveW * kLiveH * 2, MALLOC_CAP_SPIRAM));
    if (!_live_jpeg || !_live_rgb) {
        ESP_LOGE(TAG, "no PSRAM for the live view");
    }
    // Stack in PSRAM (internal RAM is the scarce thing on the head); core 1 beside the main loop (see
    // CAM_TASK_CORE: core 0 has no room for the encoding).
    if (xTaskCreatePinnedToCoreWithCaps(entry, "camera", 8192, this, config::CAM_TASK_PRIORITY, &_task,
                                        config::CAM_TASK_CORE,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "could not start the camera task");
    }
}

void HeadCamera::entry(void* arg) { static_cast<HeadCamera*>(arg)->run(); }

const char* HeadCamera::mode() const
{
    if (!_open.load()) return "idle";
    if (_photo.load()) return "photo";
    if (_viewers.load() > 0) return "live";
    return "open";
}

void HeadCamera::setPrivacy(bool on)
{
    _privacy.store(on);
    _privacy_known.store(true);
    if (on && _task) xTaskNotifyGive(_task);  // close at once
}

void HeadCamera::setLink(bool up)
{
    if (up == _link.load()) return;
    _link.store(up);
    if (!up) _privacy_known.store(false);  // a new session must say it again
    if (_task) xTaskNotifyGive(_task);
}

// ------------------------------------------------------------------ callers (httpd task)

HeadCamera::Result HeadCamera::take(const uint8_t** jpeg, size_t* len, uint32_t timeout_ms)
{
    if (!_present.load()) return Result::NoCamera;
    if (!allowed()) return Result::Privacy;
    if (xSemaphoreTake(_use, 0) != pdTRUE) return Result::Busy;
    xSemaphoreTake(_done, 0);  // a stale "finished" from a caller that gave up
    _photo.store(true);
    xTaskNotifyGive(_task);
    if (xSemaphoreTake(_done, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        _abandoned.store(true);  // still working: the task frees the camera when it is done
        return Result::Failed;
    }
    const auto r = static_cast<Result>(_result.load());
    if (r != Result::Ok) {
        xSemaphoreGive(_use);
        return r;
    }
    *jpeg = _jpeg;
    *len  = _jpeg_len;
    return Result::Ok;
}

void HeadCamera::done()
{
    if (_jpeg) {
        free(_jpeg);
        _jpeg = nullptr;
    }
    xSemaphoreGive(_use);
}

HeadCamera::Result HeadCamera::liveBegin()
{
    if (!_present.load()) return Result::NoCamera;
    if (!allowed()) return Result::Privacy;
    if (!_live_jpeg || !_live_rgb) return Result::Failed;
    if (_viewers.fetch_add(1) >= kMaxViewers) {
        _viewers.fetch_sub(1);
        return Result::Busy;
    }
    xTaskNotifyGive(_task);
    return Result::Ok;
}

void HeadCamera::liveEnd() { _viewers.fetch_sub(1); }

void HeadCamera::setPose(float yaw_deg, float pitch_deg)
{
    _pose_yaw_c.store(static_cast<int32_t>(yaw_deg * 100.0f));
    _pose_pitch_c.store(static_cast<int32_t>(pitch_deg * 100.0f));
}

int HeadCamera::liveFrame(uint8_t* dst, size_t cap, size_t* len, uint32_t* seq, uint32_t timeout_ms, Stamp* stamp)
{
    const uint32_t until = nowMs() + timeout_ms;
    while (static_cast<int32_t>(until - nowMs()) > 0) {
        if (!allowed()) return -1;
        if (_live_seq.load() != *seq) {
            std::lock_guard<std::mutex> lock(_live_mutex);
            if (_live_len == 0 || _live_len > cap) return 0;
            std::memcpy(dst, _live_jpeg, _live_len);
            *len = _live_len;
            *seq = _live_seq.load();
            if (stamp) *stamp = _live_stamp;
            return 1;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return 0;
}

// ------------------------------------------------------------------ the task

bool HeadCamera::openCamera()
{
    const size_t free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (free_internal < kMinFreeInternal) {
        _error = "low internal RAM";
        ESP_LOGW(TAG, "not opening: %u bytes of internal RAM free", static_cast<unsigned>(free_internal));
        return false;
    }
    // The sensor on the internal bus (Wire1's i2c_master bus, port 1; HardwareInit).
    i2c_master_bus_handle_t bus = nullptr;
    if (i2c_master_get_bus_handle(static_cast<i2c_port_num_t>(config::INTERNAL_I2C_PORT), &bus) != ESP_OK || !bus) {
        _error = "the internal I2C bus is not open";
        ESP_LOGE(TAG, "the internal I2C bus is not open");
        return false;
    }
    sccb_i2c_config_t sc = {};
    sc.dev_addr_length   = I2C_ADDR_BIT_LEN_7;
    sc.device_address    = GC0308_SCCB_ADDR;
    sc.scl_speed_hz      = 100000;
    sc.addr_bits_width   = 8;
    sc.val_bits_width    = 8;
    esp_sccb_io_handle_t sccb = nullptr;
    if (sccb_new_i2c_io(bus, &sc, &sccb) != ESP_OK) {
        _error = "no SCCB device";
        ESP_LOGE(TAG, "no SCCB device");
        return false;
    }
    esp_cam_sensor_config_t cfg = {};
    cfg.sccb_handle  = sccb;
    cfg.reset_pin    = GPIO_NUM_NC;
    cfg.pwdn_pin     = GPIO_NUM_NC;
    cfg.xclk_pin     = GPIO_NUM_NC;  // the board's own clock
    cfg.xclk_freq_hz = 0;
    cfg.sensor_port  = ESP_CAM_SENSOR_DVP;
    esp_cam_sensor_device_t* dev = gc0308_detect(&cfg);
    if (!dev) {
        _error = "no GC0308 answered";
        ESP_LOGE(TAG, "no GC0308 answered");
        esp_sccb_del_i2c_io(sccb);
        return false;
    }
    // 640x480 YUV422 (YUYV) from the sensor's own list (the only format this framework build has).
    esp_cam_sensor_format_array_t formats = {};
    const esp_cam_sensor_format_t* fmt    = nullptr;
    if (esp_cam_sensor_query_format(dev, &formats) == ESP_OK) {
        for (uint32_t k = 0; k < formats.count; ++k) {
            const esp_cam_sensor_format_t& f = formats.format_array[k];
            if (f.format == ESP_CAM_SENSOR_PIXFORMAT_YUV422_YUYV && f.width == kPhotoW && f.height == kPhotoH) fmt = &f;
        }
    }
    int on = 1;
    static char why[200];
    esp_err_t step_err = ESP_OK;
    const char* step   = "";
    if (!fmt) {
        int n = std::snprintf(why, sizeof(why), "no 640x480 YUYV among %u:", static_cast<unsigned>(formats.count));
        for (uint32_t k = 0; k < formats.count && n > 0 && n < static_cast<int>(sizeof(why)) - 24; ++k) {
            const esp_cam_sensor_format_t& f = formats.format_array[k];
            n += std::snprintf(why + n, sizeof(why) - n, " %ux%u/f%d", f.width, f.height, static_cast<int>(f.format));
        }
    } else if ((step_err = esp_cam_sensor_set_format(dev, fmt)) != ESP_OK) {
        step = "set_format";
    } else if ((step_err = halvePixelClock(dev)) != ESP_OK) {
        step = "pixel clock";
    } else if ((step_err = esp_cam_sensor_ioctl(dev, ESP_CAM_SENSOR_IOC_S_STREAM, &on)) != ESP_OK) {
        step = "stream on";
    }
    if (step[0]) std::snprintf(why, sizeof(why), "%s: %s", step, esp_err_to_name(step_err));
    if (!fmt || step[0]) {
        _error = why;
        ESP_LOGE(TAG, "%s", why);
        esp_cam_sensor_del_dev(dev);
        esp_sccb_del_i2c_io(sccb);
        return false;
    }
    // The DVP controller: DMA into one PSRAM frame.
    esp_cam_ctlr_dvp_pin_config_t pins = {};
    pins.data_width = CAM_CTLR_DATA_WIDTH_8;
    const int data[8] = {config::CAM_PIN_D0, config::CAM_PIN_D1, config::CAM_PIN_D2, config::CAM_PIN_D3,
                         config::CAM_PIN_D4, config::CAM_PIN_D5, config::CAM_PIN_D6, config::CAM_PIN_D7};
    for (int k = 0; k < CAM_DVP_DATA_SIG_NUM; ++k) pins.data_io[k] = k < 8 ? static_cast<gpio_num_t>(data[k]) : GPIO_NUM_NC;
    pins.vsync_io = static_cast<gpio_num_t>(config::CAM_PIN_VSYNC);
    pins.de_io    = static_cast<gpio_num_t>(config::CAM_PIN_HREF);
    pins.pclk_io  = static_cast<gpio_num_t>(config::CAM_PIN_PCLK);
    pins.xclk_io  = GPIO_NUM_NC;
    esp_cam_ctlr_dvp_config_t dc = {};
    dc.ctlr_id               = 0;
    dc.clk_src               = CAM_CLK_SRC_DEFAULT;
    dc.h_res                 = kPhotoW;
    dc.v_res                 = kPhotoH;
    dc.input_data_color_type = CAM_CTLR_COLOR_YUV422;  // sizes the frame (16 bits); the bytes stay YUYV
    dc.cam_data_width        = 8;
    dc.bk_buffer_dis         = 1;  // our own frame buffer
    dc.external_xtal         = 1;  // the sensor has its own clock: no XCLK out
    dc.dma_burst_size        = 64;   // the S3's GDMA to PSRAM: at most 64
    dc.pin                   = &pins;
    esp_cam_ctlr_handle_t ctlr = nullptr;
    const esp_err_t dvp_err    = esp_cam_new_dvp_ctlr(&dc, &ctlr);
    if (dvp_err != ESP_OK) {
        std::snprintf(why, sizeof(why), "no DVP controller: %s", esp_err_to_name(dvp_err));
        _error = why;
        ESP_LOGE(TAG, "no DVP controller");
        on = 0;
        esp_cam_sensor_ioctl(dev, ESP_CAM_SENSOR_IOC_S_STREAM, &on);
        esp_cam_sensor_del_dev(dev);
        esp_sccb_del_i2c_io(sccb);
        return false;
    }
    bool have_bufs = true;
    for (int k = 0; k < kBufs; ++k) {
        if (!_bufs[k]) _bufs[k] = static_cast<uint8_t*>(esp_cam_ctlr_alloc_buffer(ctlr, kFrameBytes, MALLOC_CAP_SPIRAM));
        have_bufs = have_bufs && _bufs[k];
    }
    _filling = _ready = _busy = -1;
    esp_cam_ctlr_evt_cbs_t cbs = {};
    cbs.on_get_new_trans  = dvpNewTrans;
    cbs.on_trans_finished = dvpFinished;
    if (!have_bufs || esp_cam_ctlr_register_event_callbacks(ctlr, &cbs, this) != ESP_OK ||
        esp_cam_ctlr_enable(ctlr) != ESP_OK || esp_cam_ctlr_start(ctlr) != ESP_OK) {
        _error = "the DVP controller did not start";
        ESP_LOGE(TAG, "the DVP controller did not start");
        esp_cam_ctlr_del(ctlr);
        on = 0;
        esp_cam_sensor_ioctl(dev, ESP_CAM_SENSOR_IOC_S_STREAM, &on);
        esp_cam_sensor_del_dev(dev);
        esp_sccb_del_i2c_io(sccb);
        return false;
    }
    _error  = "";
    _sccb   = sccb;
    _sensor = dev;
    _ctlr   = ctlr;
    _open.store(true);
    _free_open.store(heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    ESP_LOGI(TAG, "open (%s): internal RAM free %u before, %u now", fmt->name ? fmt->name : "?",
             static_cast<unsigned>(free_internal), static_cast<unsigned>(_free_open.load()));
    return true;
}

void HeadCamera::closeCamera()
{
    if (!_open.load()) return;
    std::lock_guard<std::mutex> lock(_fb_mutex);  // never while the task waits for a frame
    _open.store(false);
    auto ctlr = static_cast<esp_cam_ctlr_handle_t>(_ctlr);
    esp_cam_ctlr_stop(ctlr);
    esp_cam_ctlr_disable(ctlr);
    esp_cam_ctlr_del(ctlr);
    auto* dev = static_cast<esp_cam_sensor_device_t*>(_sensor);
    int off   = 0;
    esp_cam_sensor_ioctl(dev, ESP_CAM_SENSOR_IOC_S_STREAM, &off);
    esp_cam_sensor_del_dev(dev);
    esp_sccb_del_i2c_io(static_cast<esp_sccb_io_handle_t>(_sccb));
    _ctlr = _sensor = _sccb = nullptr;
    ESP_LOGI(TAG, "closed: internal RAM free %u",
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
}

void HeadCamera::finishPhoto(Result r)
{
    _result.store(static_cast<uint8_t>(r));
    _photo.store(false);
    if (r == Result::Ok) _pictures.fetch_add(1);
    xSemaphoreGive(_done);
    if (_abandoned.exchange(false)) {  // the caller gave up waiting: free the camera only now
        xSemaphoreTake(_done, 0);
        if (_jpeg) {
            free(_jpeg);
            _jpeg = nullptr;
        }
        xSemaphoreGive(_use);
    }
}

// 640x480 -> 320x240 YUYV: every other row; in a row, each output pair takes the Y of input pixels 4k and
// 4k+2 and the colour of the first pair.
void HeadCamera::encodeLive(const uint8_t* yuyv, int w, int h, const Stamp& stamp)
{
    if (!_live_rgb || !_live_jpeg || w != kPhotoW || h != kPhotoH) return;
    uint8_t* dst = _live_rgb;
    for (int y = 0; y < kLiveH; ++y) {
        const uint8_t* row = yuyv + static_cast<size_t>(y * 2) * w * 2;
        for (int k = 0; k < kLiveW / 2; ++k) {
            const uint8_t* a = row + k * 8;  // input pixels 4k, 4k+1
            const uint8_t* b = a + 4;        // input pixels 4k+2, 4k+3
            *dst++ = a[0];
            *dst++ = a[1];
            *dst++ = b[0];
            *dst++ = a[3];
        }
    }
    uint8_t* out   = nullptr;
    size_t out_len = 0;
    if (!encodeJpeg(_live_rgb, kLiveW, kLiveH, config::CAM_JPEG_QUALITY_LIVE, &out, &out_len, kLiveFrameMax)) {
        return;
    }
    if (out_len <= kLiveFrameMax) {
        std::lock_guard<std::mutex> lock(_live_mutex);
        std::memcpy(_live_jpeg, out, out_len);
        _live_len   = out_len;
        _live_stamp = stamp;
        _live_seq.fetch_add(1);
    }
    free(out);
}

// Main loop: the only place that opens or closes the camera (both use the shared I2C bus).
void HeadCamera::service(uint32_t now)
{
    if (!_probed.load()) {
        if (now < kProbeAfterMs) return;
        if (openCamera()) {  // look for the sensor once (no picture is taken)
            _present.store(true);
            closeCamera();
        }
        _probed.store(true);
        ESP_LOGI(TAG, "camera: %s", _present.load() ? "GC0308" : "none");
        return;
    }
    if (!_present.load()) return;
    const bool ok = allowed();
    if (_open.load()) {
        if (!ok || (!wanted() && now - _last_use_ms.load() > kIdleCloseMs)) closeCamera();
        return;
    }
    if (ok && wanted() && static_cast<int32_t>(now - _retry_at) >= 0) {
        if (openCamera()) {
            _opened_at.store(nowMs());
            _last_use_ms.store(nowMs());
            _open_failed.store(false);
        } else {
            _open_failed.store(true);
            _retry_at = now + 2000;
        }
        if (_task) xTaskNotifyGive(_task);
    }
}

void HeadCamera::run()
{
    for (;;) {
        const bool photo = _photo.load();
        const bool live  = _viewers.load() > 0;
        if (photo && (!_present.load() || !allowed())) {
            finishPhoto(_present.load() ? Result::Privacy : Result::NoCamera);
            continue;
        }
        if (photo && !_open.load() && _open_failed.exchange(false)) {
            finishPhoto(Result::Busy);  // not enough internal RAM, or the sensor did not answer
            continue;
        }
        if (!_open.load() || (!photo && !live)) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
            continue;
        }
        std::unique_lock<std::mutex> lock(_fb_mutex);
        if (!_open.load()) continue;  // closed meanwhile
        const int idx = _ready;
        if (idx < 0) {
            lock.unlock();
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));  // the next frame
            continue;
        }
        _busy  = idx;
        _ready = -1;
        uint8_t* frame = _bufs[idx];
        Stamp stamp;  // where the head pointed about when this frame was taken
        stamp.yaw_deg   = _pose_yaw_c.load() / 100.0f;
        stamp.pitch_deg = _pose_pitch_c.load() / 100.0f;
        stamp.ms        = nowMs();
        esp_cache_msync(frame, kFrameBytes, ESP_CACHE_MSYNC_FLAG_DIR_M2C);  // what the DMA wrote
        const uint32_t now = nowMs();
        _last_use_ms.store(now);
        const bool settled = now - _opened_at.load() >= config::CAM_SETTLE_MS;
        if (settled && live && now - _live_last_ms >= config::CAM_LIVE_INTERVAL_MS) {
            _live_last_ms = now;
            encodeLive(frame, kPhotoW, kPhotoH, stamp);
        }
        if (settled && photo) {
            uint8_t* out   = nullptr;
            size_t out_len = 0;
            const bool encoded =
                encodeJpeg(frame, kPhotoW, kPhotoH, config::CAM_JPEG_QUALITY_PHOTO, &out, &out_len, kPhotoJpegMax);
            if (encoded) {
                if (_jpeg) free(_jpeg);
                _jpeg     = out;
                _jpeg_len = out_len;
                ESP_LOGI(TAG, "photo: %u bytes", static_cast<unsigned>(out_len));
            }
            finishPhoto(encoded ? Result::Ok : Result::Failed);
        }
        // The frame being captured while we read PSRAM may be torn (the DVP's DMA writes straight into
        // PSRAM, and our reads compete with it): drop it, use the next one.
        _skip = 1;
        _busy = -1;
    }
}

namespace {
bool IRAM_ATTR dvpNewTrans(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t* t, void* self)
{
    (void)h;
    return HeadCamera::onNewTrans(t, self);
}
bool IRAM_ATTR dvpFinished(esp_cam_ctlr_handle_t h, esp_cam_ctlr_trans_t* t, void* self)
{
    (void)h;
    return HeadCamera::onFinished(t, self);
}
}  // namespace
