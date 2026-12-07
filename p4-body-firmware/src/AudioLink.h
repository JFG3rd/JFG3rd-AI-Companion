// AudioLink: the body's voice link to the Pi (ws://<pi>:<port>/audio), beside
// the JSON control link (PiLink). Binary frames (lib/BodyModel/AudioFrame.h):
// the Pi streams speech to play and starts/stops the microphone; the body
// plays through a jitter buffer and (Milestone 4 slice B) sends the mic.
//
// Two tasks of its own: the WebSocket client's, and a playback task that
// feeds the speaker 20 ms at a time and switches the amplifier on only while
// something plays (an idle speaker would hiss). The app task only sets the
// target, the network state and privacy; it never waits on audio.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdint>
#include <mutex>

#include "AudioFrame.h"
#include "SpeakerVolume.h"
#include "BargeDetector.h"
#include "JitterBuffer.h"
#include "DeviceTrust.h"
#include "esp_websocket_client.h"
#include "speex/speex_echo.h"
#include "speex/speex_preprocess.h"

struct AudioLinkStatus {
    bool connected     = false;
    bool playing       = false;
    bool capturing     = false;
    uint8_t volume     = 70;
    bool muted         = false;
    bool paused        = false;  // link closed for a firmware upload
    uint32_t frames_in = 0;   // speech frames received
    uint32_t mic_frames = 0;  // microphone frames sent to the Pi
    uint32_t mic_dropped = 0; // ... that could not be sent (link busy)
    uint16_t mic_peak  = 0;   // loudest sample of the last second while capturing (0..32767)
    uint32_t underruns = 0;
    uint32_t overruns  = 0;
    bool barge_on      = false;  // barge-in by voice (slice F): the Pi switches it
    uint32_t barge_ins = 0;      // times someone talked over the robot
    int8_t echo_reduction_db = 0;  // how far the echo canceller brings the robot's voice down (average)
};

class AudioLink {
public:
    // `device_id` is sent in the hello; the volume is the saved one.
    bool begin(const char* device_id, uint8_t volume, uint8_t volume_max = audio::kVolumeMaxDefault);
    // Where the Pi is (same host and port as the control link). A change reconnects.
    void setTarget(const char* host, uint16_t port);
    // M1.4: TLS to port + 1 with these (the Pi refuses /audio over its plain port from elsewhere).
    void setCredentials(const PiCreds& creds);
    void setNetworkUp(bool up) { _net_up.store(up); }
    // While on, the mic is never sent, whatever the Pi asks.
    void setPrivacy(bool on) { _privacy.store(on); }
    AudioLinkStatus status() const;
    // A volume change the Pi asked for, to save (0xFF = none).
    uint8_t takeVolumeChange()
    {
        const uint32_t v = _volume_changed.exchange(kNoChange);
        return v <= 100 ? static_cast<uint8_t>(v) : 0xFF;
    }
    // A mute the Pi asked for (the panel): a request counter and the state asked for; the app
    // compares the counter with the last one it applied.
    uint32_t muteRequests() const { return _mute_requests.load(); }
    bool muteRequested() const { return _mute_wanted.load() != 0; }
    // A volume set on the body itself (its menu), 0..100; the app saves it.
    void setVolume(uint8_t volume);
    // The codec's volume at 100 % (SpeakerVolume.h); a change the Pi asked for, to save (0xFF = none).
    uint8_t volumeMax() const { return _volume_max.load(); }
    uint8_t takeVolumeMaxChange()
    {
        const uint32_t v = _volume_max_changed.exchange(kNoChange);
        return v <= 100 ? static_cast<uint8_t>(v) : 0xFF;
    }
    // Speaker mute, the body's own switch: speech still arrives and is dropped, the amplifier stays off.
    void setMuted(bool on) { _muted.store(on); }
    // While paused (a firmware upload) the link is closed, so the Wi-Fi link carries only the upload.
    void setPaused(bool on) { _paused.store(on); }

private:
    static void playbackEntry(void* arg);
    static void linkEntry(void* arg);
    static void captureEntry(void* arg);
    void captureLoop();
    static void onEvent(void* arg, esp_event_base_t base, int32_t id, void* data);
    void playbackLoop();
    void linkLoop();
    void handleFrame(const uint8_t* data, size_t len);
    void sendMicRef(uint16_t& seq);
    void stopRefTest();
    void sendMic(uint8_t* msg, size_t have, uint16_t& seq);
    void traceLevels(float raw_rms, float clean_rms, float ref_rms, uint16_t& seq);
    void onBargeIn(uint16_t& seq, uint8_t* msg);
    bool bargeReady();
    static float rms(const int16_t* pcm);

