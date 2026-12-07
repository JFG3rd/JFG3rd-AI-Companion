#include "AudioLink.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "AudioFrame.h"
#include "audio_io.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "speex/speex_echo.h"
#include "speex/speex_preprocess.h"

namespace {
const char* TAG = "audio_link";
constexpr size_t kBufferSamples  = audio::kSampleRate * 4;      // 4 s of speech
constexpr size_t kPrefillSamples = audio::kSampleRate * 3 / 20; // 150 ms before playback starts
constexpr size_t kMicFramesPerSend    = 3;    // 60 ms of microphone per message (1920 bytes)
constexpr uint32_t kMicQuietAfterPlayMs = 400;  // no microphone while the speaker plays, and this long after
constexpr uint8_t kDefaultBargeMarginDb = 14;
constexpr uint32_t kBargeStreamMs = 8000;  // after a barge-in the cleaned mic goes out this long
constexpr uint32_t kRefTestMaxMs = 30000;  // an echo test the Pi forgets to end stops by itself
constexpr uint32_t kAmpOffAfterMs = 300;                        // idle this long: amplifier off
}  // namespace

bool AudioLink::begin(const char* device_id, uint8_t volume, uint8_t volume_max)
{
    std::snprintf(_device_id, sizeof(_device_id), "%s", device_id);
    _volume.store(volume > 100 ? 70 : volume);
    _volume_max.store(audio::clampVolumeMax(volume_max));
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
    applyVolume();
    xTaskCreatePinnedToCore(playbackEntry, "audio_out", 4096, this, 6, nullptr, 1);
    xTaskCreatePinnedToCore(linkEntry, "audio_link", 4096, this, 4, nullptr, 0);
    // 8 KB: a failed send logs deep inside the Wi-Fi stack (4 KB overflowed on Wi-Fi drops, 2026-12-04),
    // and speexdsp's calls need their share (slice F).
    xTaskCreatePinnedToCore(captureEntry, "audio_in", 8192, this, 5, nullptr, 1);  // + the echo canceller
    return true;
}

void AudioLink::setVolume(uint8_t volume)
{
    if (volume > 100) volume = 100;
    _volume.store(volume);
    applyVolume();
}

void AudioLink::applyVolume()
{
    audio_io_set_volume(audio::codecVolume(_volume.load(), _volume_max.load()));
}

