#include "RadarBridge.h"

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "Config.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

static const char* TAG = "radar";

namespace {
uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }
}  // namespace

bool RadarBridge::begin()
{
    const uart_config_t uc = {
        .baud_rate  = static_cast<int>(config::RADAR_BAUD),
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk = UART_SCLK_DEFAULT,
        .flags      = {},
    };
    const auto port = static_cast<uart_port_t>(config::RADAR_UART_NUM);
    if (uart_driver_install(port, config::RADAR_RX_BUFFER_BYTES, 0, 0, nullptr, 0) != ESP_OK ||
        uart_param_config(port, &uc) != ESP_OK ||
        uart_set_pin(port, config::RADAR_TX_PIN, config::RADAR_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) !=
            ESP_OK) {
        ESP_LOGE(TAG, "UART%d setup failed; radar bridge off", config::RADAR_UART_NUM);
        return false;
    }

    // Subscribes arrive as subnet broadcasts on this port. Binding works before
    // Wi-Fi is up; datagrams simply start arriving once it is.
    _sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (_sock >= 0) {
        sockaddr_in addr = {};
        addr.sin_family      = AF_INET;
        addr.sin_port        = htons(radarlink::kSubscribePort);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            ESP_LOGE(TAG, "bind to UDP %u failed (errno %d)", radarlink::kSubscribePort, errno);
            close(_sock);
            _sock = -1;
        }
    }
    if (_sock < 0) {
        ESP_LOGE(TAG, "no UDP socket; frames will not reach the head");
    }

    ESP_LOGI(TAG, "LD2450 on UART%d rx=GPIO%d tx=GPIO%d %lu baud; head subscribes on UDP %u",
             config::RADAR_UART_NUM, config::RADAR_RX_PIN, config::RADAR_TX_PIN,
             static_cast<unsigned long>(config::RADAR_BAUD), radarlink::kSubscribePort);
    return xTaskCreatePinnedToCore(taskEntry, "radar", config::RADAR_TASK_STACK, this, config::RADAR_TASK_PRIORITY,
                                   nullptr, config::RADAR_TASK_CORE) == pdPASS;
}

RadarBridgeStatus RadarBridge::status() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    RadarBridgeStatus s = _status;
    s.sent        = _sent.load();
    s.send_errors = _send_errors.load();
    return s;
}

void RadarBridge::taskEntry(void* arg)
{
    static_cast<RadarBridge*>(arg)->taskLoop();
}

