#include "DeviceCert.h"

#if defined(ESP_PLATFORM)

#include <cstdio>
#include <cstring>

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ecp.h"
#include "mbedtls/entropy.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/x509_csr.h"

namespace devcert {
namespace {

// One random generator for the whole device, seeded from the hardware RNG (via mbedtls entropy).
struct Rng {
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    bool ready = false;
};

Rng& rng()
{
    static Rng r;
    if (!r.ready) {
        mbedtls_entropy_init(&r.entropy);
        mbedtls_ctr_drbg_init(&r.drbg);
        static const char kPers[] = "jfg3rd-devcert";
        r.ready = mbedtls_ctr_drbg_seed(&r.drbg, mbedtls_entropy_func, &r.entropy,
                                        reinterpret_cast<const unsigned char*>(kPers), sizeof(kPers)) == 0;
    }
    return r;
}

int random(void* ctx, unsigned char* out, size_t len)
{
    (void)ctx;
    Rng& r = rng();
    return r.ready ? mbedtls_ctr_drbg_random(&r.drbg, out, len) : -1;
}

// A parsed private key, freed on scope exit.
struct Key {
    mbedtls_pk_context pk;
    bool ok = false;
    Key(const uint8_t* der, size_t len)
    {
        mbedtls_pk_init(&pk);
        ok = mbedtls_pk_parse_key(&pk, der, len, nullptr, 0, random, nullptr) == 0 &&
             mbedtls_pk_get_type(&pk) == MBEDTLS_PK_ECKEY;
    }
    ~Key() { mbedtls_pk_free(&pk); }
};

struct Cert {
    mbedtls_x509_crt crt;
    bool ok = false;
    Cert(const uint8_t* der, size_t len)
    {
        mbedtls_x509_crt_init(&crt);
        ok = mbedtls_x509_crt_parse_der(&crt, der, len) == 0;
    }
    ~Cert() { mbedtls_x509_crt_free(&crt); }
};

// mbedtls writes DER at the END of the buffer: move it to the front.
bool front(uint8_t* buf, size_t cap, int n, size_t& len)
{
    if (n <= 0 || static_cast<size_t>(n) > cap) return false;
    std::memmove(buf, buf + cap - n, static_cast<size_t>(n));
    len = static_cast<size_t>(n);
    return true;
}

bool base64(const uint8_t* in, size_t n, char* out, size_t cap)
{
    static const char kA[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (cap < ((n + 2) / 3) * 4 + 1) return false;
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        const uint32_t v = static_cast<uint32_t>(in[i]) << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) |
                           (i + 2 < n ? in[i + 2] : 0);
        out[o++] = kA[(v >> 18) & 63];
        out[o++] = kA[(v >> 12) & 63];
        out[o++] = i + 1 < n ? kA[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < n ? kA[v & 63] : '=';
    }
    out[o] = '\0';
    return true;
}

}  // namespace

bool makeKey(uint8_t* der, size_t cap, size_t& len)
{
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    bool ok = mbedtls_pk_setup(&pk, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) == 0 &&
              mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(pk), random, nullptr) == 0;
    if (ok) ok = front(der, cap, mbedtls_pk_write_key_der(&pk, der, cap), len);
    mbedtls_pk_free(&pk);
    return ok;
}

bool keyUsable(const uint8_t* der, size_t len)
{
    if (!der || len == 0) return false;
    Key key(der, len);
    return key.ok;
}

bool csrBase64(const uint8_t* key_der, size_t key_len, const char* common_name, char* out, size_t cap)
{
    Key key(key_der, key_len);
    if (!key.ok) return false;
    char subject[80];
    std::snprintf(subject, sizeof(subject), "CN=%s", common_name);
    mbedtls_x509write_csr csr;
    mbedtls_x509write_csr_init(&csr);
    mbedtls_x509write_csr_set_md_alg(&csr, MBEDTLS_MD_SHA256);
    mbedtls_x509write_csr_set_key(&csr, &key.pk);
    static uint8_t buf[512];
    size_t len = 0;
    bool ok = mbedtls_x509write_csr_set_subject_name(&csr, subject) == 0 &&
              front(buf, sizeof(buf), mbedtls_x509write_csr_der(&csr, buf, sizeof(buf), random, nullptr), len) &&
              base64(buf, len, out, cap);
    mbedtls_x509write_csr_free(&csr);
    return ok;
}

