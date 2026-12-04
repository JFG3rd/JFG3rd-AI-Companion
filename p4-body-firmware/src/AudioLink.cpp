#include "AudioLink.h"

#include <cstdio>
#include <cstring>

#include "AudioFrame.h"
#include "audio_io.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

namespace {
const char* TAG = "audio_link";
constexpr size_t kBufferSamples  = audio::kSampleRate * 4;      // 4 s of speech
constexpr size_t kPrefillSamples = audio::kSampleRate * 3 / 20; // 150 ms before playback starts
constexpr size_t kMicFramesPerSend    = 3;    // 60 ms of microphone per message (1920 bytes)
constexpr uint32_t kMicQuietAfterPlayMs = 400;  // no microphone while the speaker plays, and this long after
constexpr uint32_t kAmpOffAfterMs = 300;                        // idle this long: amplifier off
}  // namespace

bool AudioLink::begin(const char* device_id, uint8_t volume)
{
    std::snprintf(_device_id, sizeof(_device_id), "%s", device_id);
    _volume.store(volume > 100 ? 70 : volume);
    _lock = xSemaphoreCreateMutex();
    auto* store = static_cast<int16_t*>(heap_caps_malloc(kBufferSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM));
    if (!_lock || !store) {
        ESP_LOGE(TAG, "no memory for the audio buffer");
        return false;
    }
    _jb = new audio::JitterBuffer(store, kBufferSamples, kPrefillSamples);
    if (audio_io_init(audio::kSampleRate) != ESP_OK) {
        ESP_LOGE(TAG, "audio codec did not start: the body stays silent");
        return false;
    }
    audio_io_set_volume(_volume.load());
    xTaskCreatePinnedToCore(playbackEntry, "audio_out", 4096, this, 6, nullptr, 1);
    xTaskCreatePinnedToCore(linkEntry, "audio_link", 4096, this, 4, nullptr, 0);
    // 6 KB: a failed send logs deep inside the Wi-Fi stack (4 KB overflowed on Wi-Fi drops, 2026-12-04).
    xTaskCreatePinnedToCore(captureEntry, "audio_in", 6144, this, 5, nullptr, 1);
    return true;
}

void AudioLink::setVolume(uint8_t volume)
{
    if (volume > 100) volume = 100;
    _volume.store(volume);
    audio_io_set_volume(volume);
}

void AudioLink::setTarget(const char* host, uint16_t port)
{
    xSemaphoreTake(_lock, portMAX_DELAY);
    if (std::strncmp(host, _host, sizeof(_host)) != 0 || port != _port) {
        std::snprintf(_host, sizeof(_host), "%s", host);
        _port           = port;
        _target_changed = true;
    }
    xSemaphoreGive(_lock);
}

AudioLinkStatus AudioLink::status() const
{
    AudioLinkStatus s;
    s.connected = _connected.load();
    s.playing   = _playing.load();
    s.capturing = _capture.load() && !_privacy.load();
    s.volume    = _volume.load();
    s.muted     = _muted.load();
    s.paused    = _paused.load();
    s.frames_in = _frames_in.load();
    s.mic_frames  = _mic_frames.load();
    s.mic_dropped = _mic_dropped.load();
    s.mic_peak    = _capture.load() && !_privacy.load() ? _mic_peak.load() : 0;
    if (_jb) {
        s.underruns = _jb->underruns();
        s.overruns  = _jb->overruns();
    }
    return s;
}

void AudioLink::playbackEntry(void* arg) { static_cast<AudioLink*>(arg)->playbackLoop(); }
void AudioLink::linkEntry(void* arg) { static_cast<AudioLink*>(arg)->linkLoop(); }
void AudioLink::captureEntry(void* arg) { static_cast<AudioLink*>(arg)->captureLoop(); }

