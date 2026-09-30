#include "WebSocketBridge.h"

#include <ArduinoOTA.h>
#include <WebSocketsClient.h>
#include <WiFi.h>
#include <esp_log.h>

#include <algorithm>
#include <cstring>

static const char* TAG = "WSBridge";

// Single client instance; only the bridge task touches it.
static WebSocketsClient s_ws;

namespace {
constexpr uint32_t kWifiRetryMs     = 15000;
constexpr uint32_t kStatusRefreshMs = 1000;
}  // namespace

bool WebSocketBridge::begin(const BridgeConfig& cfg)
{
    _cfg          = cfg;
    _reconnect_ms = cfg.reconnect_min_ms;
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

void WebSocketBridge::applyStaticIp()
{
    if (_cfg.static_ip == nullptr || _cfg.static_ip[0] == '\0') {
        ESP_LOGI(TAG, "Wi-Fi address: DHCP");
        return;
    }
    IPAddress ip, gateway, netmask, dns;
    const bool ok = ip.fromString(_cfg.static_ip) && gateway.fromString(_cfg.gateway) &&
                    netmask.fromString(_cfg.netmask);
    if (!ok) {
        ESP_LOGW(TAG, "Wi-Fi fixed address '%s' / gateway '%s' / netmask '%s' invalid: using DHCP",
                 _cfg.static_ip, _cfg.gateway ? _cfg.gateway : "", _cfg.netmask ? _cfg.netmask : "");
        return;
    }
    if (_cfg.dns == nullptr || !dns.fromString(_cfg.dns)) dns = gateway;
    if (!WiFi.config(ip, gateway, netmask, dns)) {
        ESP_LOGW(TAG, "Wi-Fi fixed address %s refused: using DHCP", _cfg.static_ip);
        return;
    }
    ESP_LOGI(TAG, "Wi-Fi fixed address %s (gateway %s, dns %s)", _cfg.static_ip, _cfg.gateway,
             dns.toString().c_str());
}

void WebSocketBridge::taskLoop()
{
    WiFi.setHostname(_cfg.hostname);  // before the STA interface is brought up
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);  // modem sleep adds tens of ms of latency
    WiFi.setAutoReconnect(true);
    applyStaticIp();
    WiFi.begin(_cfg.wifi_ssid, _cfg.wifi_password);
    ESP_LOGI(TAG, "Wi-Fi connecting to '%s' as %s", _cfg.wifi_ssid, _cfg.hostname);

    bool wifi_prev          = false;
    uint32_t wifi_attempt   = millis();
    uint32_t status_refresh = 0;
    uint32_t backoff_mark   = millis();

    for (;;) {
        const uint32_t now = millis();
        const bool wifi    = WiFi.status() == WL_CONNECTED;

        if (wifi != wifi_prev) {
            wifi_prev = wifi;
            std::lock_guard<std::mutex> lock(_mutex);
            _status.wifi_connected = wifi;
            if (wifi) {
                WiFi.localIP().toString().toCharArray(_status.ip, sizeof(_status.ip));
                ESP_LOGI(TAG, "Wi-Fi connected, ip=%s rssi=%d", _status.ip, WiFi.RSSI());
            } else {
                std::strcpy(_status.ip, "0.0.0.0");
                ESP_LOGW(TAG, "Wi-Fi disconnected");
                wifi_attempt = now;
            }
        }

        if (wifi) {
            if (!_ws_started) {
                s_ws.onEvent([this](WStype_t type, uint8_t* payload, size_t length) { onWsEvent(type, payload, length); });
                s_ws.setReconnectInterval(_reconnect_ms);
                s_ws.enableHeartbeat(_cfg.heartbeat_interval_ms, _cfg.heartbeat_timeout_ms, _cfg.heartbeat_failures);
                s_ws.begin(_cfg.host, _cfg.port, _cfg.path);
                _ws_started = true;
                ESP_LOGI(TAG, "WebSocket target ws://%s:%u%s", _cfg.host, _cfg.port, _cfg.path);
            }
            if (!_ota_started) {
                startOta();
            }
            s_ws.loop();
            if (_ota_enabled) {
                ArduinoOTA.handle();
            }
            // Exponential reconnect backoff while the Pi is unreachable.
            if (!_ws_connected.load() && now - backoff_mark >= _reconnect_ms) {
                backoff_mark  = now;
                _reconnect_ms = std::min(_cfg.reconnect_max_ms, _reconnect_ms * 2);
                s_ws.setReconnectInterval(_reconnect_ms);
            }
        } else if (now - wifi_attempt >= kWifiRetryMs) {
            wifi_attempt = now;
            ESP_LOGI(TAG, "Wi-Fi retry");
            WiFi.reconnect();
        }

        drainTx();

        if (now - status_refresh >= kStatusRefreshMs) {
            status_refresh = now;
            std::lock_guard<std::mutex> lock(_mutex);
            _status.rssi                  = wifi ? WiFi.RSSI() : 0;
            _status.reconnect_interval_ms = _reconnect_ms;
        }

        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

void WebSocketBridge::onWsEvent(int type, uint8_t* payload, size_t length)
{
    switch (static_cast<WStype_t>(type)) {
        case WStype_CONNECTED: {
            flushTx();  // never deliver messages queued for a previous session
            _reconnect_ms = _cfg.reconnect_min_ms;
            s_ws.setReconnectInterval(_reconnect_ms);
            {
                std::lock_guard<std::mutex> lock(_mutex);
                ++_status.ws_connects;
            }
            _ws_connected = true;
            _evt_connected = true;
            ESP_LOGI(TAG, "WebSocket connected to %s", payload ? reinterpret_cast<const char*>(payload) : "");
            break;
        }
        case WStype_DISCONNECTED:
            if (_ws_connected.exchange(false)) {
                _evt_disconnected = true;
                ESP_LOGW(TAG, "WebSocket disconnected");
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
        s_ws.sendTXT(static_cast<uint8_t*>(item), size);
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
