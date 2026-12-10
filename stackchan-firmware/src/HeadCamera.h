// HeadCamera: the CoreS3's GC0308 in the face (2026-12-06, M9 slice 1).
//
// Pictures and a live view for the Pi (GET /api/camera.jpg, /api/camera.mjpg with X-Camera-Key). The
// head moves with the person, so this camera sees what the robot looks at (*What do you see?*).
//  - Its own task (stack in PSRAM, core 1 at the loop's priority, 2026-12-09): the main loop and the face never wait. The JPEG is made in
//    software (esp_new_jpeg, from the GC0308's YUYV), into PSRAM.
//  - Opened only on demand and closed after kIdleCloseMs; it does not open below kMinFreeInternal
//    (TLS needs the internal RAM too).
//  - Privacy: closed and refusing until the Pi has said privacy is off on this session, at once when it
//    goes on, and while the Pi link is down (fail closed).
//  - The SCCB shares the internal I2C bus (port 1, Wire1 opened before M5 starts; see HardwareInit). M5
//    (touch, power chips) uses that bus from the main loop without a lock against the driver, so the
//    camera opens and closes only in service(), called from the main loop. The task never touches I2C:
//    frames come by DMA.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

class HeadCamera {
public:
    enum class Result : uint8_t { Ok, NoCamera, Busy, Privacy, Failed };

    void begin();  // starts the task; it looks for the sensor once a few seconds after start

    // In the httpd task: a JPEG (640x480); on Ok the caller sends it, then calls done().
    Result take(const uint8_t** jpeg, size_t* len, uint32_t timeout_ms);
    void done();
    // The live view (320x240, ~5 a second): at most kMaxViewers at a time.
    Result liveBegin();
    void liveEnd();
    // Where the head pointed when a live frame was taken (eye contact, 2026-12-06): the Pi finds the face and
    // sends it back with this stamp, so the head places it relative to where it was, not where it is now.
    struct Stamp {
        float yaw_deg   = 0.0f;
        float pitch_deg = 0.0f;
        uint32_t ms     = 0;  // the head's millis()
    };
    // Copies the newest frame newer than *seq into dst (and its stamp); 1 a frame, 0 none yet, -1 stop.
    int liveFrame(uint8_t* dst, size_t cap, size_t* len, uint32_t* seq, uint32_t timeout_ms, Stamp* stamp);

    // From the main loop.
    void service(uint32_t now_ms);  // opens / closes the camera (the only place that uses the I2C bus)
    void setPrivacy(bool on);   // the Pi's privacy state (heard on this session)
    void setPose(float yaw_deg, float pitch_deg);  // the commanded head pose, each loop (for the stamps)
    void setLink(bool up);      // the Pi link; down: privacy counts as not heard again
    bool isOpen() const { return _open.load(); }
    bool present() const { return _present.load(); }
    const char* sensor() const { return _present.load() ? "GC0308" : (_probed.load() ? "none" : ""); }
    const char* mode() const;
    uint32_t pictures() const { return _pictures.load(); }
    const char* error() const { return _error; }  // why the last open failed ("" if it did not)
    uint32_t freeInternalOpen() const { return _free_open.load(); }  // free internal RAM while open, last time

    // For the DVP controller's interrupt callbacks only (esp_cam_ctlr_trans_t*, this).
    static bool onNewTrans(void* trans, void* self);
    static bool onFinished(void* trans, void* self);

    static constexpr int kMaxViewers         = 2;
    static constexpr size_t kLiveFrameMax    = 48 * 1024;
    static constexpr uint32_t kIdleCloseMs   = 30000;
    static constexpr uint32_t kMinFreeInternal = 24 * 1024;  // the head runs at ~37 KB; open costs a few KB

private:
    static void entry(void* arg);
    void run();
    bool allowed() const { return _privacy_known.load() && !_privacy.load() && _link.load(); }
    bool wanted() const { return _photo.load() || _viewers.load() > 0; }
    bool openCamera();
    void closeCamera();
    void finishPhoto(Result r);
    void encodeLive(const uint8_t* yuyv, int w, int h, const Stamp& stamp);

    TaskHandle_t _task = nullptr;
    SemaphoreHandle_t _use  = nullptr;  // one photo at a time (taken by take(), given by done())
    SemaphoreHandle_t _done = nullptr;  // the task finished the photo
    std::atomic<bool> _photo{false};
    std::atomic<bool> _abandoned{false};
    std::atomic<uint8_t> _result{0};
    std::atomic<int> _viewers{0};
    std::atomic<bool> _open{false};
    std::atomic<bool> _present{false};
    std::atomic<bool> _probed{false};
    std::atomic<bool> _privacy{true};
    std::atomic<bool> _privacy_known{false};
    std::atomic<bool> _link{false};
    std::atomic<uint32_t> _pictures{0};
    std::atomic<uint32_t> _free_open{0};

    // ESP-IDF's camera stack (2026-12-06): the GC0308 via esp_cam_sensor, frames by the DVP controller's
    // DMA straight into PSRAM. (esp32-camera cost ~20 KB of internal RAM for every sensor's tables and a
    // 32 KB internal DMA buffer.) Opaque here; set only by service(), used by the task while _open.
    void* _sccb   = nullptr;  // esp_sccb_io_handle_t
    void* _sensor = nullptr;  // esp_cam_sensor_device_t*
    void* _ctlr   = nullptr;  // esp_cam_ctlr_handle_t
    // Three 640x480 YUYV frames (PSRAM, DMA-capable, kept between opens): the controller fills one, the
    // newest finished one waits, the task reads one; the interrupt callbacks rotate them.
    static constexpr int kBufs = 3;
    uint8_t* _bufs[kBufs] = {};
    volatile int _filling = -1;
    volatile int _ready   = -1;
    volatile int _busy    = -1;
    volatile int _skip    = 0;   // frames to drop: captured while the task read PSRAM (torn)
    const char* volatile _error = "";

    uint8_t* _jpeg   = nullptr;  // the photo (PSRAM, from the encoder), valid until done()
    size_t _jpeg_len = 0;

    std::mutex _fb_mutex;    // held by the task around a frame; closeCamera() takes it
    std::mutex _live_mutex;
    uint8_t* _live_jpeg = nullptr;  // PSRAM, kLiveFrameMax
    size_t _live_len    = 0;
    std::atomic<uint32_t> _live_seq{0};
    Stamp _live_stamp;                    // of _live_jpeg (under _live_mutex)
    std::atomic<int32_t> _pose_yaw_c{0};    // the pose in 1/100 degree (atomic: set by the main loop)
    std::atomic<int32_t> _pose_pitch_c{0};
    uint8_t* _live_rgb  = nullptr;  // the downscaled frame (PSRAM)

    std::atomic<uint32_t> _last_use_ms{0};
    std::atomic<uint32_t> _opened_at{0};
    std::atomic<bool> _open_failed{false};  // the last open failed: the task answers the photo
    uint32_t _retry_at   = 0;   // main loop: when to try opening again after a failure
    uint32_t _live_last_ms = 0;
};
