#include "WebSocketBridge.h"

#include <ArduinoOTA.h>
#include "NetbiosName.h"
#include <WebSocketsClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_task_wdt.h>

#include "WifiStore.h"

#include <algorithm>
#include <initializer_list>
#include <cstring>
#include <strings.h>

static const char* TAG = "WSBridge";

// Single client instance; only the bridge task touches it.
static WebSocketsClient s_ws;

namespace {
constexpr uint32_t kStatusRefreshMs = 1000;
// The loop's pace (2026-12-10): it polled every 2 ms, and with each round asking the Wi-Fi driver for the
// access point and polling TLS, the task took ~35 % of core 0 while the live view ran. Now it waits up to
// kIdleWaitMs for something to send (send() wakes it at once); what comes in waits at most that long.
constexpr uint32_t kIdleWaitMs      = 10;
constexpr int kMaxFramesPerRound    = 8;     // incoming messages handled back to back in one round
constexpr uint32_t kOtaPollMs       = 100;   // the OTA invitation is a UDP packet the uploader repeats
constexpr uint32_t kScanTimeoutMs   = 10000;  // a scan that never finishes: join blind
constexpr uint32_t kTrySeenMs       = 15000;  // a network the scan saw: time to join it
constexpr uint32_t kTryUnseenMs     = 8000;   // one the scan didn't see (hidden, or missed)
constexpr uint32_t kNoNetworkWaitMs = 15000;  // none joined: scan again after this
constexpr uint32_t kNoListWaitMs    = 30000;  // nothing saved at all
// Self-repair (2026-12-05: the head stayed off the Pi for 9 h overnight with Wi-Fi "up"): the Pi link
// down this long while Wi-Fi says connected: leave the network and join it afresh (scan, DHCP, DNS).
constexpr uint32_t kRejoinAfterMs   = 5UL * 60 * 1000;
constexpr uint32_t kPinCheckMs      = 10UL * 60 * 1000;  // on another access point: look for the pinned one
constexpr int kPinMinRssi           = -80;               // ... and go back only if it is usable
// ... and still no link after this long: restart the head (the Pi may simply be off; a restart
// every hour then is harmless: the servos start limp and come up slowly).
constexpr uint32_t kRestartAfterMs  = 60UL * 60 * 1000;

IPAddress toIp(uint32_t host_order)
{
    return IPAddress(static_cast<uint8_t>(host_order >> 24), static_cast<uint8_t>(host_order >> 16),
                     static_cast<uint8_t>(host_order >> 8), static_cast<uint8_t>(host_order));
}
}  // namespace

bool WebSocketBridge::begin(const BridgeConfig& cfg)
{
    for (char** p : {&_pending_ca, &_pending_cert, &_pending_key, &_active_ca, &_active_cert, &_active_key}) {
        *p = static_cast<char*>(heap_caps_calloc(1, kPemMax, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!*p) *p = static_cast<char*>(calloc(1, kPemMax));
    }
    _cfg          = cfg;
    _reconnect_ms = cfg.reconnect_min_ms;
    {
        Preferences prefs;  // the pinned access point (setPinnedAp)
        if (prefs.begin("net", true)) {
            prefs.getString("ap_pin", _pin, sizeof(_pin));
            prefs.end();
        }
        std::memcpy(_status.pinned_ap, _pin, sizeof(_pin));
        if (_pin[0]) ESP_LOGI(TAG, "Wi-Fi: access point pinned to %s", _pin);
    }
    _tx           = xRingbufferCreate(cfg.tx_ring_bytes, RINGBUF_TYPE_NOSPLIT);
    _rx           = xRingbufferCreate(cfg.rx_ring_bytes, RINGBUF_TYPE_NOSPLIT);
    if (_tx == nullptr || _rx == nullptr) {
        ESP_LOGE(TAG, "ring buffer allocation failed");
        return false;
    }
    _ota_enabled = cfg.ota_password != nullptr && cfg.ota_password[0] != '\0';
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _status.ota_enabled = _ota_enabled;
    }
    const BaseType_t ok = xTaskCreatePinnedToCore(taskEntry, "net", cfg.task_stack, this, cfg.task_priority, &_task,
                                                  cfg.task_core);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "network task creation failed");
        return false;
    }
    return true;
}

