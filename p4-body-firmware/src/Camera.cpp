#include "Camera.h"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "board_i2c.h"
#include "driver/jpeg_encode.h"
#include "driver/ppa.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_video_device.h"
#include "esp_video_init.h"
#include "esp_video_ioctl.h"
#include "esp_cam_sensor.h"
#include "esp_cam_sensor_detect.h"
extern "C" {
#include "esp_sccb_i2c.h"  // no C++ guard of its own
}
#include "esp_sccb_intf.h"
#include "settings_mgr.h"
#include "linux/videodev2.h"

namespace {
const char* TAG = "camera";
constexpr uint32_t kSccbHz        = 100000;  // the sensor's control bus, on the shared I2C pads
constexpr int64_t kSettleUs       = 700000;  // after STREAMON: auto exposure and white balance settle
constexpr uint32_t kJpegQuality   = 85;      // the photo
constexpr uint32_t kLiveQuality   = 70;      // the live view
constexpr int32_t kLiveW          = 640;     // the live view's size (the photo's half)
constexpr int32_t kLiveH          = 360;
constexpr int64_t kViewfinderUs   = 66000;   // the viewfinder: at most ~15 frames a second
constexpr int64_t kLiveUs         = 100000;  // the live view: ~10
constexpr int kTaskPriority       = 3;       // below LVGL (4): DQBUF cannot be interrupted
constexpr size_t kAlign           = 128;     // PPA/JPEG output in PSRAM: L1 and L2 cache lines
constexpr uint32_t kDmaPsram      = MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA;

size_t alignUp(size_t n) { return (n + kAlign - 1) / kAlign * kAlign; }

void trySetCtrl(int fd, uint32_t id, int32_t value)
{
    v4l2_control c = {};
    c.id    = id;
    c.value = value;
    ioctl(fd, VIDIOC_S_CTRL, &c);  // a sensor without the control simply ignores it
}
}  // namespace

bool Camera::begin()
{
    _use  = xSemaphoreCreateMutex();
    _done = xSemaphoreCreateBinary();
    if (!_use || !_done) return false;
    return xTaskCreatePinnedToCore(entry, "camera", 8192, this, kTaskPriority, &_task, 1) == pdPASS;
}

void Camera::entry(void* arg) { static_cast<Camera*>(arg)->run(); }