    // Slice F: the echo canceller (speexdsp) and the barge-in detector; the capture task's own.
    static constexpr size_t kPrerollFrames = 30;   // 600 ms of cleaned mic kept for a barge-in
    // 60 ms of echo path: the echo comes 2-3 ms after the reference; 128 ms gained ~1 dB and cost twice
    // the time (11.6 ms per 20 ms frame with the suppressor, 2026-12-04).
    static constexpr int kEchoTailSamples  = 960;
    static constexpr uint32_t kSettleFrames = 150;  // 3 s of speech after boot before it may fire
    SpeexEchoState* _aec = nullptr;
    SpeexPreprocessState* _pre = nullptr;
    bool _aec_failed = false;
    audio::BargeDetector _barge;
    int16_t* _preroll = nullptr;  // PSRAM ring of kPrerollFrames cleaned frames
    size_t _preroll_at = 0, _preroll_n = 0;
    uint32_t _aec_us = 0, _pre_us = 0, _aec_frames = 0, _aec_settled = 0;
    float _echo_red_db = 0.0f;
    std::atomic<bool> _barge_on{false};
    std::atomic<bool> _trace{false};  // RefTest 2: their levels out while it speaks
    std::atomic<uint8_t> _barge_margin{14};
    std::atomic<TickType_t> _barge_until{0};  // the cleaned mic goes out until then (0: not)
    std::atomic<uint32_t> _barge_ins{0};

    char _device_id[24] = "";
    char _host[64]      = "";
    PiCreds* _creds      = newPiCreds();  // PSRAM; guarded by _lock
    PiCreds* _conn_creds = newPiCreds();  // the current client's (it keeps pointers into it)
    uint16_t _port      = 0;
    bool _target_changed = false;
    SemaphoreHandle_t _lock = nullptr;      // the jitter buffer and the target
    audio::JitterBuffer* _jb = nullptr;
    esp_websocket_client_handle_t _client = nullptr;
    std::mutex _client_mutex;  // the capture task sends while the link task may replace the client
    std::atomic<bool> _net_up{false};
    std::atomic<bool> _privacy{false};
    std::atomic<bool> _muted{false};
    std::atomic<bool> _paused{false};
    std::atomic<bool> _connected{false};
    std::atomic<bool> _dropped{false};  // set by the client task; the link task rebuilds the client
    std::atomic<bool> _capture{false};
    std::atomic<bool> _playing{false};
    std::atomic<bool> _ref_test{false};    // the echo test runs (MicRef instead of MicPcm)
    std::atomic<TickType_t> _ref_since{0};
    std::atomic<TickType_t> _sound_at{0};  // when the speaker last had sound (the microphone pauses)
    std::atomic<uint8_t> _volume{70};
    // A whole word, never a byte: GCC's one-byte atomic exchange on this RISC-V builds the new
    // value as -1 << shift and so also sets every byte above it in the word to 0xFF (here it
    // wiped the mute request beside it every 100 ms, 2026-12-04). Word atomics use amoswap.w.
    static constexpr uint32_t kNoChange = 0xFFFFFFFFu;
    std::atomic<uint32_t> _volume_changed{kNoChange};
    std::atomic<uint8_t> _volume_max{audio::kVolumeMaxDefault};
    std::atomic<uint32_t> _volume_max_changed{kNoChange};  // a whole word, see _volume_changed
    void applyVolume();  // the codec follows the volume and its top
    std::atomic<uint32_t> _mute_wanted{0};  // a whole word, see _volume_changed
    std::atomic<uint32_t> _mute_requests{0};
    std::atomic<uint32_t> _frames_in{0};
    std::atomic<uint32_t> _mic_frames{0};
    std::atomic<uint32_t> _mic_dropped{0};
    std::atomic<uint16_t> _mic_peak{0};
    uint8_t _rx[audio::kHeaderBytes + audio::kMaxPayload];  // reassembly of a fragmented frame
    size_t _rx_len = 0;
};