bool WebSocketBridge::send(const char* data, size_t len)
{
    if (!_ws_connected.load() || len == 0) {
        return false;
    }
    if (xRingbufferSend(_tx, data, len, 0) != pdTRUE) {
        _tx_dropped.fetch_add(1);
        return false;
    }
    if (_task) xTaskNotifyGive(_task);  // out now, not at the end of the network task's wait
    return true;
}

bool WebSocketBridge::receive(char* out, size_t cap, size_t& len)
{
    size_t size = 0;
    void* item  = xRingbufferReceive(_rx, &size, 0);
    if (item == nullptr) {
        return false;
    }
    len = std::min(size, cap - 1);
    std::memcpy(out, item, len);
    out[len] = '\0';
    vRingbufferReturnItem(_rx, item);
    return true;
}

BridgeStatus WebSocketBridge::status() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    BridgeStatus s  = _status;
    s.ws_connected  = _ws_connected.load();
    s.tx_dropped    = _tx_dropped.load();
    s.rx_dropped    = _rx_dropped.load();
    return s;
}

void WebSocketBridge::taskEntry(void* arg)
{
    static_cast<WebSocketBridge*>(arg)->taskLoop();
}

size_t WebSocketBridge::scanResults(ScanResult* out, size_t max, bool& scanning) const
{
    std::lock_guard<std::mutex> lock(_mutex);
    scanning       = _scan_busy.load() || _scan_wanted.load();
    const size_t n = std::min(max, _scan_count);
    for (size_t i = 0; i < n; ++i) out[i] = _scan[i];
    return n;
}

// A fixed address for this network, or DHCP (0.0.0.0 everywhere turns DHCP back on).
namespace {
// "aa:bb:cc:dd:ee:ff" (either case) -> 6 bytes.
bool parseBssid(const char* text, uint8_t out[6])
{
    if (!text || std::strlen(text) != 17) return false;
    for (int i = 0; i < 6; ++i) {
        unsigned v = 0;
        for (int k = 0; k < 2; ++k) {
            const char c = text[i * 3 + k];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else return false;
        }
        if (i < 5 && text[i * 3 + 2] != ':') return false;
        out[i] = static_cast<uint8_t>(v);
    }
    return true;
}
}  // namespace

bool WebSocketBridge::setPinnedAp(const char* bssid)
{
    uint8_t bytes[6];
    char norm[18] = "";
    if (bssid && bssid[0]) {
        if (!parseBssid(bssid, bytes)) return false;
        std::snprintf(norm, sizeof(norm), "%02X:%02X:%02X:%02X:%02X:%02X", bytes[0], bytes[1], bytes[2], bytes[3],
                      bytes[4], bytes[5]);
    }
    {
        std::lock_guard<std::mutex> lock(_mutex);
        std::memcpy(_pin, norm, sizeof(_pin));
        std::memcpy(_status.pinned_ap, norm, sizeof(_status.pinned_ap));
    }
    Preferences prefs;
    if (prefs.begin("net", false)) {
        prefs.putString("ap_pin", norm);
        prefs.end();
    }
    ESP_LOGI(TAG, "Wi-Fi: access point %s%s", norm[0] ? "pinned to " : "", norm[0] ? norm : "not pinned (the strongest)");
    _pin_changed.store(true);
    return true;
}

void WebSocketBridge::pinnedAp(char* out, size_t cap) const
{
    std::lock_guard<std::mutex> lock(_mutex);
    std::snprintf(out, cap, "%s", _pin);
}

void WebSocketBridge::applyAddress(const wifi::Network& n)
{
    if (!n.ip.use_static) {
        WiFi.config(IPAddress(), IPAddress(), IPAddress());
        return;
    }
    const uint32_t dns = n.ip.dns ? n.ip.dns : n.ip.gateway;
    if (!WiFi.config(toIp(n.ip.ip), toIp(n.ip.gateway), toIp(n.ip.netmask), toIp(dns))) {
        ESP_LOGW(TAG, "fixed address for '%s' refused: using DHCP", n.ssid);
        WiFi.config(IPAddress(), IPAddress(), IPAddress());
    }
}

