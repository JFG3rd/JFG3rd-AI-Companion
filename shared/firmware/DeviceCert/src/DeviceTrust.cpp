#include "DeviceTrust.h"

#if defined(ESP_PLATFORM)

#include <cstdlib>
#include <cstring>
#include <new>

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char* TAG = "trust";

namespace {

// NVS blobs: fixed sizes (settings_mgr_load_blob wants the exact length).
struct KeyBlob {
    uint16_t len;
    uint8_t d[devcert::kKeyMax];
};
struct CertBlob {
    uint16_t len;
    uint8_t d[devcert::kCertMax];
};

void* psram(size_t n)
{
    void* p = heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : calloc(1, n);
}

}  // namespace

PiCreds* newPiCreds() { return new (psram(sizeof(PiCreds))) PiCreds(); }

void DeviceTrust::begin(const char* device_id, const BlobStore& store)
{
    _store   = store;
    _csr     = static_cast<char*>(psram(devcert::kCsrB64));
    _self    = static_cast<uint8_t*>(psram(devcert::kCertMax));
    _pending = static_cast<uint8_t*>(psram(devcert::kCertMax));
    auto load = [this](const char* name, CertBlob& b) {
        return _store.load(name, &b, sizeof(b)) && b.len <= sizeof(b.d);
    };
    KeyBlob& kb = *static_cast<KeyBlob*>(psram(sizeof(KeyBlob)));  // freed below
    if (_store.load("devkey", &kb, sizeof(kb)) && kb.len <= sizeof(kb.d) && devcert::keyUsable(kb.d, kb.len)) {
        std::memcpy(_creds->key, kb.d, kb.len);
        _creds->key_len = kb.len;
    } else {
        size_t len = 0;
        if (devcert::makeKey(_creds->key, devcert::kKeyMax, len)) {
            _creds->key_len = len;
            kb.len         = static_cast<uint16_t>(len);
            std::memcpy(kb.d, _creds->key, len);
            _store.save("devkey", &kb, sizeof(kb));
            ESP_LOGW(TAG, "made this device's key (kept in NVS, never sent)");
        } else {
            ESP_LOGE(TAG, "could not make a key: no TLS, no pairing");
            free(&kb);
            return;
        }
    }
    std::memset(&kb, 0, sizeof(kb));
    free(&kb);
    if (!devcert::csrBase64(_creds->key, _creds->key_len, device_id, _csr, devcert::kCsrB64)) {
        ESP_LOGE(TAG, "could not make the signing request");
        _csr[0] = '\0';
    }
    if (!devcert::selfSigned(_creds->key, _creds->key_len, device_id, _self, devcert::kCertMax, _self_len)) _self_len = 0;

    CertBlob& ca = *static_cast<CertBlob*>(psram(sizeof(CertBlob)));
    CertBlob& cert = *static_cast<CertBlob*>(psram(sizeof(CertBlob)));
    if (load("pica", ca) && load("devcert", cert) &&
        devcert::certFits(cert.d, cert.len, _creds->key, _creds->key_len, ca.d, ca.len)) {
        std::memcpy(_creds->ca, ca.d, ca.len);
        _creds->ca_len = ca.len;
        std::memcpy(_creds->cert, cert.d, cert.len);
        _creds->cert_len = cert.len;
        ESP_LOGI(TAG, "paired with the Pi (TLS link, the robot's certificate)");
    } else {
        ESP_LOGW(TAG, "not paired yet: asking the Pi on its plain port");
    }
    free(&ca);
    free(&cert);
}

const uint8_t* DeviceTrust::serverCert(size_t& len) const
{
    if (paired()) {
        len = _creds->cert_len;
        return _creds->cert;
    }
    len = _self_len;
    return _self_len ? _self : nullptr;
}

const uint8_t* DeviceTrust::key(size_t& len) const
{
    len = _creds->key_len;
    return _creds->key_len ? _creds->key : nullptr;
}

bool DeviceTrust::startPairing(const uint8_t* ca, size_t ca_len)
{
    if (!ca_len || ca_len > devcert::kCertMax ||
        !devcert::pairingCode(_creds->key, _creds->key_len, ca, ca_len, _code)) {
        _pending_len = 0;
        _code[0]     = '\0';
        return false;
    }
    std::memcpy(_pending, ca, ca_len);
    _pending_len = ca_len;
    ESP_LOGW(TAG, "pairing: code %s; accept it on Companion Control", _code);
    return true;
}

bool DeviceTrust::takeCert(const uint8_t* der, size_t len)
{
    const uint8_t* ca = _pending_len ? _pending : _creds->ca;
    const size_t ca_len = _pending_len ? _pending_len : _creds->ca_len;
    if (!ca_len || len > devcert::kCertMax ||
        !devcert::certFits(der, len, _creds->key, _creds->key_len, ca, ca_len)) {
        ESP_LOGW(TAG, "refused a certificate that does not fit this device's key and the CA");
        return false;
    }
    if (ca != _creds->ca) {
        std::memcpy(_creds->ca, ca, ca_len);
        _creds->ca_len = ca_len;
    }
    std::memcpy(_creds->cert, der, len);
    _creds->cert_len = len;
    _pending_len    = 0;
    _code[0]        = '\0';
    save();
    ESP_LOGW(TAG, "certificate from the Pi saved: the links switch to TLS");
    return true;
}

void DeviceTrust::forget()
{
    _creds->ca_len = _creds->cert_len = 0;
    _pending_len                     = 0;
    _code[0]                         = '\0';
    _store.save("pica", nullptr, 0);
    _store.save("devcert", nullptr, 0);
    ESP_LOGW(TAG, "forgot the Pi: pairing again");
}

void DeviceTrust::save()
{
    CertBlob& b = *static_cast<CertBlob*>(psram(sizeof(CertBlob)));
    b.len = static_cast<uint16_t>(_creds->ca_len);
    std::memcpy(b.d, _creds->ca, _creds->ca_len);
    _store.save("pica", &b, sizeof(b));
    b.len = static_cast<uint16_t>(_creds->cert_len);
    std::memcpy(b.d, _creds->cert, _creds->cert_len);
    _store.save("devcert", &b, sizeof(b));
    free(&b);
}

bool DeviceTrust::caFingerprint(char* out, size_t cap) const
{
    return paired() && devcert::fingerprint(_creds->ca, _creds->ca_len, out, cap);
}

#endif  // ESP_PLATFORM
