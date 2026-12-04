// Camera: the body's 2 MP MIPI-CSI camera (SC2336 or OV5647, found by itself), M9 (2026-12-04).
//
// Three uses, one stream:
//  - photos the Pi asks for (GET /api/camera.jpg): "what is this?", "scan", the workspace;
//  - the viewfinder: before such a photo (?aim=N) a live picture in the card beside the body, with a
//    countdown; a tap takes it at once;
//  - the browser's live view (GET /api/camera.mjpg): ~10 small JPEGs a second while someone watches.
// The stream runs only while one of them needs it. Scaling is the P4's PPA (hardware), JPEG the
// hardware encoder.
//
// Built on SpectraLab-P4's qr_scan (the V4L2 setup, the ISP device kept up), with two changes:
//  - the camera's SCCB is the board's shared i2c_master bus (components/board_i2c), so touch and the
//    codec keep working;
//  - it is initialised once, at start, and never torn down (esp_video can start the CSI device only
//    once per boot). After STREAMOFF the buffers are queued again.
// Its own task, below LVGL's priority (VIDIOC_DQBUF cannot be interrupted).
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

class Camera {
public:
    enum class Result : uint8_t { Ok, NoCamera, Busy, Privacy, Failed };

    // Starts the task, which finds and opens the camera (a board without one runs on without).
    bool begin();

    // A photo as JPEG (full size). With aim_ms > 0 the viewfinder shows that long first (a tap
    // ends it early). Blocks up to timeout_ms. On Ok, *jpeg/*len stay valid until done().
    Result take(const uint8_t** jpeg, size_t* len, uint32_t timeout_ms, uint32_t aim_ms = 0);
    void done();
    void shootNow() { _shoot_now.store(true); }  // a tap on the viewfinder

    // The browser's live view: a client starts and ends; liveFrame() copies the newest JPEG when it
    // is newer than *seq (1), times out (0), or the view stopped (-1: privacy, no camera).
    Result liveBegin();
    void liveEnd();
    int liveFrame(uint8_t* dst, size_t cap, size_t* len, uint32_t* seq, uint32_t timeout_ms);

    // The app (render(), LVGL lock held): the viewfinder's newest frame, if there is a new one. The
    // pixels stay valid while shown (the camera writes the other buffer); the app never frees them.
    bool viewfinderFrame(const uint8_t** pixels, int32_t* w, int32_t* h);
    bool aiming() const { return _aiming.load(); }
    int countdown() const;  // whole seconds left while aiming (3, 2, 1), else 0

    // The photo on the body: each photo is also scaled into a w x h RGB565 copy (letterboxed); the
    // app collects it with takePreview() and frees it (heap_caps_free).
    void setPreviewSize(int32_t w, int32_t h);
    bool takePreview(uint8_t** pixels, int32_t* w, int32_t* h);

    void setPrivacy(bool on) { _privacy.store(on); }
    bool capturing() const { return _streaming.load(); }  // the status bar's camera symbol
    const char* sensor() const { return _sensor; }        // "none" until found
    uint32_t captures() const { return _captures.load(); }
    int liveClients() const { return _live_clients.load(); }
    const char* mode() const;  // "idle", "aim", "photo", "live"

    // The photo resolution: the sensor's modes ("1280x720", "1920x1080", ...), the one in use, and a
    // change (applied while the stream is stopped, saved on the body). The viewfinder and the live
    // view are scaled from it, so a big mode moves more data while they run.
    int sizeCount() const { return _mode_count; }
    void sizeName(int i, char* out, size_t cap) const;
    int currentSize() const { return _mode_now.load(); }
    bool setSize(int w, int h);  // false: no such mode

private:
    static void entry(void* arg);
    void run();
    bool open();
    void startStream();
    void stopStream();
    void finishPhoto(bool ok);
    bool encodePhoto(const uint8_t* frame, size_t bytes);
    void makePreview(const uint16_t* frame);
    void viewfinder(const uint8_t* frame);
    void liveEncode(const uint8_t* frame);
    bool scale(const uint8_t* frame, uint8_t* out, size_t out_size, int32_t out_w, int32_t out_h);
    void findModes();
    bool applyMode(int i);
    bool setupBuffers();

    char _sensor[24] = "none";
    // The sensor's MIPI modes (pointers into its driver's own table, valid for good).
    static constexpr int kMaxModes = 8;
    const void* _modes[kMaxModes] = {};  // const esp_cam_sensor_format_t*
    uint16_t _mode_w[kMaxModes] = {}, _mode_h[kMaxModes] = {};
    int _mode_count = 0;
    std::atomic<int> _mode_now{-1};
    std::atomic<int> _mode_want{-1};  // a change, applied while the stream is stopped
    std::atomic<bool> _ready{false};
    std::atomic<bool> _privacy{false};
    std::atomic<bool> _streaming{false};
    std::atomic<uint32_t> _captures{0};
    TaskHandle_t _task      = nullptr;
    SemaphoreHandle_t _use  = nullptr;  // held by the one photo caller from take() to done()
    SemaphoreHandle_t _done = nullptr;  // task -> caller: the photo is finished (see _ok)
    std::atomic<bool> _ok{false};
    std::atomic<bool> _abandoned{false};  // a caller timed out mid-photo
    std::atomic<bool> _photo{false};      // a photo is wanted
    std::atomic<bool> _aiming{false};     // ... and the viewfinder still shows
    std::atomic<bool> _shoot_now{false};
    std::atomic<int64_t> _aim_until{0};   // esp_timer time the viewfinder ends
    int64_t _stream_since = 0;
    int64_t _vf_last = 0, _live_last = 0;

    int _fd = -1;
    uint16_t _width = 0, _height = 0;
    uint32_t _pixfmt = 0;
    void* _bufs[2]     = {nullptr, nullptr};
    size_t _buf_len[2] = {0, 0};
    void* _encoder     = nullptr;  // jpeg_encoder_handle_t
    void* _ppa         = nullptr;  // ppa_client_handle_t (scale)
    uint8_t* _jpeg     = nullptr;  // the photo (DMA-capable, PSRAM)
    size_t _jpeg_cap   = 0;
    size_t _jpeg_len   = 0;

    // The viewfinder: two card-sized buffers; the app shows one, the camera fills the other.
    std::atomic<int32_t> _preview_w{0}, _preview_h{0};
    uint8_t* _vf[2] = {nullptr, nullptr};
    size_t _vf_size = 0;
    int32_t _vf_w = 0, _vf_h = 0;
    std::atomic<int> _vf_ready{-1};  // a new frame in this buffer, for the app
    std::atomic<int> _vf_shown{-1};  // the buffer the app shows

    // The live view: a small picture, JPEG-encoded, copied out to each client.
    std::atomic<int> _live_clients{0};
    uint8_t* _live_rgb    = nullptr;  // kLiveW x kLiveH RGB565 (PPA output)
    size_t _live_rgb_size = 0;
    uint8_t* _live_enc    = nullptr;  // the encoder's output
    size_t _live_enc_cap  = 0;
    uint8_t* _live_jpeg   = nullptr;  // the newest frame for the clients
    size_t _live_len      = 0;
    std::atomic<uint32_t> _live_seq{0};
    std::mutex _live_mutex;

    // The photo's copy for the body screen, until the app takes it.
    std::mutex _preview_mutex;
    uint8_t* _preview = nullptr;
    int32_t _preview_px_w = 0, _preview_px_h = 0;
};