void WebSocketBridge::startTry(uint32_t now)
{
    const wifi::Network& n = _list.at(_order.index[_order_pos]);
    applyAddress(n);
    if (_pin_channel && std::strcmp(n.ssid, _pin_ssid) == 0) {
        WiFi.begin(n.ssid, n.pass, _pin_channel, _pin_bssid);  // the pinned access point, which the scan saw
        ESP_LOGI(TAG, "Wi-Fi: joining the pinned access point %02X:%02X:%02X:%02X:%02X:%02X (channel %d)",
                 _pin_bssid[0], _pin_bssid[1], _pin_bssid[2], _pin_bssid[3], _pin_bssid[4], _pin_bssid[5],
                 static_cast<int>(_pin_channel));
    } else {
        WiFi.begin(n.ssid, n.pass);  // the strongest (setSortMethod)
    }
    _join  = Join::Try;
    _since = now;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        std::snprintf(_status.ssid, sizeof(_status.ssid), "%s", n.ssid);
    }
    char ip[16];
    wifi::formatIp(n.ip.ip, ip, sizeof(ip));
    ESP_LOGI(TAG, "Wi-Fi: joining '%s' (%u/%u%s), %s%s", n.ssid, static_cast<unsigned>(_order_pos + 1),
             static_cast<unsigned>(_order.count), _order.seen[_order_pos] ? "" : ", not seen in the scan",
             n.ip.use_static ? "fixed address " : "DHCP", n.ip.use_static ? ip : "");
}

// One step of joining while not connected: scan, then the saved networks the
// scan saw in the user's order, then the others; none: wait, scan again.
void WebSocketBridge::joinStep(uint32_t now)
{
    switch (_join) {
        case Join::Joined:  // the link dropped: a fresh pass (a more preferred network may be here now)
        case Join::Scan:
            _list = _cfg.networks ? _cfg.networks->snapshot() : wifi::WifiList{};
            if (_list.count() == 0) {
                ESP_LOGW(TAG, "Wi-Fi: no saved networks (set WIFI_SSID in secrets.h)");
                _join = Join::Wait;
                _since = now;
                _wait_ms = kNoListWaitMs;
                return;
            }
            WiFi.disconnect();
            WiFi.scanNetworks(true);  // async: scanComplete() tells when
            _join  = Join::Scanning;
            _since = now;
            return;
        case Join::Scanning: {
            const int16_t n = WiFi.scanComplete();
            if (n == WIFI_SCAN_RUNNING && now - _since < kScanTimeoutMs) return;
            static char names[kScanMax][wifi::kSsidMax];
            static const char* ptrs[kScanMax];
            size_t count = 0;
            char pin[18];
            pinnedAp(pin, sizeof(pin));
            uint8_t want[6];
            const bool pinned = pin[0] && parseBssid(pin, want);
            _pin_channel      = 0;
            for (int16_t i = 0; pinned && i < n; ++i) {
                const uint8_t* b = WiFi.BSSID(i);
                if (b && std::memcmp(b, want, 6) == 0) {
                    std::memcpy(_pin_bssid, want, 6);
                    _pin_channel = WiFi.channel(i);
                    std::snprintf(_pin_ssid, sizeof(_pin_ssid), "%s", WiFi.SSID(i).c_str());
                    ESP_LOGI(TAG, "Wi-Fi: the pinned access point %s is here (rssi %d)", pin, static_cast<int>(WiFi.RSSI(i)));
                }
            }
            if (pinned && !_pin_channel) ESP_LOGW(TAG, "Wi-Fi: the pinned access point %s is not in range: the strongest", pin);
            for (int16_t i = 0; i < n && count < kScanMax; ++i) {
                std::snprintf(names[count], wifi::kSsidMax, "%s", WiFi.SSID(i).c_str());
                ptrs[count] = names[count];
                ++count;
            }
            WiFi.scanDelete();
            _order     = _list.joinOrder(ptrs, count);
            _order_pos = 0;
            char text[160] = "";
            for (size_t k = 0; k < _order.count; ++k) {
                std::strncat(text, k ? ", " : "", sizeof(text) - std::strlen(text) - 1);
                std::strncat(text, _list.at(_order.index[k]).ssid, sizeof(text) - std::strlen(text) - 1);
                if (!_order.seen[k]) std::strncat(text, " (not seen)", sizeof(text) - std::strlen(text) - 1);
            }
            ESP_LOGI(TAG, "Wi-Fi: %d networks in range; join order: %s", n < 0 ? 0 : n, text);
            startTry(now);
            return;
        }
        case Join::Try:
            if (now - _since < (_order.seen[_order_pos] ? kTrySeenMs : kTryUnseenMs)) return;
            ESP_LOGW(TAG, "Wi-Fi: '%s' not joined", _list.at(_order.index[_order_pos]).ssid);
            WiFi.disconnect();
            if (++_order_pos < _order.count) {
                startTry(now);
                return;
            }
            ESP_LOGW(TAG, "Wi-Fi: no saved network joined; scanning again in %lu s",
                     static_cast<unsigned long>(kNoNetworkWaitMs / 1000));
            _join    = Join::Wait;
            _since   = now;
            _wait_ms = kNoNetworkWaitMs;
            return;
        case Join::Wait:
            if (now - _since >= _wait_ms) _join = Join::Scan;
            return;
    }
}