// The microphone, 20 ms at a time. It is always read (so the I2S DMA never runs
// stale), and sent to the Pi only while the Pi asked for it, privacy is off and
// the link is up. Privacy is enforced here: no frame leaves while it is on.
// Sent kMicFramesPerSend frames to a message (fewer, larger Wi-Fi packets), and
// not at all while the speaker plays: the Pi does not listen then, and a send that
// waits on a busy Wi-Fi would hold up the speech coming in (2026-12-04: the voice
// stuttered and the link dropped ~35 times an hour on a busy morning).
void AudioLink::captureLoop()
{
    static_assert(kMicFramesPerSend * audio::kFrameSamples * sizeof(int16_t) <= audio::kMaxPayload,
                  "a microphone message must fit the audio frame payload");
    // Not on the task's stack: 1.9 KB there, plus a failed send's logging, overflowed it (the body
    // panicked eight times on Wi-Fi drops, 2026-12-04). One capture task, so one buffer.
    alignas(4) static uint8_t msg[audio::kHeaderBytes + kMicFramesPerSend * audio::kFrameSamples * sizeof(int16_t)];
    UBaseType_t stack_low = UINT32_MAX;  // the least stack left so far (bytes), logged when it drops
    auto* batch     = reinterpret_cast<int16_t*>(msg + audio::kHeaderBytes);
    size_t have     = 0;  // frames in the batch
    uint16_t seq    = 0;
    uint16_t peak   = 0;
    TickType_t peak_since = xTaskGetTickCount();
    for (;;) {
        int16_t* pcm    = batch + have * audio::kFrameSamples;
        const size_t got = audio_io_capture(pcm, audio::kFrameSamples, pdMS_TO_TICKS(100));
        if (got != audio::kFrameSamples) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        const bool speaking = xTaskGetTickCount() - _sound_at.load() < pdMS_TO_TICKS(kMicQuietAfterPlayMs);
        if (!_capture.load() || _privacy.load() || !_connected.load() || speaking) {
            have = 0;
            continue;
        }
        for (size_t i = 0; i < got; ++i) {
            const int v = pcm[i] < 0 ? -pcm[i] : pcm[i];
            if (v > peak) peak = static_cast<uint16_t>(v > 32767 ? 32767 : v);
        }
        if (xTaskGetTickCount() - peak_since >= pdMS_TO_TICKS(1000)) {
            _mic_peak.store(peak);
            peak       = 0;
            peak_since = xTaskGetTickCount();
        }
        if (++have < kMicFramesPerSend) {
            continue;
        }
        audio::Header h;
        h.kind   = audio::Kind::MicPcm;
        h.seq    = seq++;
        h.length = static_cast<uint16_t>(have * audio::kFrameSamples * sizeof(int16_t));
        audio::encodeHeader(msg, h);
        int sent = -1;
        {
            std::lock_guard<std::mutex> lock(_client_mutex);
            if (_client && _connected.load()) {
                // A send that times out makes the client close the whole link (2026-12-01: the
                // wake-phrase mode dropped it after 9 s at 20 ms). Waiting longer only costs a few
                // microphone frames if Wi-Fi stalls; the I2S DMA keeps the newest.
                sent = esp_websocket_client_send_bin(_client, reinterpret_cast<const char*>(msg),
                                                     static_cast<int>(audio::kHeaderBytes + h.length),
                                                     pdMS_TO_TICKS(1000));
            }
        }
        if (sent > 0) {
            _mic_frames.fetch_add(static_cast<uint32_t>(have));
        } else {
            _mic_dropped.fetch_add(static_cast<uint32_t>(have));
        }
        have = 0;
        const UBaseType_t left = uxTaskGetStackHighWaterMark(nullptr);
        if (left + 256 < stack_low) {
            stack_low = left;
            ESP_LOGI(TAG, "microphone task: %u bytes of stack never used", static_cast<unsigned>(left));
        }
    }
}

