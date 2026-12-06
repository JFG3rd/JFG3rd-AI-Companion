#include "PiLink.h"

#include "net_mgr.h"

#include <cstdio>
#include <cstring>

#include "Config.h"
#include "Protocol.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"

static const char* TAG = "pi_link";

namespace {

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

constexpr uint8_t kOpContinuation = 0x0;
constexpr uint8_t kOpText         = 0x1;

}  // namespace

bool PiLink::begin()
{
    _tx = xRingbufferCreate(config::PI_TX_RING_BYTES, RINGBUF_TYPE_NOSPLIT);
    _rx = xRingbufferCreate(config::PI_RX_RING_BYTES, RINGBUF_TYPE_NOSPLIT);
    if (!_tx || !_rx) {
        ESP_LOGE(TAG, "ring buffer allocation failed");
        return false;
    }
    _backoff_ms.store(config::PI_RECONNECT_MIN_MS);
    return xTaskCreatePinnedToCore(taskEntry, "pi_link", config::LINK_TASK_STACK, this,
                                   config::LINK_TASK_PRIORITY, &_task, config::LINK_TASK_CORE) == pdPASS;
}

void PiLink::setTarget(const char* host, uint16_t port)
{
    std::lock_guard<std::mutex> lock(_mutex);
    if (std::strncmp(host, _target_host, sizeof(_target_host)) == 0 && port == _target_port) {
        return;
    }
    std::snprintf(_target_host, sizeof(_target_host), "%s", host);
    _target_port    = port;
    _target_changed = true;
}

void PiLink::setCredentials(const PiCreds& creds)
{
    std::lock_guard<std::mutex> lock(_mutex);
    *_creds         = creds;
    _target_changed = true;  // reconnect: plain -> TLS after pairing, or a new certificate
}

bool PiLink::send(const char* data, size_t len)
{
    if (!_connected.load() || len == 0 || len >= proto::kMaxMessage ||
        xRingbufferSend(_tx, data, len, 0) != pdTRUE) {
        _tx_dropped.fetch_add(1);
        return false;
    }
    return true;
}

bool PiLink::receive(char* out, size_t cap, size_t& len)
{
    size_t item_len = 0;
    void* item      = xRingbufferReceive(_rx, &item_len, 0);
    if (!item) {
        return false;
    }
    len = item_len < cap - 1 ? item_len : cap - 1;
    std::memcpy(out, item, len);
    out[len] = '\0';
    vRingbufferReturnItem(_rx, item);
    return true;
}

PiLinkStatus PiLink::status() const
{
    std::lock_guard<std::mutex> lock(_mutex);
    PiLinkStatus s = _status;
    s.connected    = _connected.load();
    s.tx_dropped   = _tx_dropped.load();
    s.rx_dropped   = _rx_dropped.load();
    return s;
}

void PiLink::taskEntry(void* arg)
{
    static_cast<PiLink*>(arg)->taskLoop();
}

void PiLink::taskLoop()
{
    for (;;) {
        const uint32_t now = nowMs();

        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(_mutex);
            changed         = _target_changed;
            _target_changed = false;
        }
        if (_client && (changed || !_net_up.load())) {
            ESP_LOGI(TAG, "%s: closing the connection", changed ? "Pi address changed" : "Wi-Fi down");
            teardown(now, false);
            _backoff_ms.store(config::PI_RECONNECT_MIN_MS);
            _next_try_ms = now;
        }
        if (_client && _dropped.exchange(false)) {
            teardown(now, true);
        }
        if (_client && !_connected.load() && now - _attempt_ms > config::PI_CONNECT_TIMEOUT_MS) {
            ESP_LOGW(TAG, "no connection to %s after %lu ms", _uri,
                     static_cast<unsigned long>(config::PI_CONNECT_TIMEOUT_MS));
            teardown(now, true);
        }
        if (!_client && _net_up.load() && static_cast<int32_t>(now - _next_try_ms) >= 0) {
            connect(now);
        }

        drainTx();
        if (now - _rssi_ms >= 5000) {
            _rssi_ms = now;
            wifi_ap_record_t ap = {};
            // Not on Ethernet: the Wi-Fi stands by, and asking the C6 logs an RPC error every time.
            _rssi.store(_net_up.load() && !net_mgr_on_ethernet() && esp_wifi_sta_get_ap_info(&ap) == ESP_OK
                            ? ap.rssi
                            : 0);
        }
        vTaskDelay(pdMS_TO_TICKS(_connected.load() ? 5 : 50));
    }
}

