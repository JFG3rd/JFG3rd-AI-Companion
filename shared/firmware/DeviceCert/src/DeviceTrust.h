// DeviceTrust: a device's key, the robot CA it pinned and its certificate, and pairing (M1.4,
// 2026-12-05). Shared by the head and the body; each gives it its own NVS storage.
//
// The key is made once (NVS "devkey"); the private key never leaves the device. Unpaired, the device
// connects to the Pi's plain port with a signing request in hello; the Pi answers "pairing" with its
// CA: the device pins nothing yet, shows the pairing code, and waits. The certificate that comes after
// Accept must fit the key and that CA; then both are saved (NVS "pica", "devcert") and the links
// switch to TLS. "Forget the Pi" (the device's page) erases them.
#pragma once

#include <cstddef>
#include <cstdint>



#include "DeviceCert.h"

struct PiCreds {
    uint8_t ca[devcert::kCertMax];
    size_t ca_len = 0;
    uint8_t cert[devcert::kCertMax];
    size_t cert_len = 0;
    uint8_t key[devcert::kKeyMax];
    size_t key_len = 0;

    bool usable() const { return ca_len && cert_len && key_len; }
};

// A PiCreds in PSRAM (~2.2 KB; internal RAM is scarce on the body: LVGL and the audio slow down when it
// runs low). Zeroed; never freed (one per link, for the device's lifetime).
PiCreds* newPiCreds();

// The name the Pi's certificate carries for the devices (pi-companion/src/companion/web/certs.py).
constexpr const char* kPiCertName = "pi-companion.local";

// Where a device keeps small values: exact-size blobs by name (len 0 / buf nullptr forgets one).
struct BlobStore {
    bool (*load)(const char* name, void* buf, size_t len);
    bool (*save)(const char* name, const void* buf, size_t len);
};

class DeviceTrust {
public:
    // At start (after NVS): the key (made if none), the request, the saved CA and certificate.
    void begin(const char* device_id, const BlobStore& store);

    bool paired() const { return _creds->usable(); }
    const PiCreds& creds() const { return *_creds; }
    const char* csr() const { return _csr && _csr[0] ? _csr : nullptr; }

    // The HTTPS page's certificate: the robot's when paired, else a self-signed one.
    const uint8_t* serverCert(size_t& len) const;
    const uint8_t* key(size_t& len) const;

    // hello_ack "pairing" with the CA: keeps it and works out the code. False if unusable.
    bool startPairing(const uint8_t* ca, size_t ca_len);
    bool pairing() const { return _pending_len != 0; }
    const char* code() const { return _code; }

    // A certificate from the Pi (after Accept, or renewed): must fit the key and the CA (the pending
    // one while pairing, else the pinned one). Saved; true if taken.
    bool takeCert(const uint8_t* der, size_t len);

    void forget();  // the CA and the certificate (the key stays)

    // The pinned CA's fingerprint ("AB:CD:..."), for the menu; false when not paired.
    bool caFingerprint(char* out, size_t cap) const;

private:
    void save();

    BlobStore _store{};
    // In PSRAM (newPiCreds, begin()): internal RAM is scarce.
    PiCreds* _creds = newPiCreds();
    char* _csr      = nullptr;  // kCsrB64
    uint8_t* _self  = nullptr;  // kCertMax
    size_t _self_len = 0;
    uint8_t* _pending = nullptr;  // kCertMax
    size_t _pending_len = 0;
    char _code[8] = "";
};