// Once per boot: esp_video (the ISP and the CSI device) on the shared bus, the stream format and
// buffers, and the JPEG encoder. Never torn down.
bool Camera::open()
{
    i2c_master_bus_handle_t bus = board_i2c_bus();
    if (!bus) {
        ESP_LOGW(TAG, "no I2C bus: no camera");
        return false;
    }
    findModes();  // before esp_video sets the sensor up (afterwards its ID no longer reads back)
    static esp_video_init_csi_config_t csi = {};
    csi.sccb_config.init_sccb  = false;  // the board's shared bus (touch and codec stay usable)
    csi.sccb_config.i2c_handle = bus;
    csi.sccb_config.freq       = kSccbHz;
    csi.reset_pin              = GPIO_NUM_NC;
    csi.pwdn_pin               = GPIO_NUM_NC;
    static esp_video_init_config_t cfg = {};
    cfg.csi = &csi;
    esp_err_t err = esp_video_init_with_flags(&cfg, ESP_VIDEO_INIT_FLAGS_ISP | ESP_VIDEO_INIT_FLAGS_MIPI_CSI);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no camera found (%s): the body runs on without one", esp_err_to_name(err));
        return false;
    }
    _fd = ::open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDWR);
    if (_fd < 0) {
        ESP_LOGW(TAG, "no camera sensor answered on the CSI connector");
        return false;
    }
    v4l2_capability cap = {};
    if (std::strcmp(_sensor, "none") == 0 && ioctl(_fd, VIDIOC_QUERYCAP, &cap) == 0) {  // else findModes named it
        std::snprintf(_sensor, sizeof(_sensor), "%s", reinterpret_cast<const char*>(cap.card));
    }
    trySetCtrl(_fd, V4L2_CID_AUTO_WHITE_BALANCE, 1);
    trySetCtrl(_fd, V4L2_CID_AUTOGAIN, 1);
    trySetCtrl(_fd, V4L2_CID_EXPOSURE_AUTO, V4L2_EXPOSURE_AUTO);
    {  // which of the modes esp_video chose (its default)
        esp_cam_sensor_format_t now = {};
        ioctl(_fd, VIDIOC_G_SENSOR_FMT, &now);
        for (int i = 0; i < _mode_count; ++i) {
            const auto* f = static_cast<const esp_cam_sensor_format_t*>(_modes[i]);
            if (f->width == now.width && f->height == now.height) _mode_now.store(i);
            ESP_LOGI(TAG, "mode %d: %ux%u%s", i, _mode_w[i], _mode_h[i],
                     f->width == now.width && f->height == now.height ? " (in use)" : "");
        }
    }
    // The resolution chosen last time (saved on the body), else the sensor's default.
    char saved[16] = "";
    if (settings_mgr_load_blob("camsize", saved, sizeof(saved) - 1)) {
        int w = 0, h = 0;
        if (std::sscanf(saved, "%dx%d", &w, &h) == 2) {
            for (int i = 0; i < _mode_count; ++i) {
                if (_mode_w[i] == w && _mode_h[i] == h && i != _mode_now.load()) {
                    if (ioctl(_fd, VIDIOC_S_SENSOR_FMT, const_cast<void*>(_modes[i])) == 0) _mode_now.store(i);
                }
            }
        }
    }
    if (!setupBuffers()) return false;

    jpeg_encode_engine_cfg_t ecfg = {};
    ecfg.timeout_ms               = 500;
    jpeg_encoder_handle_t enc     = nullptr;
    if (jpeg_new_encoder_engine(&ecfg, &enc) != ESP_OK) return false;
    _encoder = enc;
    jpeg_encode_memory_alloc_cfg_t mcfg = {};
    mcfg.buffer_direction               = JPEG_ENC_ALLOC_OUTPUT_BUFFER;
    size_t biggest = static_cast<size_t>(_width) * _height;  // the photo buffer fits every mode
    for (int i = 0; i < _mode_count; ++i) biggest = std::max(biggest, static_cast<size_t>(_mode_w[i]) * _mode_h[i]);
    _jpeg_cap = biggest / 2;  // generous for quality 85
    _jpeg     = static_cast<uint8_t*>(jpeg_alloc_encoder_mem(_jpeg_cap, &mcfg, &_jpeg_cap));
    if (!_jpeg) return false;

    // The PPA scales the frames for the viewfinder and the live view (hardware, ~ms per frame).
    ppa_client_config_t pcfg = {};
    pcfg.oper_type           = PPA_OPERATION_SRM;
    ppa_client_handle_t ppa  = nullptr;
    if (ppa_register_client(&pcfg, &ppa) != ESP_OK) return false;
    _ppa = ppa;
    // The live view's buffers: the small picture and its JPEG (PSRAM, DMA-aligned).
    _live_rgb_size = alignUp(static_cast<size_t>(kLiveW) * kLiveH * 2);
    _live_rgb      = static_cast<uint8_t*>(heap_caps_aligned_calloc(kAlign, 1, _live_rgb_size, kDmaPsram));
    _live_enc_cap  = static_cast<size_t>(kLiveW) * kLiveH;
    _live_enc      = static_cast<uint8_t*>(jpeg_alloc_encoder_mem(_live_enc_cap, &mcfg, &_live_enc_cap));
    _live_jpeg     = static_cast<uint8_t*>(heap_caps_malloc(_live_enc_cap, MALLOC_CAP_SPIRAM));
    if (!_live_rgb || !_live_enc || !_live_jpeg) return false;
    ESP_LOGI(TAG, "%s ready: %ux%u (%d modes), JPEG quality %" PRIu32 "; free internal RAM %u KB", _sensor,
             _width, _height, _mode_count, kJpegQuality,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    return true;
}