void PiLink::connect(uint32_t now_ms)
{
    char host[64];
    uint16_t port;
    {
        std::lock_guard<std::mutex> lock(_mutex);
        std::snprintf(host, sizeof(host), "%s", _target_host);
        port = _target_port;
        *_conn_creds = *_creds;
        std::snprintf(_status.host, sizeof(_status.host), "%s", host);
        _status.port = port;
    }
    if (host[0] == '\0') {
        _next_try_ms = now_ms + 1000;  // nothing to connect to until the console sets a host
        return;
    }
    const bool tls = _conn_creds->usable();
    _secure.store(tls);
    std::snprintf(_uri, sizeof(_uri), "%s://%s:%u%s", tls ? "wss" : "ws", host,
                  static_cast<unsigned>(tls ? port + 1 : port), config::PI_PATH);

    esp_websocket_client_config_t cfg = {};
    cfg.uri                     = _uri;
    cfg.disable_auto_reconnect  = true;  // PiLink owns the retry policy
    cfg.network_timeout_ms      = static_cast<int>(config::PI_CONNECT_TIMEOUT_MS);
    cfg.ping_interval_sec       = config::WS_PING_INTERVAL_S;
    cfg.pingpong_timeout_sec    = config::WS_PONG_TIMEOUT_S;
    cfg.disable_pingpong_discon = false;
    cfg.buffer_size             = static_cast<int>(proto::kMaxMessage);
    cfg.task_stack              = tls ? 8192 : 6144;
    if (tls) {  // the Pi's certificate from the pinned CA, ours as the client certificate
        cfg.cert_pem         = reinterpret_cast<const char*>(_conn_creds->ca);
        cfg.cert_len         = _conn_creds->ca_len;
        cfg.client_cert      = reinterpret_cast<const char*>(_conn_creds->cert);
        cfg.client_cert_len  = _conn_creds->cert_len;
        cfg.client_key       = reinterpret_cast<const char*>(_conn_creds->key);
        cfg.client_key_len   = _conn_creds->key_len;
        cfg.cert_common_name = kPiCertName;
    }

    _client = esp_websocket_client_init(&cfg);
    if (!_client) {
        ESP_LOGE(TAG, "esp_websocket_client_init failed");
        _next_try_ms = now_ms + _backoff_ms.load();
        return;
    }
    esp_websocket_register_events(_client, WEBSOCKET_EVENT_ANY, onEvent, this);
    _dropped.store(false);
    _attempt_ms = now_ms;
    ESP_LOGI(TAG, "connecting to %s", _uri);
    if (esp_websocket_client_start(_client) != ESP_OK) {
        teardown(now_ms, true);
    }
}

void PiLink::teardown(uint32_t now_ms, bool failed)
{
    if (_client) {
        // Never called from the websocket task itself (stop would deadlock there).
        esp_websocket_client_destroy(_client);
        _client = nullptr;
    }
    if (_connected.exchange(false)) {
        _evt_disconnected.store(true);
    }
    // Messages queued for a connection that no longer exists are stale.
    size_t len;
    while (void* item = xRingbufferReceive(_tx, &len, 0)) {
        vRingbufferReturnItem(_tx, item);
        _tx_dropped.fetch_add(1);
    }
    const uint32_t backoff = _backoff_ms.load();
    if (failed) {
        _next_try_ms = now_ms + backoff;
        ESP_LOGI(TAG, "retrying in %lu ms", static_cast<unsigned long>(backoff));
        _backoff_ms.store(backoff * 2 > config::PI_RECONNECT_MAX_MS ? config::PI_RECONNECT_MAX_MS : backoff * 2);
    }
    std::lock_guard<std::mutex> lock(_mutex);
    _status.backoff_ms = _backoff_ms.load();
}

void PiLink::drainTx()
{
    size_t len = 0;
    while (void* item = xRingbufferReceive(_tx, &len, 0)) {
        if (!_client || !_connected.load() ||
            esp_websocket_client_send_text(_client, static_cast<const char*>(item), static_cast<int>(len),
                                           pdMS_TO_TICKS(1000)) < 0) {
            _tx_dropped.fetch_add(1);
        }
        vRingbufferReturnItem(_tx, item);
    }
}

// Runs in esp_websocket_client's own task.
void PiLink::onEvent(void* arg, esp_event_base_t, int32_t id, void* data)
{
    auto* self = static_cast<PiLink*>(arg);
    switch (id) {
        case WEBSOCKET_EVENT_CONNECTED: {
            ESP_LOGI(TAG, "connected to %s", self->_uri);
            self->_backoff_ms.store(config::PI_RECONNECT_MIN_MS);
            self->_frag_len  = 0;
            self->_frag_skip = false;
            {
                std::lock_guard<std::mutex> lock(self->_mutex);
                ++self->_status.connects;
                self->_status.backoff_ms = config::PI_RECONNECT_MIN_MS;
            }
            self->_connected.store(true);
            self->_evt_connected.store(true);
            break;
        }
        case WEBSOCKET_EVENT_DISCONNECTED:
        case WEBSOCKET_EVENT_CLOSED:
        case WEBSOCKET_EVENT_ERROR:
            if (self->_connected.load()) {
                ESP_LOGW(TAG, "connection lost (event %ld)", static_cast<long>(id));
            }
            self->_dropped.store(true);
            break;
        case WEBSOCKET_EVENT_DATA:
            self->handleData(static_cast<const esp_websocket_event_data_t*>(data));
            break;
        default:
            break;
    }
}

void PiLink::handleData(const esp_websocket_event_data_t* d)
{
    // Only text frames carry protocol messages; pings, pongs and close frames
    // are handled by the client.
    if (d->op_code != kOpText && d->op_code != kOpContinuation) {
        return;
    }
    if (d->payload_offset == 0) {
        _frag_len  = 0;
        _frag_skip = d->payload_len <= 0 || static_cast<size_t>(d->payload_len) >= proto::kMaxMessage;
        if (_frag_skip) {
            _rx_dropped.fetch_add(1);  // oversize: never truncated, always dropped
        }
    }
    if (_frag_skip || d->data_len <= 0) {
        return;
    }
    if (_frag_len + static_cast<size_t>(d->data_len) >= sizeof(_frag)) {
        _frag_skip = true;
        _rx_dropped.fetch_add(1);
        return;
    }
    std::memcpy(_frag + _frag_len, d->data_ptr, static_cast<size_t>(d->data_len));
    _frag_len += static_cast<size_t>(d->data_len);
    if (d->payload_offset + d->data_len < d->payload_len) {
        return;  // more of this frame to come
    }
    if (xRingbufferSend(_rx, _frag, _frag_len, 0) != pdTRUE) {
        _rx_dropped.fetch_add(1);
    }
    _frag_len = 0;
}