// The web page's scan, while connected (an async scan keeps the link up).
// Pinned to an access point but on another (it was not in range when joining): every kPinCheckMs, scan
// (async, the link stays up) and go back to it when it is usable. A new pin moves the head at once.
void WebSocketBridge::pinStep(uint32_t now)
{
    char pin[18];
    pinnedAp(pin, sizeof(pin));
    // The access point recorded when the link came up (this task writes it; no reconnect happens without the
    // loop seeing Wi-Fi down first). Asking the driver (WiFi.BSSIDstr()) every round cost ~0.7 ms each.
    const bool on_pin = pin[0] && strcasecmp(_status.bssid, pin) == 0;
    if (!_page_scanning && !_pin_scanning && _pin_changed.exchange(false) && pin[0] && !on_pin) {
        ESP_LOGI(TAG, "Wi-Fi: moving to the pinned access point %s", pin);
        WiFi.disconnect();  // the loop sees Wi-Fi down: joinStep scans and joins it
        return;
    }
    if (!pin[0] || on_pin) {
        if (_pin_scanning) {
            WiFi.scanDelete();
            _pin_scanning = false;
        }
        return;
    }
    if (!_pin_scanning) {
        if (_page_scanning || now - _pin_check_at < kPinCheckMs) return;
        _pin_check_at = now;
        if (WiFi.scanNetworks(true) == WIFI_SCAN_FAILED) return;
        _pin_scanning = true;
        return;
    }
    const int16_t n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) return;
    int best = -128;
    for (int16_t i = 0; i < n; ++i) {
        if (WiFi.BSSIDstr(i).equalsIgnoreCase(pin)) best = std::max(best, static_cast<int>(WiFi.RSSI(i)));
    }
    WiFi.scanDelete();
    _pin_scanning = false;
    if (best >= kPinMinRssi) {
        ESP_LOGI(TAG, "Wi-Fi: the pinned access point %s is back (rssi %d): moving to it", pin, best);
        WiFi.disconnect();
    } else {
        ESP_LOGI(TAG, "Wi-Fi: the pinned access point %s is still not in range", pin);
    }
}

void WebSocketBridge::pageScanStep()
{
    if (!_page_scanning) {
        if (_pin_scanning || !_scan_wanted.exchange(false)) return;
        if (WiFi.scanNetworks(true) == WIFI_SCAN_FAILED) return;
        _page_scanning = true;
        _scan_busy     = true;
        return;
    }
    const int16_t n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) return;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _scan_count = 0;
        for (int16_t i = 0; i < n && _scan_count < kScanMax; ++i) {
            const String ssid = WiFi.SSID(i);
            if (ssid.isEmpty()) continue;
            bool dup = false;  // one entry per name, the strongest signal
            for (size_t k = 0; k < _scan_count && !dup; ++k) {
                if (ssid.equals(_scan[k].ssid)) {
                    dup = true;
                    _scan[k].rssi = std::max<int8_t>(_scan[k].rssi, static_cast<int8_t>(WiFi.RSSI(i)));
                }
            }
            if (dup) continue;
            std::snprintf(_scan[_scan_count].ssid, wifi::kSsidMax, "%s", ssid.c_str());
            _scan[_scan_count].rssi = static_cast<int8_t>(WiFi.RSSI(i));
            ++_scan_count;
        }
    }
    WiFi.scanDelete();
    _page_scanning = false;
    _scan_busy     = false;
}