// The sensor's modes: its detect function (the same one esp_video found it with) on a second SCCB
// handle on the shared bus, asked for its format table, then deleted again. The table is static in
// the sensor's driver, so the pointers stay valid for VIDIOC_S_SENSOR_FMT.
void Camera::findModes()
{
    esp_cam_sensor_detect_fn_t *first = nullptr, *last = nullptr;
    esp_cam_sensor_detect_get_array(&first, &last);
    for (esp_cam_sensor_detect_fn_t* d = first; d && d < last && _mode_count == 0; ++d) {
        if (d->port != ESP_CAM_SENSOR_MIPI_CSI) continue;
        sccb_i2c_config_t sc = {};
        sc.dev_addr_length    = I2C_ADDR_BIT_LEN_7;
        sc.device_address     = d->sccb_addr;
        sc.scl_speed_hz       = kSccbHz;
        esp_sccb_io_handle_t io = nullptr;
        if (sccb_new_i2c_io(board_i2c_bus(), &sc, &io) != ESP_OK) continue;
        esp_cam_sensor_config_t cfg = {};
        cfg.sccb_handle             = io;
        cfg.reset_pin               = GPIO_NUM_NC;
        cfg.pwdn_pin                = GPIO_NUM_NC;
        cfg.xclk_pin                = GPIO_NUM_NC;
        cfg.sensor_port             = ESP_CAM_SENSOR_MIPI_CSI;
        esp_cam_sensor_device_t* dev = d->detect(&cfg);
        if (dev) {
            esp_cam_sensor_format_array_t arr = {};
            if (esp_cam_sensor_query_format(dev, &arr) == ESP_OK && arr.format_array) {
                std::snprintf(_sensor, sizeof(_sensor), "%s", dev->name ? dev->name : "camera");
                for (uint32_t i = 0; i < arr.count && _mode_count < kMaxModes; ++i) {
                    const esp_cam_sensor_format_t* f = &arr.format_array[i];
                    if (f->port != ESP_CAM_SENSOR_MIPI_CSI) continue;
                    bool dup = false;  // one mode per size: the first in the table
                    for (int k = 0; k < _mode_count; ++k) dup = dup || (_mode_w[k] == f->width && _mode_h[k] == f->height);
                    if (dup) continue;
                    _modes[_mode_count]  = f;
                    _mode_w[_mode_count] = static_cast<uint16_t>(f->width);
                    _mode_h[_mode_count] = static_cast<uint16_t>(f->height);
                    ++_mode_count;
                }
            }
            esp_cam_sensor_del_dev(dev);
        }
        esp_sccb_del_i2c_io(io);
    }
}

// RGB565 at the sensor's mode size, and two mmap'ed buffers, queued.
bool Camera::setupBuffers()
{
    // The sensor's own size (esp_video refuses others); RGB565, which the JPEG encoder takes.
    v4l2_format fmt = {};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(_fd, VIDIOC_G_FMT, &fmt) != 0) return false;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_RGB565;
    fmt.fmt.pix.field       = V4L2_FIELD_NONE;
    ioctl(_fd, VIDIOC_S_FMT, &fmt);
    if (ioctl(_fd, VIDIOC_G_FMT, &fmt) != 0) return false;
    _width  = static_cast<uint16_t>(fmt.fmt.pix.width);
    _height = static_cast<uint16_t>(fmt.fmt.pix.height);
    _pixfmt = fmt.fmt.pix.pixelformat;
    if (_pixfmt != V4L2_PIX_FMT_RGB565 || _width == 0 || _height == 0) {
        ESP_LOGE(TAG, "unexpected format %ux%u 0x%08" PRIx32, _width, _height, _pixfmt);
        return false;
    }
    _vf_w = _vf_h = 0;  // the viewfinder's scale changes with the size

    v4l2_requestbuffers req = {};
    req.count  = 2;
    req.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (ioctl(_fd, VIDIOC_REQBUFS, &req) != 0 || req.count < 1) return false;
    for (uint32_t i = 0; i < req.count && i < 2; ++i) {
        v4l2_buffer b = {};
        b.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index  = i;
        if (ioctl(_fd, VIDIOC_QUERYBUF, &b) != 0) return false;
        _buf_len[i] = b.length;
        _bufs[i]    = mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, _fd, b.m.offset);
        if (!_bufs[i] || _bufs[i] == MAP_FAILED) return false;
        if (ioctl(_fd, VIDIOC_QBUF, &b) != 0) return false;
    }
    return true;
}


