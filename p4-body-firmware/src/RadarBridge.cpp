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
        // Frames stopped while bytes keep coming: the rate changed (or a few frames
        // were found by chance at a wrong one). Search again.
        if (got > 0 && _have_frame && now - _last_frame_ms > 3000) {
            ESP_LOGW(TAG, "frames stopped at %lu baud while bytes arrive: searching the rate again",
                     static_cast<unsigned long>(kBauds[_baud_index]));
            _have_frame    = false;
            _search_bytes  = 0;
            _baud_since_ms = now;
        }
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
                    ESP_LOGW(TAG, "LD2450 frames at %lu baud (not the usual %lu)",
                             static_cast<unsigned long>(kBauds[_baud_index]),
                             static_cast<unsigned long>(config::RADAR_BAUD));
                    _baud_switch_due = !_baud_switch_tried;
                }
                _rate.onFrame();
                _last_frame_ms = now;
                _have_frame    = true;
                forward(_parser.lastRawFrame(), now);
            }
        }
        if (_baud_switch_due) {
            _baud_switch_due   = false;
            _baud_switch_tried = true;
            switchRadarBaud(now);
            continue;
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

// Hi-Link's LD24xx command frame: FD FC FB FA, length (LE: the command word and
// its value), command (LE), value, 04 03 02 01. The ack carries the command | 0x0100
// and a status word, 0 = done.
bool RadarBridge::command(uint16_t cmd, const uint8_t* value, size_t value_len, uint32_t timeout_ms)
{
    const auto port = static_cast<uart_port_t>(config::RADAR_UART_NUM);
    uint8_t out[16];
    size_t n = 0;
    for (uint8_t b : {0xFD, 0xFC, 0xFB, 0xFA}) out[n++] = b;
    const uint16_t len = static_cast<uint16_t>(2 + value_len);
    out[n++] = static_cast<uint8_t>(len & 0xFF);
    out[n++] = static_cast<uint8_t>(len >> 8);
    out[n++] = static_cast<uint8_t>(cmd & 0xFF);
    out[n++] = static_cast<uint8_t>(cmd >> 8);
    for (size_t i = 0; i < value_len && n < sizeof(out) - 4; ++i) out[n++] = value[i];
    for (uint8_t b : {0x04, 0x03, 0x02, 0x01}) out[n++] = b;
    uart_flush_input(port);
    uart_write_bytes(port, out, n);

    // Look for FD FC FB FA, len, (cmd | 0x0100), status 00 00 among whatever arrives.
    uint8_t win[10] = {};
    size_t have = 0;
    uint8_t seen[64];  // what came back, for the log when it fails
    size_t seen_n = 0;
    const uint16_t want = static_cast<uint16_t>(cmd | 0x0100);
    const uint32_t until = nowMs() + timeout_ms;
    while (static_cast<int32_t>(until - nowMs()) > 0) {
        uint8_t b;
        if (uart_read_bytes(port, &b, 1, pdMS_TO_TICKS(20)) != 1) continue;
        if (seen_n < sizeof(seen)) seen[seen_n++] = b;
        if (have < sizeof(win)) {
            win[have++] = b;
        } else {
            std::memmove(win, win + 1, sizeof(win) - 1);
            win[sizeof(win) - 1] = b;
        }
        if (have == sizeof(win) && win[0] == 0xFD && win[1] == 0xFC && win[2] == 0xFB && win[3] == 0xFA &&
            (win[6] | (win[7] << 8)) == want) {
            // The rest of the ack (len counts from the command word) and its footer, for the log.
            const size_t rest = static_cast<size_t>(win[4] | (win[5] << 8)) - 4 + 4;
            for (size_t i = 0; i < rest && seen_n < sizeof(seen); ++i) {
                if (uart_read_bytes(port, &b, 1, pdMS_TO_TICKS(50)) == 1) seen[seen_n++] = b;
            }
            const uint16_t status = static_cast<uint16_t>(win[8] | (win[9] << 8));
            if (status == 0) return true;
            ESP_LOGW(TAG, "command 0x%04X: the radar answered with status 0x%04X:", cmd, status);
            ESP_LOG_BUFFER_HEX_LEVEL(TAG, seen, seen_n, ESP_LOG_WARN);
            // Firmware 2.14 answers "open settings" with an unusual status but does open them:
            // the commands after it decide.
            return cmd == 0x00FF;
        }
    }
    ESP_LOGW(TAG, "command 0x%04X failed; sent %u bytes, received %u:", cmd, static_cast<unsigned>(n),
             static_cast<unsigned>(seen_n));
    ESP_LOG_BUFFER_HEX_LEVEL(TAG, out, n, ESP_LOG_WARN);
    if (seen_n) ESP_LOG_BUFFER_HEX_LEVEL(TAG, seen, seen_n, ESP_LOG_WARN);
    return false;
}

// The radar runs at another rate (Hi-Link's app or a firmware update set it, and
// the app could not set it back): open its settings, set 256000, restart it. The
// new rate stays in the radar. If anything fails, the baud search finds it again.
void RadarBridge::switchRadarBaud(uint32_t now_ms)
{
    const auto port = static_cast<uart_port_t>(config::RADAR_UART_NUM);
    const uint32_t from = kBauds[_baud_index];
    // 0x0007 = 256000 in the LD2450's baud-rate table (1 = 9600 ... 8 = 460800).
    static_assert(config::RADAR_BAUD == 256000, "the command below sets 256000");
    const uint8_t enable[] = {0x01, 0x00};
    const uint8_t baud[]   = {0x07, 0x00};
    if (!command(0x00FF, enable, sizeof(enable), 1000)) {
        ESP_LOGW(TAG, "the radar did not open its settings at %lu baud; it stays there",
                 static_cast<unsigned long>(from));
        command(0x00FE, nullptr, 0, 500);  // close them, in case
        return;
    }
    if (!command(0x00A1, baud, sizeof(baud), 1000)) {
        ESP_LOGW(TAG, "the radar refused 256000 baud; it stays at %lu", static_cast<unsigned long>(from));
        command(0x00FE, nullptr, 0, 500);
        return;
    }
    const bool restarted = command(0x00A3, nullptr, 0, 1000);  // applies (and keeps) the new rate
    ESP_LOGW(TAG, "radar set from %lu to %lu baud%s; listening at %lu", static_cast<unsigned long>(from),
             static_cast<unsigned long>(config::RADAR_BAUD), restarted ? " and restarted" : " (no restart ack)",
             static_cast<unsigned long>(config::RADAR_BAUD));
    _baud_index    = 0;  // kBauds[0] is config::RADAR_BAUD
    _have_frame    = false;
    _search_bytes  = 0;
    _baud_since_ms = now_ms;  // the search waits 2 s and 200 bytes before trying another rate; a restarting radar sends none
    uart_set_baudrate(port, config::RADAR_BAUD);
    uart_flush_input(port);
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
