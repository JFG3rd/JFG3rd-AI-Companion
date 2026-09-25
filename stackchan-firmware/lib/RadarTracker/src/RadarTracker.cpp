#include "RadarTracker.h"

#include <WiFi.h>
#include <esp_log.h>

static const char* TAG = "RadarTracker";

const char* toString(RadarSource s)
{
    switch (s) {
        case RadarSource::Uart:    return "uart";
        case RadarSource::Network: return "body";
        case RadarSource::None:
        default:                   return "none";
    }
}

bool RadarTracker::begin(const RadarSerialConfig& cfg)
{
    _cfg = cfg;
    if (_cfg.port != nullptr) {
        // RX buffer must be sized before begin().
        _cfg.port->setRxBufferSize(_cfg.rx_buffer_bytes);
        _cfg.port->begin(_cfg.baud, _cfg.serial_config, _cfg.rx_pin, _cfg.tx_pin);
        _uart_started = true;
        ESP_LOGI(TAG, "LD2450 on PORT.C: rx=GPIO%d tx=GPIO%d %lu baud 8N1, rx buffer %u", _cfg.rx_pin, _cfg.tx_pin,
                 static_cast<unsigned long>(_cfg.baud), static_cast<unsigned>(_cfg.rx_buffer_bytes));
    }
    if (_cfg.network) {
        // The socket opens once Wi-Fi is up (pollNetwork).
        ESP_LOGI(TAG, "LD2450 on the body display: frames on UDP port %u, subscribe to port %u", _cfg.listen_port,
                 _cfg.subscribe_port);
    }
    return _uart_started || _cfg.network;
}

void RadarTracker::poll(uint32_t now_ms)
{
    if (_paused) {
        return;
    }
    if (_uart_started) {
        pollUart(now_ms);
    }
    if (_cfg.network) {
        pollNetwork(now_ms);
    }
}

void RadarTracker::pollUart(uint32_t now_ms)
{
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
        onFrames(RadarSource::Uart, _uart_parser.feed(chunk, got), now_ms);
    }
}

void RadarTracker::pollNetwork(uint32_t now_ms)
{
    if (WiFi.status() != WL_CONNECTED) {
        if (_udp_open) {
            _udp.stop();
            _udp_open = false;
        }
        return;
    }
    if (!_udp_open) {
        _udp_open = _udp.begin(_cfg.listen_port) == 1;
        if (!_udp_open) {
            return;
        }
        _last_subscribe_ms = now_ms - radarlink::kSubscribeIntervalMs;  // subscribe right away
    }

    // Ask the body for frames: a subnet broadcast, so it needs no Pi and no
    // configuration; the body answers by unicast to whoever asked last. Without
    // a body display nobody answers, and the UART source carries on alone.
    if (now_ms - _last_subscribe_ms >= radarlink::kSubscribeIntervalMs) {
        _last_subscribe_ms = now_ms;
        uint8_t msg[radarlink::kSubscribeMaxSize];
        const size_t n = radarlink::encodeSubscribe(msg, sizeof(msg), _cfg.listen_port, _cfg.device_id);
        if (n > 0 && _udp.beginPacket(WiFi.broadcastIP(), _cfg.subscribe_port) == 1) {
            _udp.write(msg, n);
            _udp.endPacket();
        }
    }

    for (uint8_t i = 0; i < _cfg.max_packets_per_poll; ++i) {
        const int size = _udp.parsePacket();
        if (size <= 0) {
            break;
        }
        uint8_t buf[radarlink::kFrameDatagramSize + 1];
        const int got = _udp.read(buf, sizeof(buf));
        _udp.clear();  // drop anything larger than a frame datagram
        uint32_t seq         = 0;
        const uint8_t* frame = nullptr;
        if (got != size || !radarlink::decodeFrame(buf, static_cast<size_t>(got), seq, frame)) {
            continue;  // not ours or damaged: the parser never sees it
        }
        _seq.onPacket(seq);
        if (_seq.lastWasLate()) {
            continue;  // older than a frame already used
        }
        _sender = _udp.remoteIP();
        onFrames(RadarSource::Network, _net_parser.feed(frame, radarlink::kFrameBytes), now_ms);
    }
}

void RadarTracker::onFrames(RadarSource from, size_t frames, uint32_t now_ms)
{
    if (frames == 0) {
        return;
    }
    if (from == RadarSource::Uart) {
        _have_uart    = true;
        _last_uart_ms = now_ms;
    } else if (_have_uart && now_ms - _last_uart_ms < _cfg.stale_after_ms) {
        return;  // a radar on the head's own UART wins while it is live
    }
    if (from != _source) {
        ESP_LOGI(TAG, "radar source: %s", toString(from));
        _source = from;
    }
    _latest        = (from == RadarSource::Uart ? _uart_parser : _net_parser).lastFrame();
    _last_frame_ms = now_ms;
    _have_frame    = true;
    for (size_t i = 0; i < frames; ++i) {
        _rate.onFrame();
    }
}

void RadarTracker::process(uint32_t now_ms)
{
    _rate.update(now_ms);
    const ld2450::LD2450Parser& p = _source == RadarSource::Network ? _net_parser : _uart_parser;
    _snap.stats             = p.stats();
    _snap.source            = _source;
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
    if (!paused) {
        if (_uart_started) {
            while (_cfg.port->available() > 0) {
                _cfg.port->read();
            }
        }
        while (_udp_open && _udp.parsePacket() > 0) {
            _udp.clear();
        }
    }
    ESP_LOGI(TAG, "radar %s", paused ? "paused" : "resumed");
}
