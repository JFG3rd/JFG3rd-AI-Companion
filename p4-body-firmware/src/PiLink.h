// PiLink: WebSocket client to the Pi, in its own FreeRTOS task.
//
// Same contract as the head's WebSocketBridge: the app task never blocks on
// the network. It talks to the link only through two ring buffers (text
// messages, <= proto::kMaxMessage bytes each) and a mutex-protected status.
//
// Connection policy: nothing happens until the app reports the Wi-Fi station
// up and a Pi host is set. Each attempt gets PI_CONNECT_TIMEOUT_MS; a failed
// attempt or a dropped connection backs off (doubling from
// PI_RECONNECT_MIN_MS to PI_RECONNECT_MAX_MS), and a successful connection
// resets the backoff. esp_websocket_client's own auto-reconnect is disabled so
// this is the only retry policy. WebSocket pings detect a silent Pi.
#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/ringbuf.h>
#include <freertos/task.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "DeviceTrust.h"
#include "esp_websocket_client.h"

struct PiLinkStatus {
    bool connected         = false;
    char host[64]          = "";
    uint16_t port          = 0;
    uint32_t connects      = 0;
    uint32_t tx_dropped    = 0;
    uint32_t rx_dropped    = 0;
    uint32_t backoff_ms    = 0;
};

class PiLink {
public:
    bool begin();

    // --- called from the app task; none of these block ---
    // Where the Pi is. A change drops the current connection and reconnects.
    void setTarget(const char* host, uint16_t port);
    // M1.4: with usable credentials the link is wss:// to port + 1 (the Pi's TLS port), the Pi's
    // certificate checked against the pinned CA; without, plain ws:// (pairing only). Reconnects.
    void setCredentials(const PiCreds& creds);
    bool secure() const { return _secure.load(); }
    // Whether the Wi-Fi station has an address. Down drops the connection.
    void setNetworkUp(bool up) { _net_up.store(up); }
    // Queue a text message. False (and a counted drop) when not connected or full.
    bool send(const char* data, size_t len);
    // Pop one received message into `out` (NUL-terminated). False when empty.
    bool receive(char* out, size_t cap, size_t& len);
    PiLinkStatus status() const;
    // Station RSSI in dBm (0 = unknown), refreshed by the link task: the query
    // is an RPC to the C6 and may block, so the app task never makes it.
    int32_t rssi() const { return _rssi.load(); }
    bool takeConnectedEvent() { return _evt_connected.exchange(false); }
    bool takeDisconnectedEvent() { return _evt_disconnected.exchange(false); }

private:
    static void taskEntry(void* arg);
    void taskLoop();
    void connect(uint32_t now_ms);
    void teardown(uint32_t now_ms, bool failed);
    void drainTx();
    static void onEvent(void* arg, esp_event_base_t base, int32_t id, void* data);
    void handleData(const esp_websocket_event_data_t* d);

    RingbufHandle_t _tx = nullptr;
    RingbufHandle_t _rx = nullptr;
    TaskHandle_t _task  = nullptr;
    esp_websocket_client_handle_t _client = nullptr;

    mutable std::mutex _mutex;  // guards _target_* and _status
    char _target_host[64] = "";
    PiCreds* _creds      = newPiCreds();  // PSRAM; guarded by _mutex; copied into _conn_creds at connect
    PiCreds* _conn_creds = newPiCreds();  // what the current client uses (it keeps pointers into it)
    std::atomic<bool> _secure{false};
    uint16_t _target_port = 0;
    bool _target_changed  = false;
    PiLinkStatus _status;

    std::atomic<bool> _net_up{false};
    std::atomic<bool> _connected{false};
    std::atomic<bool> _dropped{false};  // set by the websocket task on disconnect/error
    std::atomic<bool> _evt_connected{false};
    std::atomic<bool> _evt_disconnected{false};
    std::atomic<uint32_t> _tx_dropped{0};
    std::atomic<uint32_t> _rx_dropped{0};
    std::atomic<int32_t> _rssi{0};

    // Link-task state.
    char _uri[96]          = "";
    uint32_t _attempt_ms   = 0;
    uint32_t _next_try_ms  = 0;
    uint32_t _rssi_ms      = 0;
    std::atomic<uint32_t> _backoff_ms{0};  // reset by the websocket task on connect

    // Websocket-task state: reassembly of a fragmented text message.
    char _frag[1025]       = "";
    size_t _frag_len       = 0;
    bool _frag_skip        = false;
};