// ------------------------------------------------------------------ the stream

void Camera::startStream()
{
    if (_streaming.load()) return;
    // STREAMOFF hands every buffer back: queue them again (the second photo waited forever for a
    // frame without this, 2026-12-04). Queueing an already-queued buffer is refused: harmless.
    for (uint32_t i = 0; i < 2 && _bufs[i]; ++i) {
        v4l2_buffer b = {};
        b.type        = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory      = V4L2_MEMORY_MMAP;
        b.index       = i;
        ioctl(_fd, VIDIOC_QBUF, &b);
    }
    const int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(_fd, VIDIOC_STREAMON, &type) != 0) {
        ESP_LOGE(TAG, "STREAMON failed");
        return;
    }
    _stream_since = esp_timer_get_time();
    _vf_last = _live_last = 0;
    _streaming.store(true);
}

void Camera::stopStream()
{
    if (!_streaming.load()) return;
    const int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ioctl(_fd, VIDIOC_STREAMOFF, &type);
    _streaming.store(false);
}

// The photo: the full frame, hardware JPEG.
bool Camera::encodePhoto(const uint8_t* frame, size_t bytes)
{
    jpeg_encode_cfg_t c = {};
    c.width             = _width;
    c.height            = _height;
    c.src_type          = JPEG_ENCODE_IN_FORMAT_RGB565;
    // 4:2:0 needs a height that is a multiple of 16 (1080 is not): then 4:2:2.
    c.sub_sample        = _height % 16 == 0 ? JPEG_DOWN_SAMPLING_YUV420 : JPEG_DOWN_SAMPLING_YUV422;
    c.image_quality     = kJpegQuality;
    uint32_t out        = 0;
    const esp_err_t err = jpeg_encoder_process(static_cast<jpeg_encoder_handle_t>(_encoder), &c, frame,
                                               static_cast<uint32_t>(bytes), _jpeg, _jpeg_cap, &out);
    if (err != ESP_OK || out == 0) {
        ESP_LOGE(TAG, "JPEG encode failed: %s", esp_err_to_name(err));
        return false;
    }
    _jpeg_len = out;
    return true;
}

// The frame scaled into out (out_w x out_h, RGB565) by the PPA: the whole frame, centred, the
// scale a multiple of 1/16 (the PPA's step) so nothing is cut off. The rest of out is left as it
// was (black: the buffers start zeroed).
bool Camera::scale(const uint8_t* frame, uint8_t* out, size_t out_size, int32_t out_w, int32_t out_h)
{
    float s = std::min(static_cast<float>(out_w) / _width, static_cast<float>(out_h) / _height);
    s       = std::floor(s * 16.0f) / 16.0f;
    if (s <= 0.0f) return false;
    const uint32_t dw = static_cast<uint32_t>(_width * s), dh = static_cast<uint32_t>(_height * s);
    ppa_srm_oper_config_t c = {};
    c.in.buffer             = frame;
    c.in.pic_w              = _width;
    c.in.pic_h              = _height;
    c.in.block_w            = _width;
    c.in.block_h            = _height;
    c.in.srm_cm             = PPA_SRM_COLOR_MODE_RGB565;
    c.out.buffer            = out;
    c.out.buffer_size       = static_cast<uint32_t>(out_size);
    c.out.pic_w             = static_cast<uint32_t>(out_w);
    c.out.pic_h             = static_cast<uint32_t>(out_h);
    c.out.block_offset_x    = (static_cast<uint32_t>(out_w) - dw) / 2;
    c.out.block_offset_y    = (static_cast<uint32_t>(out_h) - dh) / 2;
    c.out.srm_cm            = PPA_SRM_COLOR_MODE_RGB565;
    c.rotation_angle        = PPA_SRM_ROTATION_ANGLE_0;
    c.scale_x               = s;
    c.scale_y               = s;
    c.mode                  = PPA_TRANS_MODE_BLOCKING;
    return ppa_do_scale_rotate_mirror(static_cast<ppa_client_handle_t>(_ppa), &c) == ESP_OK;
}