void AudioLink::setCredentials(const PiCreds& creds)
{
    xSemaphoreTake(_lock, portMAX_DELAY);
    *_creds         = creds;
    _target_changed = true;
    xSemaphoreGive(_lock);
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
    s.barge_on    = _barge_on.load();
    s.barge_ins   = _barge_ins.load();
    s.echo_reduction_db = static_cast<int8_t>(_echo_red_db);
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
    alignas(4) static int16_t raw[audio::kFrameSamples], ref[audio::kFrameSamples];
    UBaseType_t stack_low = UINT32_MAX;  // the least stack left so far (bytes), logged when it drops
    auto* batch     = reinterpret_cast<int16_t*>(msg + audio::kHeaderBytes);
    size_t have     = 0;  // frames in the batch
    uint16_t seq    = 0;
    uint16_t peak   = 0;
    TickType_t peak_since = xTaskGetTickCount();
    bool ref_on     = false;  // the codec's echo reference, while barge-in is on
    bool was_speaking = false;
    for (;;) {
        if (_ref_test.load()) {  // the echo test: both slots, while the speaker plays too
            have   = 0;
            ref_on = false;  // it ends with the reference off
            sendMicRef(seq);
            continue;
        }
        const bool barge = _barge_on.load() && !_privacy.load() && _connected.load() && bargeReady();
        _barge.setMarginDb(static_cast<float>(_barge_margin.load()));
        if (barge != ref_on) {
            audio_io_set_reference(barge);
            ref_on = barge;
        }
        int16_t* pcm     = batch + have * audio::kFrameSamples;
        const size_t got = barge ? audio_io_capture_ref(raw, ref, audio::kFrameSamples, pdMS_TO_TICKS(100))
                                 : audio_io_capture(pcm, audio::kFrameSamples, pdMS_TO_TICKS(100));
        if (got != audio::kFrameSamples) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        const bool speaking = xTaskGetTickCount() - _sound_at.load() < pdMS_TO_TICKS(kMicQuietAfterPlayMs);
        if (barge) {
            if (speaking) {
                // Slice F: the robot's own voice out (echo canceller, then residual suppression),
                // and is someone talking over it?
                if (!was_speaking) _barge.restart();
                const int64_t t0 = esp_timer_get_time();
                speex_echo_cancellation(_aec, raw, ref, pcm);
                const int64_t t1 = esp_timer_get_time();
                speex_preprocess_run(_pre, pcm);
                _aec_us += static_cast<uint32_t>(t1 - t0);
                _pre_us += static_cast<uint32_t>(esp_timer_get_time() - t1);
                ++_aec_frames;
                if (_aec_settled < kSettleFrames) ++_aec_settled;
                const float mic_rms = rms(raw), clean_rms = rms(pcm);
                if (mic_rms > 30.0f && clean_rms > 0.0f) {
                    const float red = 20.0f * std::log10(mic_rms / clean_rms);
                    _echo_red_db    = _echo_red_db == 0.0f ? red : _echo_red_db + 0.02f * (red - _echo_red_db);
                }
                std::memcpy(_preroll + _preroll_at * audio::kFrameSamples, pcm, sizeof(raw));
                _preroll_at = (_preroll_at + 1) % kPrerollFrames;
                _preroll_n  = _preroll_n < kPrerollFrames ? _preroll_n + 1 : kPrerollFrames;
                if (_trace.load()) {  // tuning: raw, cleaned and reference out; the detector only logs
                    traceLevels(mic_rms, clean_rms, rms(ref), seq);
                    if (_barge.feed(clean_rms) && _aec_settled >= kSettleFrames) {
                        ESP_LOGI(TAG, "trace: barge-in would fire (room %.0f, threshold %.0f dBFS)",
                                 static_cast<double>(_barge.floorDb()), static_cast<double>(_barge.thresholdDb()));
                        _barge.restart();
                    }
                } else if (_barge_until.load() == 0 && _barge.feed(clean_rms) && _aec_settled >= kSettleFrames) {
                    onBargeIn(seq, msg);
                    have = 0;
                    was_speaking = speaking;
                    continue;  // this frame went out with the pre-roll
                }
                if (_aec_frames >= 500) {  // every ~10 s of speech: what the canceller costs
                    ESP_LOGI(TAG, "echo canceller: %.2f + %.2f ms per 20 ms frame, echo %.0f dB down",
                             _aec_us / 1000.0 / _aec_frames, _pre_us / 1000.0 / _aec_frames,
                             static_cast<double>(_echo_red_db));
                    _aec_us     = 0;
                    _pre_us     = 0;
                    _aec_frames = 0;
                }
            } else {
                std::memcpy(pcm, raw, sizeof(raw));
                _preroll_n = 0;
            }
        }
        was_speaking = speaking;
        // After a barge-in the cleaned mic goes out at once, until the Pi takes over or 8 s pass.
        const TickType_t until = _barge_until.load();
        const bool streaming   = until != 0 && static_cast<int32_t>(xTaskGetTickCount() - until) < 0;
        if (!streaming && until != 0) _barge_until.store(0);
        if (!(_capture.load() || streaming) || _privacy.load() || !_connected.load() ||
            (speaking && !(barge && streaming))) {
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
        sendMic(msg, have, seq);
        have = 0;
        const UBaseType_t left = uxTaskGetStackHighWaterMark(nullptr);
        if (left + 256 < stack_low) {
            stack_low = left;
            ESP_LOGI(TAG, "microphone task: %u bytes of stack never used", static_cast<unsigned>(left));
        }
    }
}

// Tuning barge-in: per 20 ms frame the loudness of the raw mic, the cleaned mic and the
// reference (tenths of a dB, int16), 25 frames to a MicRef message (150 bytes every 0.5 s;
// the audio itself, 96 kB/s, broke the link).
void AudioLink::traceLevels(float raw_rms, float clean_rms, float ref_rms, uint16_t& seq)
{
    static constexpr size_t kPer = 25;
    alignas(4) static uint8_t msg[audio::kHeaderBytes + kPer * 3 * sizeof(int16_t)];
    static size_t n = 0;
    auto* out = reinterpret_cast<int16_t*>(msg + audio::kHeaderBytes);
    auto tenths = [](float r) {
        const float db = r > 0.0f ? 20.0f * std::log10(r / 32768.0f) : -120.0f;
        return static_cast<int16_t>(std::lround(std::max(db, -120.0f) * 10.0f));
    };
    out[3 * n]     = tenths(raw_rms);
    out[3 * n + 1] = tenths(clean_rms);
    out[3 * n + 2] = tenths(ref_rms);
    if (++n < kPer) return;
    n = 0;
    audio::Header h;
    h.kind   = audio::Kind::MicRef;
    h.seq    = seq++;
    h.length = static_cast<uint16_t>(kPer * 3 * sizeof(int16_t));
    audio::encodeHeader(msg, h);
    std::lock_guard<std::mutex> lock(_client_mutex);
    if (_client && _connected.load()) {
        esp_websocket_client_send_bin(_client, reinterpret_cast<const char*>(msg), static_cast<int>(sizeof(msg)),
                                      pdMS_TO_TICKS(1000));
    }
}

// `have` frames already in msg's payload, as one MicPcm message.
void AudioLink::sendMic(uint8_t* msg, size_t have, uint16_t& seq)
{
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
}

// Someone talks over the robot: tell the Pi (it stops the speech and listens), then send
// what was said so far (the cleaned pre-roll), so the first words are not lost.
void AudioLink::onBargeIn(uint16_t& seq, uint8_t* msg)
{
    ESP_LOGI(TAG, "barge-in: speech over the robot (room %.0f, threshold %.0f dBFS)",
             static_cast<double>(_barge.floorDb()), static_cast<double>(_barge.thresholdDb()));
    _barge_ins.fetch_add(1);
    const TickType_t until = xTaskGetTickCount() + pdMS_TO_TICKS(kBargeStreamMs);
    _barge_until.store(until == 0 ? 1 : until);
    uint8_t note[audio::kHeaderBytes];
    audio::Header h;
    h.kind   = audio::Kind::BargeIn;
    h.seq    = seq++;
    h.length = 0;
    audio::encodeHeader(note, h);
    {
        std::lock_guard<std::mutex> lock(_client_mutex);
        if (_client && _connected.load()) {
            esp_websocket_client_send_bin(_client, reinterpret_cast<const char*>(note), sizeof(note),
                                          pdMS_TO_TICKS(1000));
        }
    }
    auto* batch = reinterpret_cast<int16_t*>(msg + audio::kHeaderBytes);
    const size_t first = (_preroll_at + kPrerollFrames - _preroll_n) % kPrerollFrames;
    size_t have = 0;
    for (size_t k = 0; k < _preroll_n; ++k) {
        std::memcpy(batch + have * audio::kFrameSamples,
                    _preroll + ((first + k) % kPrerollFrames) * audio::kFrameSamples,
                    audio::kFrameSamples * sizeof(int16_t));
        if (++have == kMicFramesPerSend) {
            sendMic(msg, have, seq);
            have = 0;
        }
    }
    if (have) sendMic(msg, have, seq);
    _preroll_n = 0;
}

// The echo canceller and the residual-echo suppressor, made once (PSRAM), on first use.
bool AudioLink::bargeReady()
{
    if (_aec) return true;
    if (_aec_failed) return false;
    _preroll = static_cast<int16_t*>(
        heap_caps_calloc(kPrerollFrames * audio::kFrameSamples, sizeof(int16_t), MALLOC_CAP_SPIRAM));
    _aec = speex_echo_state_init(static_cast<int>(audio::kFrameSamples), kEchoTailSamples);
    _pre = speex_preprocess_state_init(static_cast<int>(audio::kFrameSamples), static_cast<int>(audio::kSampleRate));
    if (!_preroll || !_aec || !_pre) {
        ESP_LOGE(TAG, "no memory for the echo canceller: barge-in stays off");
        _aec_failed = true;
        return false;
    }
    int rate = static_cast<int>(audio::kSampleRate);
    speex_echo_ctl(_aec, SPEEX_ECHO_SET_SAMPLING_RATE, &rate);
    speex_preprocess_ctl(_pre, SPEEX_PREPROCESS_SET_ECHO_STATE, _aec);
    ESP_LOGI(TAG, "echo canceller ready (tail %d ms)", kEchoTailSamples * 1000 / static_cast<int>(audio::kSampleRate));
    return true;
}

float AudioLink::rms(const int16_t* pcm)
{
    float sum = 0.0f;
    for (size_t i = 0; i < audio::kFrameSamples; ++i) sum += static_cast<float>(pcm[i]) * pcm[i];
    return std::sqrt(sum / audio::kFrameSamples);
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

// The echo test (slice F, stage 0): 20 ms of the mic and the codec's echo reference,
// interleaved, sent as MicRef whatever the speaker does (privacy still wins). It ends
// on the Pi's RefTest 0, a dropped link, or after kRefTestMaxMs.
void AudioLink::sendMicRef(uint16_t& seq)
{
    alignas(4) static int16_t mic[audio::kFrameSamples], ref[audio::kFrameSamples];
    alignas(4) static uint8_t msg[audio::kHeaderBytes + 2 * audio::kFrameSamples * sizeof(int16_t)];
    if (audio_io_capture_ref(mic, ref, audio::kFrameSamples, pdMS_TO_TICKS(100)) != audio::kFrameSamples) {
        vTaskDelay(pdMS_TO_TICKS(10));
        return;
    }
    if (xTaskGetTickCount() - _ref_since.load() > pdMS_TO_TICKS(kRefTestMaxMs) || !_connected.load()) {
        stopRefTest();
        return;
    }
    if (_privacy.load()) return;
    auto* out = reinterpret_cast<int16_t*>(msg + audio::kHeaderBytes);
    for (size_t i = 0; i < audio::kFrameSamples; ++i) {
        out[2 * i]     = mic[i];
        out[2 * i + 1] = ref[i];
    }
    audio::Header h;
    h.kind   = audio::Kind::MicRef;
    h.seq    = seq++;
    h.length = static_cast<uint16_t>(2 * audio::kFrameSamples * sizeof(int16_t));
    audio::encodeHeader(msg, h);
    int sent = -1;
    {
        std::lock_guard<std::mutex> lock(_client_mutex);
        if (_client && _connected.load()) {
            sent = esp_websocket_client_send_bin(_client, reinterpret_cast<const char*>(msg),
                                                 static_cast<int>(sizeof(msg)), pdMS_TO_TICKS(1000));
        }
    }
    if (sent > 0) {
        _mic_frames.fetch_add(1);
    } else {
        _mic_dropped.fetch_add(1);
    }
}

void AudioLink::stopRefTest()
{
    if (_ref_test.exchange(false)) {
        audio_io_set_reference(false);  // the capture loop turns it on again if barge-in wants it
        ESP_LOGI(TAG, "echo test ended");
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
            xSemaphoreTake(_lock, portMAX_DELAY);
            *_conn_creds   = *_creds;  // the client keeps pointers into this copy
            const bool tls = _conn_creds->usable();
            std::snprintf(uri, sizeof(uri), "%s://%s:%u/audio", tls ? "wss" : "ws", _host,
                          static_cast<unsigned>(tls ? _port + 1 : _port));
            xSemaphoreGive(_lock);
            esp_websocket_client_config_t cfg = {};
            cfg.uri                    = uri;
            cfg.disable_auto_reconnect = true;  // see above
            cfg.network_timeout_ms     = 5000;
            cfg.buffer_size          = 1024;
            cfg.task_stack           = 4096;
            if (_conn_creds->usable()) {
                cfg.task_stack       = 8192;  // the TLS handshake
                cfg.cert_pem         = reinterpret_cast<const char*>(_conn_creds->ca);
                cfg.cert_len         = _conn_creds->ca_len;
                cfg.client_cert      = reinterpret_cast<const char*>(_conn_creds->cert);
                cfg.client_cert_len  = _conn_creds->cert_len;
                cfg.client_key       = reinterpret_cast<const char*>(_conn_creds->key);
                cfg.client_key_len   = _conn_creds->key_len;
                cfg.cert_common_name = kPiCertName;
            }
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
            _barge_until.store(0);  // the Pi has heard what it wanted
            break;
        case audio::Kind::BargeMode:
            if (h.length >= 2) {
                const bool on = payload[0] == 1;
                if (on != _barge_on.load()) ESP_LOGI(TAG, "barge-in %s (margin %u dB)", on ? "on" : "off", payload[1]);
                _barge_margin.store(payload[1] >= 3 && payload[1] <= 30 ? payload[1] : kDefaultBargeMarginDb);
                _barge_on.store(on);
            }
            break;
        case audio::Kind::RefTest:
            _trace.store(h.length >= 1 && payload[0] == 2);  // 2: the barge-in trace (while it speaks)
            if (h.length >= 1 && payload[0] == 2) {
                ESP_LOGI(TAG, "barge-in trace on");
            } else if (h.length >= 1 && payload[0] == 1) {
                if (audio_io_set_reference(true) == ESP_OK) {
                    _ref_since.store(xTaskGetTickCount());
                    _ref_test.store(true);
                    ESP_LOGI(TAG, "echo test: sending the mic and the echo reference");
                }
            } else {
                stopRefTest();
            }
            break;
        case audio::Kind::Mute:
            if (h.length >= 1) {
                _mute_wanted.store(payload[0] != 0 ? 1u : 0u);  // the app applies and saves it
                _mute_requests.fetch_add(1);
                ESP_LOGI(TAG, "mute %s from the Pi", payload[0] ? "on" : "off");
            }
            break;
        case audio::Kind::Volume:
            if (h.length >= 1 && payload[0] <= 100) {
                _volume.store(payload[0]);
                applyVolume();
                _volume_changed.store(payload[0]);
            }
            break;
        case audio::Kind::VolumeMax:
            if (h.length >= 1 && payload[0] >= audio::kVolumeMaxMin && payload[0] <= 100) {
                _volume_max.store(payload[0]);
                applyVolume();
                _volume_max_changed.store(payload[0]);
                ESP_LOGI(TAG, "speaker maximum %u %% from the Pi", payload[0]);
            }
            break;
        default:
            break;
    }
}