// 20 ms at a time to the speaker. audio_io_play() blocks on the I2S DMA, which
// paces this loop at real time while something plays.
void AudioLink::playbackLoop()
{
    int16_t frame[audio::kFrameSamples];
    bool amp           = false;
    TickType_t idle_since = xTaskGetTickCount();
    for (;;) {
        xSemaphoreTake(_lock, portMAX_DELAY);
        const bool sound = _jb->pop(frame, audio::kFrameSamples);
        xSemaphoreGive(_lock);
        _playing.store(sound);
        if (sound) {
            _sound_at.store(xTaskGetTickCount());
        }
        if (sound && _muted.load()) {
            // Muted: play out silence at the same pace, with the amplifier off.
            if (amp) {
                audio_io_amp(false);
                amp = false;
            }
            std::memset(frame, 0, sizeof(frame));
            audio_io_play(frame, audio::kFrameSamples, pdMS_TO_TICKS(100));
        } else if (sound) {
            if (!amp) {
                audio_io_amp(true);
                amp = true;
            }
            audio_io_play(frame, audio::kFrameSamples, pdMS_TO_TICKS(100));
            idle_since = xTaskGetTickCount();
        } else {
            if (amp && xTaskGetTickCount() - idle_since > pdMS_TO_TICKS(kAmpOffAfterMs)) {
                audio_io_amp(false);
                amp = false;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

// Keeps the client pointed at the current target. Reconnecting is ours, as in
// PiLink: the client's own auto-reconnect stopped trying after the Pi restarted
// (2026-10-03). A dropped or hung client is destroyed and rebuilt after 3 s.
void AudioLink::linkLoop()
{
    constexpr TickType_t kRetry       = pdMS_TO_TICKS(3000);
    constexpr TickType_t kConnectWait = pdMS_TO_TICKS(10000);
    char uri[96];
    TickType_t next_try = 0, started = 0;
    for (;;) {
        xSemaphoreTake(_lock, portMAX_DELAY);
        const bool changed = _target_changed;
        _target_changed    = false;
        std::snprintf(uri, sizeof(uri), "ws://%s:%u/audio", _host, static_cast<unsigned>(_port));
        const bool have_target = _host[0] != '\0' && _port != 0;
        xSemaphoreGive(_lock);

        const bool want = have_target && _net_up.load() && !_paused.load();
        const TickType_t now = xTaskGetTickCount();
        const bool hung = _client && !_connected.load() && now - started > kConnectWait;
        if (_client && (changed || !want || _dropped.load() || hung)) {
            {
                std::lock_guard<std::mutex> lock(_client_mutex);  // not while the mic sends
                esp_websocket_client_destroy(_client);  // stops it too; never from its own task
                _client = nullptr;
            }
            _connected.store(false);
            next_try = now + (changed ? 0 : kRetry);
            if (want) ESP_LOGW(TAG, "%s; retrying in 3 s", hung ? "no connection" : "link dropped");
        }
        if (!_client && want && static_cast<int32_t>(now - next_try) >= 0) {
            esp_websocket_client_config_t cfg = {};
            cfg.uri                    = uri;
            cfg.disable_auto_reconnect = true;  // see above
            cfg.network_timeout_ms     = 5000;
            cfg.buffer_size          = 1024;
            cfg.task_stack           = 4096;
            {
                std::lock_guard<std::mutex> lock(_client_mutex);
                _client = esp_websocket_client_init(&cfg);
            }
            if (_client) {
                _dropped.store(false);
                started = now;
                esp_websocket_register_events(_client, WEBSOCKET_EVENT_ANY, onEvent, this);
                if (esp_websocket_client_start(_client) != ESP_OK) _dropped.store(true);
                ESP_LOGI(TAG, "connecting to %s", uri);
            }
        }
        // Stop the mic when the link is down; privacy is enforced where frames are sent (slice B).
        if (!_connected.load()) _capture.store(false);
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

void AudioLink::onEvent(void* arg, esp_event_base_t, int32_t id, void* data)
{
    auto* self = static_cast<AudioLink*>(arg);
    auto* ev   = static_cast<esp_websocket_event_data_t*>(data);
    switch (id) {
        case WEBSOCKET_EVENT_CONNECTED: {
            self->_connected.store(true);
            uint8_t hello[audio::kHeaderBytes + 24];
            const size_t n = std::strlen(self->_device_id);
            audio::Header h;
            h.kind   = audio::Kind::Hello;
            h.length = static_cast<uint16_t>(n);
            audio::encodeHeader(hello, h);
            std::memcpy(hello + audio::kHeaderBytes, self->_device_id, n);
            esp_websocket_client_send_bin(self->_client, reinterpret_cast<const char*>(hello),
                                          static_cast<int>(audio::kHeaderBytes + n), pdMS_TO_TICKS(500));
            ESP_LOGI(TAG, "connected");
            break;
        }
        case WEBSOCKET_EVENT_DISCONNECTED:
        case WEBSOCKET_EVENT_CLOSED:
        case WEBSOCKET_EVENT_ERROR:
            if (self->_connected.exchange(false)) ESP_LOGW(TAG, "disconnected");
            self->_capture.store(false);
            self->_dropped.store(true);
            break;
        case WEBSOCKET_EVENT_DATA:
            if (ev->op_code != 0x2 && ev->op_code != 0x0) break;  // binary (and its continuations) only
            // A frame may arrive in pieces: collect it, then handle it whole.
            if (ev->payload_offset == 0) self->_rx_len = 0;
            if (self->_rx_len + ev->data_len > sizeof(self->_rx)) {
                self->_rx_len = 0;  // too big: drop
                break;
            }
            std::memcpy(self->_rx + self->_rx_len, ev->data_ptr, ev->data_len);
            self->_rx_len += ev->data_len;
            if (static_cast<int>(self->_rx_len) >= ev->payload_len) {
                self->handleFrame(self->_rx, self->_rx_len);
                self->_rx_len = 0;
            }
            break;
        default:
            break;
    }
}

void AudioLink::handleFrame(const uint8_t* data, size_t len)
{
    audio::Header h;
    if (!audio::decodeHeader(data, len, h)) return;
    const uint8_t* payload = data + audio::kHeaderBytes;
    switch (h.kind) {
        case audio::Kind::SpeakerPcm: {
            // The payload is little-endian 16-bit, which is the P4's own byte order.
            xSemaphoreTake(_lock, portMAX_DELAY);
            _jb->push(reinterpret_cast<const int16_t*>(payload), h.length / 2);
            xSemaphoreGive(_lock);
            _frames_in.fetch_add(1);
            break;
        }
        case audio::Kind::SpeakerEnd:
            xSemaphoreTake(_lock, portMAX_DELAY);
            _jb->markEnd();
            xSemaphoreGive(_lock);
            break;
        case audio::Kind::SpeakerStop:
            xSemaphoreTake(_lock, portMAX_DELAY);
            _jb->clear();
            xSemaphoreGive(_lock);
            break;
        case audio::Kind::CaptureStart:
            _capture.store(true);
            break;
        case audio::Kind::CaptureStop:
            _capture.store(false);
            break;
        case audio::Kind::Volume:
            if (h.length >= 1 && payload[0] <= 100) {
                _volume.store(payload[0]);
                audio_io_set_volume(payload[0]);
                _volume_changed.store(payload[0]);
            }
            break;
        default:
            break;
    }
}