// The viewfinder: the frame into the buffer the app is not showing; skipped while the app has not
// taken the last one.
void Camera::viewfinder(const uint8_t* frame)
{
    const int32_t w = _preview_w.load(), h = _preview_h.load();
    if (w < 16 || h < 16) return;
    if (!_vf[0] || w != _vf_w || h != _vf_h) {  // first use, or the card's size changed
        for (auto& b : _vf) {
            if (b) heap_caps_free(b);
            b = nullptr;
        }
        _vf_size = alignUp(static_cast<size_t>(w) * h * 2);
        _vf[0]   = static_cast<uint8_t*>(heap_caps_aligned_calloc(kAlign, 1, _vf_size, kDmaPsram));
        _vf[1]   = static_cast<uint8_t*>(heap_caps_aligned_calloc(kAlign, 1, _vf_size, kDmaPsram));
        _vf_w    = w;
        _vf_h    = h;
        _vf_ready.store(-1);
        _vf_shown.store(-1);
        if (!_vf[0] || !_vf[1]) return;
    }
    if (_vf_ready.load() >= 0) return;  // the app has not shown the last frame yet
    const int b = _vf_shown.load() == 0 ? 1 : 0;
    if (scale(frame, _vf[b], _vf_size, w, h)) _vf_ready.store(b);
}

bool Camera::viewfinderFrame(const uint8_t** pixels, int32_t* w, int32_t* h)
{
    const int b = _vf_ready.load();
    if (b < 0 || !_aiming.load()) return false;
    *pixels = _vf[b];
    *w      = _vf_w;
    *h      = _vf_h;
    _vf_shown.store(b);  // the app shows this one now: the camera fills the other
    _vf_ready.store(-1);
    return true;
}

int Camera::countdown() const
{
    if (!_aiming.load()) return 0;
    const int64_t left = _aim_until.load() - esp_timer_get_time();
    return left > 0 ? static_cast<int>((left + 999999) / 1000000) : 0;
}

// The live view: the frame at kLiveW x kLiveH, JPEG, handed to the clients.
void Camera::liveEncode(const uint8_t* frame)
{
    if (!scale(frame, _live_rgb, _live_rgb_size, kLiveW, kLiveH)) return;
    jpeg_encode_cfg_t c = {};
    c.width             = kLiveW;
    c.height            = kLiveH;
    c.src_type          = JPEG_ENCODE_IN_FORMAT_RGB565;
    c.sub_sample        = JPEG_DOWN_SAMPLING_YUV420;
    c.image_quality     = kLiveQuality;
    uint32_t out        = 0;
    if (jpeg_encoder_process(static_cast<jpeg_encoder_handle_t>(_encoder), &c, _live_rgb,
                             static_cast<uint32_t>(kLiveW * kLiveH * 2), _live_enc, _live_enc_cap,
                             &out) != ESP_OK || out == 0) {
        return;
    }
    std::lock_guard<std::mutex> lock(_live_mutex);
    std::memcpy(_live_jpeg, _live_enc, out);
    _live_len = out;
    _live_seq.fetch_add(1);
}

// The photo's copy for the card beside the body (software, once per photo).
void Camera::makePreview(const uint16_t* frame)
{
    const int32_t w = _preview_w.load(), h = _preview_h.load();
    if (w < 16 || h < 16) return;
    auto* px = static_cast<uint16_t*>(heap_caps_calloc(static_cast<size_t>(w) * h, 2, MALLOC_CAP_SPIRAM));
    if (!px) return;
    const float s    = std::min(static_cast<float>(w) / _width, static_cast<float>(h) / _height);
    const int32_t dw = static_cast<int32_t>(_width * s), dh = static_cast<int32_t>(_height * s);
    const int32_t ox = (w - dw) / 2, oy = (h - dh) / 2;
    for (int32_t y = 0; y < dh; ++y) {
        const uint16_t* src = frame + static_cast<size_t>(y * _height / dh) * _width;
        uint16_t* dst       = px + static_cast<size_t>(y + oy) * w + ox;
        for (int32_t x = 0; x < dw; ++x) dst[x] = src[x * _width / dw];
    }
    std::lock_guard<std::mutex> lock(_preview_mutex);
    if (_preview) heap_caps_free(_preview);  // the app never took the last one
    _preview      = reinterpret_cast<uint8_t*>(px);
    _preview_px_w = w;
    _preview_px_h = h;
}