bool pairingCode(const uint8_t* key_der, size_t key_len, const uint8_t* ca, size_t ca_len, char out[8])
{
    Key key(key_der, key_len);
    if (!key.ok || !ca || !ca_len) return false;
    uint8_t spki[160];
    size_t n = 0;
    if (!front(spki, sizeof(spki), mbedtls_pk_write_pubkey_der(&key.pk, spki, sizeof(spki)), n)) return false;
    uint8_t digest[32];
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    mbedtls_sha256_update(&sha, reinterpret_cast<const unsigned char*>("jfg-pair"), 8);
    mbedtls_sha256_update(&sha, spki, n);
    mbedtls_sha256_update(&sha, ca, ca_len);
    mbedtls_sha256_finish(&sha, digest);
    mbedtls_sha256_free(&sha);
    const uint32_t v = (static_cast<uint32_t>(digest[0]) << 24 | static_cast<uint32_t>(digest[1]) << 16 |
                        static_cast<uint32_t>(digest[2]) << 8 | digest[3]) % 1000000u;
    std::snprintf(out, 8, "%03u %03u", static_cast<unsigned>(v / 1000), static_cast<unsigned>(v % 1000));
    return true;
}

bool certFits(const uint8_t* cert_der, size_t cert_len, const uint8_t* key_der, size_t key_len, const uint8_t* ca_der,
              size_t ca_len)
{
    Cert cert(cert_der, cert_len), ca(ca_der, ca_len);
    Key key(key_der, key_len);
    if (!cert.ok || !ca.ok || !key.ok) return false;
    uint32_t flags = 0;
    mbedtls_x509_crt_verify(&cert.crt, &ca.crt, nullptr, nullptr, &flags, nullptr, nullptr);
    flags &= ~static_cast<uint32_t>(MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE);
    if (flags != 0) return false;
    return mbedtls_pk_check_pair(&cert.crt.pk, &key.pk, random, nullptr) == 0;
}

bool selfSigned(const uint8_t* key_der, size_t key_len, const char* common_name, uint8_t* der, size_t cap,
                size_t& len)
{
    Key key(key_der, key_len);
    if (!key.ok) return false;
    char subject[80];
    std::snprintf(subject, sizeof(subject), "CN=%s,O=JFG3rd Robot (not paired yet)", common_name);
    mbedtls_x509write_cert crt;
    mbedtls_x509write_crt_init(&crt);
    mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&crt, &key.pk);
    mbedtls_x509write_crt_set_issuer_key(&crt, &key.pk);
    uint8_t serial[8];
    random(nullptr, serial, sizeof(serial));
    serial[0] &= 0x7F;
    bool ok = mbedtls_x509write_crt_set_serial_raw(&crt, serial, sizeof(serial)) == 0 &&
              mbedtls_x509write_crt_set_subject_name(&crt, subject) == 0 &&
              mbedtls_x509write_crt_set_issuer_name(&crt, subject) == 0 &&
              mbedtls_x509write_crt_set_validity(&crt, "20250101000000", "20350101000000") == 0 &&
              mbedtls_x509write_crt_set_basic_constraints(&crt, 0, -1) == 0 &&
              front(der, cap, mbedtls_x509write_crt_der(&crt, der, cap, random, nullptr), len);
    mbedtls_x509write_crt_free(&crt);
    return ok;
}

bool toPem(const uint8_t* der, size_t len, const char* label, char* out, size_t cap)
{
    static char b64[((kCertMax + 2) / 3) * 4 + 1];
    if (!der || !len || len > kCertMax || !base64(der, len, b64, sizeof(b64))) return false;
    int n = std::snprintf(out, cap, "-----BEGIN %s-----\n", label);
    if (n < 0 || static_cast<size_t>(n) >= cap) return false;
    size_t o = static_cast<size_t>(n);
    const size_t total = std::strlen(b64);
    for (size_t i = 0; i < total; i += 64) {
        const size_t line = total - i < 64 ? total - i : 64;
        if (o + line + 2 >= cap) return false;
        std::memcpy(out + o, b64 + i, line);
        o += line;
        out[o++] = '\n';
    }
    n = std::snprintf(out + o, cap - o, "-----END %s-----\n", label);
    return n > 0 && o + static_cast<size_t>(n) < cap;
}

bool fingerprint(const uint8_t* der, size_t len, char* out, size_t cap)
{
    if (cap < 96 || !der || !len) return false;
    uint8_t digest[32];
    mbedtls_sha256(der, len, digest, 0);
    for (int i = 0; i < 32; ++i) std::snprintf(out + 3 * i, cap - 3 * i, i < 31 ? "%02X:" : "%02X", digest[i]);
    return true;
}

}  // namespace devcert

#endif  // ESP_PLATFORM