void RadarBridge::taskLoop()
{
    const auto port = static_cast<uart_port_t>(config::RADAR_UART_NUM);
    uint8_t buf[128];
    for (;;) {
        // The read timeout paces the loop: the LD2450 sends ~10 frames/s.
        const int got = uart_read_bytes(port, buf, sizeof(buf), pdMS_TO_TICKS(20));
        const uint32_t now = nowMs();
        // Bytes but no frames: show what arrives (at most every 10 s), and try the
        // LD2450's other baud rates. A firmware update with Hi-Link's app can reset
        // it to another rate; read at the wrong one, its frames arrive as zeros.
        if (got > 0 && !_have_frame) {
            _search_bytes += static_cast<uint32_t>(got);
            if (got >= 8 && now - _last_dump_ms >= 10000) {
                _last_dump_ms = now;
                ESP_LOGW(TAG, "bytes but no LD2450 frames at %lu baud; the first %d:",
                         static_cast<unsigned long>(kBauds[_baud_index]), got);
                ESP_LOG_BUFFER_HEX_LEVEL(TAG, buf, got > 32 ? 32 : got, ESP_LOG_WARN);
            }
            if (_search_bytes >= 200 && now - _baud_since_ms >= 2000) {
                _baud_index    = (_baud_index + 1) % (sizeof(kBauds) / sizeof(kBauds[0]));
                _baud_since_ms = now;
                _search_bytes  = 0;
                uart_set_baudrate(port, kBauds[_baud_index]);
                uart_flush_input(port);
                ESP_LOGW(TAG, "no frames: trying %lu baud", static_cast<unsigned long>(kBauds[_baud_index]));
            }
        }
        for (int i = 0; i < got; ++i) {
            if (_parser.push(buf[i])) {
                if (!_have_frame && kBauds[_baud_index] != config::RADAR_BAUD) {
                    ESP_LOGW(TAG, "LD2450 frames at %lu baud (not the usual %lu): set it back in Hi-Link's app",
                             static_cast<unsigned long>(kBauds[_baud_index]),
                             static_cast<unsigned long>(config::RADAR_BAUD));
                }
                _rate.onFrame();
                _last_frame_ms = now;
                _have_frame    = true;
                forward(_parser.lastRawFrame(), now);
            }
        }
        pollSubscribes(now);

        _rate.update(now);
        {
            std::lock_guard<std::mutex> lock(_mutex);
            _status.stats             = _parser.stats();
            _status.frame_rate_hz     = _rate.hz();
            _status.last_frame_age_ms = _have_frame ? now - _last_frame_ms : UINT32_MAX;
            _status.status = ld2450::classifyStatus(_status.stats.valid_frames, _status.last_frame_age_ms,
                                                    config::RADAR_STALE_MS);
            _status.head_subscribed = _sub.active(now);
            _status.frame           = _parser.lastFrame();
            _status.paused          = _paused.load();
        }
        if (now - _last_log_ms >= config::RADAR_LOG_INTERVAL_MS) {
            _last_log_ms = now;
            const RadarBridgeStatus s = status();
            // bytes: everything the UART delivered, frames or not (a wrong baud rate gives bytes, no frames).
            ESP_LOGI(TAG, "%s %.1f Hz valid=%lu invalid=%lu bytes=%lu -> head %s: sent=%lu errors=%lu",
                     ld2450::toString(s.status), static_cast<double>(s.frame_rate_hz),
                     static_cast<unsigned long>(s.stats.valid_frames), static_cast<unsigned long>(s.stats.invalid_frames),
                     static_cast<unsigned long>(s.stats.bytes_received),
                     s.head_subscribed ? s.head_ip : "(none subscribed)", static_cast<unsigned long>(s.sent),
                     static_cast<unsigned long>(s.send_errors));
        }
    }
}

void RadarBridge::pollSubscribes(uint32_t now_ms)
{
    if (_sock < 0) {
        return;
    }
    for (int i = 0; i < 4; ++i) {
        uint8_t msg[radarlink::kSubscribeMaxSize + 1];
        sockaddr_in from = {};
        socklen_t from_len = sizeof(from);
        const int n = recvfrom(_sock, msg, sizeof(msg), MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (n <= 0) {
            return;
        }
        uint16_t port = 0;
        char id[radarlink::kIdMax + 1];
        if (!radarlink::decodeSubscribe(msg, static_cast<size_t>(n), port, id, sizeof(id))) {
            continue;
        }
        const bool was_active = _sub.active(now_ms);
        const bool changed    = !was_active || _sub.ip() != from.sin_addr.s_addr || _sub.port() != port;
        _sub.onSubscribe(from.sin_addr.s_addr, port, id, now_ms);
        if (changed) {
            std::lock_guard<std::mutex> lock(_mutex);
            inet_ntoa_r(from.sin_addr, _status.head_ip, sizeof(_status.head_ip));
            std::snprintf(_status.head_id, sizeof(_status.head_id), "%s", id);
            ESP_LOGI(TAG, "head %s at %s:%u subscribed to radar frames", id, _status.head_ip, port);
        }
    }
}

void RadarBridge::forward(const uint8_t* frame, uint32_t now_ms)
{
    if (_sock < 0 || !_sub.active(now_ms) || _paused.load()) {
        return;  // nobody asked (no head, or it went away), or an upload is running: keep the air quiet
    }
    uint8_t dgram[radarlink::kFrameDatagramSize];
    const size_t n = radarlink::encodeFrame(dgram, sizeof(dgram), _seq++, frame);
    sockaddr_in to = {};
    to.sin_family      = AF_INET;
    to.sin_port        = htons(_sub.port());
    to.sin_addr.s_addr = _sub.ip();
    if (sendto(_sock, dgram, n, 0, reinterpret_cast<sockaddr*>(&to), sizeof(to)) == static_cast<int>(n)) {
        _sent.fetch_add(1);
    } else {
        _send_errors.fetch_add(1);
    }
}