void WebSocketBridge::taskLoop()
{
    WiFi.setHostname(_cfg.hostname);  // before the STA interface is brought up
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);  // modem sleep adds tens of ms of latency
    // Joining is ours (joinStep): the driver's own reconnect would fight it, and
    // could only ever reconnect to the one network it last knew.
    WiFi.setAutoReconnect(false);
    // Join the strongest access point of the network (2026-12-07): the default (fast scan) takes the first
    // that answers, and in a mesh with several on one channel that was at times the far one (-76 dBm against
    // -43); the head then stayed there, with gaps of seconds.
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    // Why the Wi-Fi went (the driver's reason: beacon timeout, the access point sent us off, ...).
    WiFi.onEvent(
        [](arduino_event_id_t, arduino_event_info_t info) {
            const auto reason = static_cast<wifi_err_reason_t>(info.wifi_sta_disconnected.reason);
            ESP_LOGW(TAG, "Wi-Fi: left the access point: reason %d (%s), rssi %d", static_cast<int>(reason),
                     WiFi.disconnectReasonName(reason), static_cast<int>(info.wifi_sta_disconnected.rssi));
        },
        ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    ESP_LOGI(TAG, "Wi-Fi as %s", _cfg.hostname);

    bool wifi_prev          = false;
    uint32_t status_refresh = 0;
    uint32_t rssi_mark      = millis();
    int rssi_min = 0, rssi_max = -128;  // this minute's signal (min > max: none yet)
    uint32_t backoff_mark   = millis();
    uint32_t link_mark      = millis();  // the Pi link was last up (or the task started)
    uint32_t rejoin_mark    = millis();  // the last self-repair rejoin
    uint32_t ota_mark       = 0;

    // The task watchdog (30 s, set up by the app): a network task stuck in a call becomes a panic
    // with a crash dump and a restart. ArduinoOTA's transfer blocks here: onProgress feeds it.
    if (esp_task_wdt_add(nullptr) != ESP_OK) ESP_LOGE(TAG, "task watchdog: net task not added");

    for (;;) {
        esp_task_wdt_reset();
        const uint32_t now = millis();
        const bool wifi    = WiFi.status() == WL_CONNECTED;

        if (_ws_connected.load() || _status.ota_active) {
            link_mark   = now;
            rejoin_mark = now;
        } else if (wifi && now - rejoin_mark >= kRejoinAfterMs) {
            rejoin_mark = now;
            {
                std::lock_guard<std::mutex> lock(_mutex);
                ++_status.rejoins;
            }
            ESP_LOGW(TAG, "no Pi link for %lu min with Wi-Fi up: joining the network afresh",
                     static_cast<unsigned long>((now - link_mark) / 60000));
            WiFi.disconnect();  // the loop sees Wi-Fi down and runs joinStep (scan, join, DHCP)
        }
        if (now - link_mark >= kRestartAfterMs) {
            ESP_LOGE(TAG, "no Pi link for %lu min: restarting", static_cast<unsigned long>((now - link_mark) / 60000));
            delay(200);
            esp_restart();
        }

        if (wifi != wifi_prev) {
            wifi_prev = wifi;
            std::lock_guard<std::mutex> lock(_mutex);
            _status.wifi_connected = wifi;
            if (wifi) {
                _join = Join::Joined;
                WiFi.localIP().toString().toCharArray(_status.ip, sizeof(_status.ip));
                WiFi.BSSIDstr().toCharArray(_status.bssid, sizeof(_status.bssid));
                _pin_check_at = now;  // just scanned while joining
                _status.channel = static_cast<uint8_t>(WiFi.channel());
                ESP_LOGI(TAG, "Wi-Fi connected to '%s' (access point %s, channel %u), ip=%s rssi=%d", _status.ssid,
                         _status.bssid, static_cast<unsigned>(_status.channel), _status.ip, WiFi.RSSI());
            } else {
                std::strcpy(_status.ip, "0.0.0.0");
                ESP_LOGW(TAG, "Wi-Fi disconnected");
            }
        }

        if (wifi) {
            pageScanStep();
            pinStep(now);
            if (_creds_changed.exchange(false) && _ws_started) {
                s_ws.disconnect();  // plain -> TLS after pairing, or a new certificate
                _ws_started = false;
            }
            if (!_ws_started) {
                {
                    std::lock_guard<std::mutex> lock(_mutex);
                    std::memcpy(_active_ca, _pending_ca, kPemMax);
                    std::memcpy(_active_cert, _pending_cert, kPemMax);
                    std::memcpy(_active_key, _pending_key, kPemMax);
                }
                const bool tls = _active_ca[0] && _active_cert[0] && _active_key[0];
                s_ws.onEvent([this](WStype_t type, uint8_t* payload, size_t length) { onWsEvent(type, payload, length); });
                s_ws.setReconnectInterval(_reconnect_ms);
                s_ws.enableHeartbeat(_cfg.heartbeat_interval_ms, _cfg.heartbeat_timeout_ms, _cfg.heartbeat_failures);
                if (tls) {
                    s_ws.beginSslWithClientKey(_cfg.host, _cfg.port + 1, _cfg.path, _active_ca, _active_cert, _active_key);
                } else {
                    s_ws.begin(_cfg.host, _cfg.port, _cfg.path);
                }
                _secure.store(tls);
                _ws_started = true;
                ESP_LOGI(TAG, "WebSocket target %s://%s:%u%s", tls ? "wss" : "ws", _cfg.host,
                         static_cast<unsigned>(tls ? _cfg.port + 1 : _cfg.port), _cfg.path);
            }
            if (!_ota_started) {
                startOta();
            }
            // One call handles at most one incoming frame: go on while they keep coming.
            for (int i = 0; i < kMaxFramesPerRound; ++i) {
                const uint32_t events = _ws_events;
                s_ws.loop();
                if (_ws_events == events) break;
            }
            if (_ota_enabled && now - ota_mark >= kOtaPollMs) {
                ota_mark = now;
                ArduinoOTA.handle();
            }
            // Exponential reconnect backoff while the Pi is unreachable.
            if (!_ws_connected.load() && now - backoff_mark >= _reconnect_ms) {
                backoff_mark  = now;
                _reconnect_ms = std::min(_cfg.reconnect_max_ms, _reconnect_ms * 2);
                s_ws.setReconnectInterval(_reconnect_ms);
            }
        } else {
            joinStep(now);
        }

        drainTx();

        if (now - status_refresh >= kStatusRefreshMs) {
            status_refresh = now;
            const int rssi = wifi ? WiFi.RSSI() : 0;
            {
                std::lock_guard<std::mutex> lock(_mutex);
                _status.rssi                  = rssi;
                _status.reconnect_interval_ms = _reconnect_ms;
            }
            // The signal over each minute, into the log (the panel's Logs page shows it beside the drops).
            if (wifi && rssi != 0) {
                rssi_min = std::min(rssi_min, rssi);
                rssi_max = std::max(rssi_max, rssi);
            }
            if (now - rssi_mark >= 60000) {
                rssi_mark = now;
                if (rssi_min <= rssi_max) {
                    ESP_LOGI(TAG, "Wi-Fi: rssi %d..%d dBm over the last minute (access point %s, channel %u)",
                             rssi_min, rssi_max, _status.bssid, static_cast<unsigned>(_status.channel));
                }
                rssi_min = 0;
                rssi_max = -128;
            }
        }

        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kIdleWaitMs));
    }
}

