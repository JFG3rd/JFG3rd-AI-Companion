// DeviceCert: the device's own key and certificate for the robot's TLS (M1.4, 2026-12-05).
//
// Each device (head, body) makes an EC P-256 key once and keeps it in NVS; the private key never
// leaves it. To pair, it sends the Pi a signing request (in `hello`); the Pi answers with the robot
// CA, and both show the pairing code; after Accept on the panel the device gets its certificate.
// Until then its HTTPS page uses a self-signed certificate (a browser warning, still encrypted).
//
// mbedtls on the ESP32s only; nothing here builds for the host tests.
#pragma once

#include <cstddef>
#include <cstdint>

namespace devcert {

constexpr size_t kKeyMax  = 160;   // EC P-256 private key, DER (~121 bytes)
constexpr size_t kCertMax = 1024;  // a certificate, DER (the robot's: ~450-550 bytes)
constexpr size_t kCsrB64  = 600;   // a signing request, base64 DER (~330 characters)

// A new EC P-256 private key (DER). False on failure.
bool makeKey(uint8_t* der, size_t cap, size_t& len);

// True if der holds a usable EC P-256 private key.
bool keyUsable(const uint8_t* der, size_t len);

// A certificate signing request for the key (CN = common_name), base64 DER with a NUL.
bool csrBase64(const uint8_t* key, size_t key_len, const char* common_name, char* out, size_t cap);

// The six-digit pairing code ("482 913"): SHA-256("jfg-pair" + the key's public part
// (SubjectPublicKeyInfo DER) + the CA's DER), the first 4 bytes big-endian, mod 1 000 000.
bool pairingCode(const uint8_t* key, size_t key_len, const uint8_t* ca, size_t ca_len, char out[8]);

// The certificate is for this key and signed by this CA (its dates are not checked: the device's
// clock may not be set yet).
bool certFits(const uint8_t* cert, size_t cert_len, const uint8_t* key, size_t key_len, const uint8_t* ca,
              size_t ca_len);

// A self-signed certificate for the key (CN = common_name, 10 years), for the HTTPS page before pairing.
bool selfSigned(const uint8_t* key, size_t key_len, const char* common_name, uint8_t* der, size_t cap,
                size_t& len);

// DER -> PEM ("CERTIFICATE"; the key from makeKey() is "EC PRIVATE KEY"), NUL-terminated.
constexpr size_t kPemMax = 1500;
bool toPem(const uint8_t* der, size_t len, const char* label, char* out, size_t cap);

// SHA-256 of a certificate as "AB:CD:..." (95 characters + NUL), as the Mac and the iPhone show it.
bool fingerprint(const uint8_t* der, size_t len, char* out, size_t cap);

}  // namespace devcert
