#include "RadarTracker.h"

#include <esp_log.h>

static const char* TAG = "RadarTracker";

bool RadarTracker::begin(const RadarSerialConfig& cfg)
{
    _cfg = cfg;
    if (_cfg.port == nullptr) {
        ESP_LOGE(TAG, "no serial port configured");
        return false;
    }
    // RX buffer must be sized before begin().
    _cfg.port->setRxBufferSize(_cfg.rx_buffer_bytes);
    _cfg.port->begin(_cfg.baud, _cfg.serial_config, _cfg.rx_pin, _cfg.tx_pin);
    _started = true;
    ESP_LOGI(TAG, "LD2450 serial: rx=GPIO%d tx=GPIO%d %lu baud 8N1, rx buffer %u", _cfg.rx_pin, _cfg.tx_pin,
             static_cast<unsigned long>(_cfg.baud), static_cast<unsigned>(_cfg.rx_buffer_bytes));
    return true;
}

void RadarTracker::poll(uint32_t now_ms)
{
    if (!_started || _paused) {
        return;
    }
    uint8_t chunk[128];
    size_t budget = _cfg.max_bytes_per_poll;
    while (budget > 0) {
        const int avail = _cfg.port->available();
        if (avail <= 0) {
            break;
        }
        size_t want = static_cast<size_t>(avail);
        if (want > sizeof(chunk)) want = sizeof(chunk);
        if (want > budget) want = budget;
        const size_t got = _cfg.port->read(chunk, want);
        if (got == 0) {
            break;
        }
        budget -= got;
        const size_t frames = _parser.feed(chunk, got);
        if (frames > 0) {
            _latest        = _parser.lastFrame();
            _last_frame_ms = now_ms;
            _have_frame    = true;
            for (size_t i = 0; i < frames; ++i) {
                _rate.onFrame();
            }
        }
    }
}

void RadarTracker::process(uint32_t now_ms)
{
    _rate.update(now_ms);
    _snap.stats             = _parser.stats();
    _snap.frame_rate_hz     = _rate.hz();
    _snap.last_frame_age_ms = _have_frame ? now_ms - _last_frame_ms : UINT32_MAX;
    _snap.status = ld2450::classifyStatus(_snap.stats.valid_frames, _snap.last_frame_age_ms, _cfg.stale_after_ms);

    if (_snap.status == ld2450::RadarStatus::Ok) {
        _snap.frame  = _latest;
        _snap.count  = _latest.count();
        _snap.active = ld2450::selectNearest(_latest);
    } else {
        // Stale data must not be presented as a live person.
        _snap.frame  = ld2450::Frame{};
        _snap.count  = 0;
        _snap.active = -1;
    }
}

void RadarTracker::setPaused(bool paused)
{
    if (paused == _paused) {
        return;
    }
    _paused = paused;
    if (!paused && _started) {
        while (_cfg.port->available() > 0) {
            _cfg.port->read();
        }
    }
    ESP_LOGI(TAG, "radar %s", paused ? "paused" : "resumed");
}