void WebSocketBridge::setCredentials(const char* ca_pem, const char* cert_pem, const char* key_pem)
{
    {
        std::lock_guard<std::mutex> lock(_mutex);
        std::snprintf(_pending_ca, kPemMax, "%s", ca_pem ? ca_pem : "");
        std::snprintf(_pending_cert, kPemMax, "%s", cert_pem ? cert_pem : "");
        std::snprintf(_pending_key, kPemMax, "%s", key_pem ? key_pem : "");
    }
    _creds_changed.store(true);
}

void WebSocketBridge::onWsEvent(int type, uint8_t* payload, size_t length)
{
    ++_ws_events;
    if (type != WStype_DISCONNECTED && type != WStype_ERROR) _last_rx_ms.store(millis());
    switch (static_cast<WStype_t>(type)) {
        case WStype_CONNECTED: {
            flushTx();  // never deliver messages queued for a previous session
            _reconnect_ms = _cfg.reconnect_min_ms;
            s_ws.setReconnectInterval(_reconnect_ms);
            {
                std::lock_guard<std::mutex> lock(_mutex);
                ++_status.ws_connects;
            }
            _send_fails.store(0);
            _ws_connected = true;
            _evt_connected = true;
            ESP_LOGI(TAG, "WebSocket connected to %s", payload ? reinterpret_cast<const char*>(payload) : "");
            break;
        }
        case WStype_DISCONNECTED:
            if (_ws_connected.exchange(false)) {
                _evt_disconnected = true;
                WsDrop d;
                d.at_ms         = millis();
                d.rx_age_ms     = d.at_ms - _last_rx_ms.load();
                d.free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
                d.largest       = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
                d.send_fails    = _send_fails.load();
                {
                    std::lock_guard<std::mutex> lock(_mutex);
                    for (int i = BridgeStatus::kDrops - 1; i > 0; --i) _status.drops[i] = _status.drops[i - 1];
                    _status.drops[0] = d;
                    ++_status.drop_count;
                }
                ESP_LOGW(TAG, "WebSocket disconnected (heard from the Pi %u ms before, internal %u free, %u send fails)",
                         static_cast<unsigned>(d.rx_age_ms), static_cast<unsigned>(d.free_internal),
                         static_cast<unsigned>(d.send_fails));
            }
            break;
        case WStype_TEXT:
            if (length == 0 || length >= _cfg.max_message_bytes ||
                xRingbufferSend(_rx, payload, length, 0) != pdTRUE) {
                _rx_dropped.fetch_add(1);
            }
            break;
        case WStype_ERROR:
            ESP_LOGW(TAG, "WebSocket error");
            break;
        default:
            break;  // binary / fragments / ping / pong are not used by protocol v1
    }
}

