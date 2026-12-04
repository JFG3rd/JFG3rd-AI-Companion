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
#include "JitterBuffer.h"
#include "esp_websocket_client.h"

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
};

class AudioLink {
public:
    // `device_id` is sent in the hello; the volume is the saved one.
    bool begin(const char* device_id, uint8_t volume);
    // Where the Pi is (same host and port as the control link). A change reconnects.
    void setTarget(const char* host, uint16_t port);
    void setNetworkUp(bool up) { _net_up.store(up); }
    // While on, the mic is never sent, whatever the Pi asks.
    void setPrivacy(bool on) { _privacy.store(on); }
    AudioLinkStatus status() const;
    // A volume change the Pi asked for, to save (0xFF = none).
    uint8_t takeVolumeChange() { return _volume_changed.exchange(0xFF); }
    // A volume set on the body itself (its menu), 0..100; the app saves it.
    void setVolume(uint8_t volume);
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

    char _device_id[24] = "";
    char _host[64]      = "";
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
    std::atomic<TickType_t> _sound_at{0};  // when the speaker last had sound (the microphone pauses)
    std::atomic<uint8_t> _volume{70};
    std::atomic<uint8_t> _volume_changed{0xFF};
    std::atomic<uint32_t> _frames_in{0};
    std::atomic<uint32_t> _mic_frames{0};
    std::atomic<uint32_t> _mic_dropped{0};
    std::atomic<uint16_t> _mic_peak{0};
    uint8_t _rx[audio::kHeaderBytes + audio::kMaxPayload];  // reassembly of a fragmented frame
    size_t _rx_len = 0;
};