void Camera::setPreviewSize(int32_t w, int32_t h)
{
    _preview_w.store(w);
    _preview_h.store(h);
}

bool Camera::takePreview(uint8_t** pixels, int32_t* w, int32_t* h)
{
    std::lock_guard<std::mutex> lock(_preview_mutex);
    if (!_preview) return false;
    *pixels  = _preview;
    *w       = _preview_px_w;
    *h       = _preview_px_h;
    _preview = nullptr;
    return true;
}

void Camera::finishPhoto(bool ok)
{
    _aiming.store(false);
    _photo.store(false);
    _ok.store(ok);
    if (ok) _captures.fetch_add(1);
    xSemaphoreGive(_done);
    if (_abandoned.exchange(false)) {  // the caller gave up waiting: free the camera only now
        xSemaphoreTake(_done, 0);
        xSemaphoreGive(_use);
    }
}

// A new resolution, while the stream is stopped: the buffers go, the sensor switches, new buffers.
bool Camera::applyMode(int i)
{
    if (i < 0 || i >= _mode_count || i == _mode_now.load()) return true;
    for (int k = 0; k < 2; ++k) {
        if (_bufs[k]) munmap(_bufs[k], _buf_len[k]);
        _bufs[k] = nullptr;
    }
    v4l2_requestbuffers none = {};
    none.count               = 0;
    none.type                = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    none.memory              = V4L2_MEMORY_MMAP;
    ioctl(_fd, VIDIOC_REQBUFS, &none);
    const bool switched = ioctl(_fd, VIDIOC_S_SENSOR_FMT, const_cast<void*>(_modes[i])) == 0;
    if (switched) _mode_now.store(i);
    const bool ok = setupBuffers();
    ESP_LOGI(TAG, "resolution %ux%u%s", _width, _height, switched && ok ? "" : " (the switch failed)");
    return switched && ok;
}

bool Camera::setSize(int w, int h)
{
    for (int i = 0; i < _mode_count; ++i) {
        if (_mode_w[i] == w && _mode_h[i] == h) {
            char saved[16];
            std::snprintf(saved, sizeof(saved), "%dx%d", w, h);
            settings_mgr_save_blob("camsize", saved, std::strlen(saved) + 1);
            _mode_want.store(i);
            if (_task) xTaskNotifyGive(_task);
            return true;
        }
    }
    return false;
}

void Camera::sizeName(int i, char* out, size_t cap) const
{
    if (i < 0 || i >= _mode_count) {
        std::snprintf(out, cap, "%s", "");
        return;
    }
    std::snprintf(out, cap, "%ux%u", _mode_w[i], _mode_h[i]);
}

// ------------------------------------------------------------------ the task