void WebSocketBridge::startOta()
{
    _ota_started = true;  // attempted once, whether or not OTA is enabled
    if (_cfg.netbios_name && _cfg.netbios_name[0]) {
        static NetbiosName nb;
        nb.begin(_cfg.netbios_name);  // the name Windows, macOS and the router show
        ESP_LOGI(TAG, "NetBIOS name: %s", _cfg.netbios_name);
    }
    if (!_ota_enabled) {
        ESP_LOGW(TAG, "OTA disabled (empty OTA_PASSWORD)");
        return;
    }
    ArduinoOTA.setHostname(_cfg.hostname);
    ArduinoOTA.setPort(_cfg.ota_port);
    ArduinoOTA.setPassword(_cfg.ota_password);
    ArduinoOTA.onStart([this]() {
        // Main loop sees ota_active and pauses radar + suspends servo writes.
        {
            std::lock_guard<std::mutex> lock(_mutex);
            _status.ota_active   = true;
            _status.ota_progress = 0;
        }
        s_ws.disconnect();
        ESP_LOGW(TAG, "OTA start");
    });
    ArduinoOTA.onProgress([this](unsigned int done, unsigned int total) {
        esp_task_wdt_reset();  // the transfer runs inside ArduinoOTA.handle(), in this task
        std::lock_guard<std::mutex> lock(_mutex);
        _status.ota_progress = total ? static_cast<uint8_t>(done * 100 / total) : 0;
    });
    ArduinoOTA.onEnd([this]() {
        std::lock_guard<std::mutex> lock(_mutex);
        _status.ota_progress = 100;
        ESP_LOGW(TAG, "OTA complete, rebooting");
    });
    ArduinoOTA.onError([this](ota_error_t err) {
        std::lock_guard<std::mutex> lock(_mutex);
        _status.ota_active = false;
        ESP_LOGE(TAG, "OTA error %d", static_cast<int>(err));
    });
    ArduinoOTA.begin();
    ESP_LOGI(TAG, "OTA ready: %s.local:%u", _cfg.hostname, _cfg.ota_port);
}

void WebSocketBridge::drainTx()
{
    while (_ws_connected.load()) {
        size_t size = 0;
        void* item  = xRingbufferReceive(_tx, &size, 0);
        if (item == nullptr) {
            return;
        }
        if (!s_ws.sendTXT(static_cast<uint8_t*>(item), size)) _send_fails.fetch_add(1);
        vRingbufferReturnItem(_tx, item);
    }
}

void WebSocketBridge::flushTx()
{
    size_t size = 0;
    void* item  = nullptr;
    while ((item = xRingbufferReceive(_tx, &size, 0)) != nullptr) {
        vRingbufferReturnItem(_tx, item);
    }
}