void Camera::run()
{
    _ready.store(open());
    for (;;) {
        const bool photo = _photo.load();
        const bool live  = _live_clients.load() > 0;
        if (!_ready.load() || _privacy.load() || (!photo && !live)) {
            if (photo) finishPhoto(false);  // privacy (take() refuses without a camera)
            stopStream();
            const int want = _mode_want.exchange(-1);  // a word-sized atomic: safe (see CLAUDE.md 15)
            if (want >= 0 && _ready.load()) applyMode(want);
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
            continue;
        }
        if (!_streaming.load()) {  // a resolution change waiting: before the stream starts
            const int want = _mode_want.exchange(-1);
            if (want >= 0) applyMode(want);
        }
        startStream();
        if (!_streaming.load()) {
            if (photo) finishPhoto(false);
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        v4l2_buffer b = {};
        b.type        = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory      = V4L2_MEMORY_MMAP;
        if (ioctl(_fd, VIDIOC_DQBUF, &b) != 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        const int64_t now = esp_timer_get_time();
        if ((b.flags & V4L2_BUF_FLAG_ERROR) == 0 && b.index < 2 && _bufs[b.index]) {
            const auto* frame = static_cast<const uint8_t*>(_bufs[b.index]);
            const bool aim    = photo && _aiming.load() && now < _aim_until.load() && !_shoot_now.load();
            if (photo && !aim) _aiming.store(false);
            if (aim && now - _vf_last >= kViewfinderUs) {
                _vf_last = now;
                viewfinder(frame);
            }
            if (live && now - _live_last >= kLiveUs) {
                _live_last = now;
                liveEncode(frame);
            }
            if (photo && !aim && now - _stream_since >= kSettleUs) {
                const bool ok = encodePhoto(frame, b.bytesused);
                if (ok) {
                    makePreview(reinterpret_cast<const uint16_t*>(frame));
                    ESP_LOGI(TAG, "photo: %u bytes", static_cast<unsigned>(_jpeg_len));
                }
                finishPhoto(ok);
            }
        }
        ioctl(_fd, VIDIOC_QBUF, &b);
    }
}

// ------------------------------------------------------------------ callers

Camera::Result Camera::take(const uint8_t** jpeg, size_t* len, uint32_t timeout_ms, uint32_t aim_ms)
{
    if (!_ready.load()) return Result::NoCamera;
    if (_privacy.load()) return Result::Privacy;
    if (xSemaphoreTake(_use, 0) != pdTRUE) return Result::Busy;
    xSemaphoreTake(_done, 0);  // a stale "finished" from a caller that gave up
    _shoot_now.store(false);
    _aim_until.store(esp_timer_get_time() + static_cast<int64_t>(aim_ms) * 1000);
    _aiming.store(aim_ms > 0);
    _photo.store(true);
    xTaskNotifyGive(_task);
    if (xSemaphoreTake(_done, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        _abandoned.store(true);  // still working: the task frees the camera when it is done
        return Result::Failed;
    }
    if (!_ok.load()) {
        xSemaphoreGive(_use);
        return _privacy.load() ? Result::Privacy : Result::Failed;
    }
    *jpeg = _jpeg;
    *len  = _jpeg_len;
    return Result::Ok;  // the caller sends it, then done()
}

void Camera::done() { xSemaphoreGive(_use); }

Camera::Result Camera::liveBegin()
{
    if (!_ready.load()) return Result::NoCamera;
    if (_privacy.load()) return Result::Privacy;
    if (_live_clients.fetch_add(1) >= 2) {  // two at a time
        _live_clients.fetch_sub(1);
        return Result::Busy;
    }
    xTaskNotifyGive(_task);
    ESP_LOGI(TAG, "live view: a client (%d)", _live_clients.load());
    return Result::Ok;
}

void Camera::liveEnd()
{
    _live_clients.fetch_sub(1);
    ESP_LOGI(TAG, "live view: a client left (%d)", _live_clients.load());
}

int Camera::liveFrame(uint8_t* dst, size_t cap, size_t* len, uint32_t* seq, uint32_t timeout_ms)
{
    const int64_t until = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    while (esp_timer_get_time() < until) {
        if (_privacy.load() || !_ready.load()) return -1;
        if (_live_seq.load() != *seq) {
            std::lock_guard<std::mutex> lock(_live_mutex);
            if (_live_len == 0 || _live_len > cap) return 0;
            std::memcpy(dst, _live_jpeg, _live_len);
            *len = _live_len;
            *seq = _live_seq.load();
            return 1;
        }
        vTaskDelay(pdMS_TO_TICKS(15));
    }
    return 0;
}

const char* Camera::mode() const
{
    if (_aiming.load()) return "aim";
    if (_photo.load()) return "photo";
    if (_live_clients.load() > 0) return "live";
    return "idle";
}
