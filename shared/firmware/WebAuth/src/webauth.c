/* WebAuth: see webauth.h. */
#include "webauth.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include "mbedtls/md.h"
#include "mbedtls/pkcs5.h"
#endif

/* ── hashing ─────────────────────────────────────────────────────── */

#if defined(ESP_PLATFORM)

void webauth_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t msg_len, uint8_t out[32])
{
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), key, key_len, msg, msg_len, out);
}

void webauth_pbkdf2_sha256(const uint8_t *pw, size_t pw_len, const uint8_t *salt, size_t salt_len, uint32_t rounds,
                           uint8_t out[32])
{
    mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, pw, pw_len, salt, salt_len, rounds, 32, out);
}

#else /* host tests: a small portable SHA-256 (FIPS 180-4) */

typedef struct {
    uint32_t h[8];
    uint8_t buf[64];
    size_t used;
    uint64_t bits;
} sha256_t;

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha_block(sha256_t *s, const uint8_t *p)
{
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha_init(sha256_t *s)
{
    static const uint32_t H0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, H0, sizeof(H0));
    s->used = 0;
    s->bits = 0;
}

static void sha_update(sha256_t *s, const uint8_t *p, size_t n)
{
    s->bits += (uint64_t)n * 8;
    while (n) {
        size_t take = 64 - s->used < n ? 64 - s->used : n;
        memcpy(s->buf + s->used, p, take);
        s->used += take;
        p += take;
        n -= take;
        if (s->used == 64) {
            sha_block(s, s->buf);
            s->used = 0;
        }
    }
}

static void sha_final(sha256_t *s, uint8_t out[32])
{
    uint64_t bits = s->bits;
    uint8_t pad = 0x80, zero = 0, len[8];
    sha_update(s, &pad, 1);
    while (s->used != 56) sha_update(s, &zero, 1);
    for (int i = 0; i < 8; ++i) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha_update(s, len, 8);
    for (int i = 0; i < 8; ++i) {
        out[4 * i] = (uint8_t)(s->h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(s->h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(s->h[i] >> 8);
        out[4 * i + 3] = (uint8_t)s->h[i];
    }
}

void webauth_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t msg_len, uint8_t out[32])
{
    uint8_t k[64] = {0}, pad[64], inner[32];
    sha256_t s;
    if (key_len > 64) {
        sha_init(&s);
        sha_update(&s, key, key_len);
        sha_final(&s, k);
    } else {
        memcpy(k, key, key_len);
    }
    for (int i = 0; i < 64; ++i) pad[i] = k[i] ^ 0x36;
    sha_init(&s);
    sha_update(&s, pad, 64);
    sha_update(&s, msg, msg_len);
    sha_final(&s, inner);
    for (int i = 0; i < 64; ++i) pad[i] = k[i] ^ 0x5c;
    sha_init(&s);
    sha_update(&s, pad, 64);
    sha_update(&s, inner, 32);
    sha_final(&s, out);
}

void webauth_pbkdf2_sha256(const uint8_t *pw, size_t pw_len, const uint8_t *salt, size_t salt_len, uint32_t rounds,
                           uint8_t out[32])
{
    uint8_t first[68], u[32];
    size_t n = salt_len > 64 ? 64 : salt_len;
    memcpy(first, salt, n);
    first[n] = 0; first[n + 1] = 0; first[n + 2] = 0; first[n + 3] = 1;  /* block 1: 32 bytes are enough */
    webauth_hmac_sha256(pw, pw_len, first, n + 4, u);
    memcpy(out, u, 32);
    for (uint32_t r = 1; r < rounds; ++r) {
        webauth_hmac_sha256(pw, pw_len, u, 32, u);
        for (int i = 0; i < 32; ++i) out[i] ^= u[i];
    }
}

#endif

/* ── small helpers ───────────────────────────────────────────────── */

static bool equal_ct(const void *x, const void *y, size_t n)
{
    const uint8_t *a = (const uint8_t *)x, *b = (const uint8_t *)y;
    uint8_t diff = 0;
    for (size_t i = 0; i < n; ++i) diff |= (uint8_t)(a[i] ^ b[i]);
    return diff == 0;
}

static bool from_hex(const char *hex, uint8_t *out, size_t want)
{
    if (!hex || strlen(hex) != want * 2) return false;
    for (size_t i = 0; i < want; ++i) {
        unsigned v = 0;
        for (int j = 0; j < 2; ++j) {
            char c = hex[2 * i + j];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
            else return false;
        }
        out[i] = (uint8_t)v;
    }
    return true;
}

static void to_hex(const uint8_t *in, size_t n, char *out)
{
    static const char digits[] = "0123456789abcdef";
    for (size_t i = 0; i < n; ++i) {
        out[2 * i] = digits[in[i] >> 4];
        out[2 * i + 1] = digits[in[i] & 15];
    }
    out[2 * n] = '\0';
}

static void mac_of(const webauth_t *a, const char *head, size_t len, char out[33])
{
    uint8_t full[32];
    webauth_hmac_sha256(a->key, sizeof(a->key), (const uint8_t *)head, len, full);
    to_hex(full, 16, out);
}

/* ── setup ───────────────────────────────────────────────────────── */

void webauth_init(webauth_t *a, const char *ota_password, const uint8_t random_key[32])
{
    memset(a, 0, sizeof(*a));
    memcpy(a->key, random_key, 32);
    if (ota_password) snprintf(a->ota_password, sizeof(a->ota_password), "%s", ota_password);
}

bool webauth_set_shared(webauth_t *a, uint32_t gen, const char *key_hex, const char *salt_hex, uint32_t rounds,
                        const char *hash_hex)
{
    uint8_t key[32], salt[32], hash[32];
    size_t salt_len = salt_hex ? strlen(salt_hex) / 2 : 0;
    if (!from_hex(key_hex, key, 32) || !from_hex(hash_hex, hash, 32) || salt_len < 8 || salt_len > 32 ||
        !from_hex(salt_hex, salt, salt_len) || rounds < 1000 || rounds > WEBAUTH_MAX_ROUNDS || gen == 0) {
        return false;
    }
    if (!a->shared || a->gen != gen) {
        memset(a->nonces, 0, sizeof(a->nonces));
    }
    a->shared = true;
    a->gen = gen;
    memcpy(a->key, key, 32);
    memcpy(a->salt, salt, salt_len);
    a->salt_len = salt_len;
    a->rounds = rounds;
    memcpy(a->hash, hash, 32);
    return true;
}

/* ── passwords ───────────────────────────────────────────────────── */

webauth_result_t webauth_check_password(webauth_t *a, const char *password, int64_t now_ms)
{
    if (now_ms < a->locked_until_ms) return WEBAUTH_WAIT;
    const char *p = password ? password : "";
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
    size_t n = strlen(p);
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\t' || p[n - 1] == '\r' || p[n - 1] == '\n')) --n;

    bool ok = false;
    size_t ota_len = strlen(a->ota_password);
    if (ota_len && n == ota_len && equal_ct(p, a->ota_password, n)) ok = true;
    if (a->shared && n) {
        uint8_t got[32];
        webauth_pbkdf2_sha256((const uint8_t *)p, n, a->salt, a->salt_len, a->rounds, got);
        if (equal_ct(got, a->hash, 32)) ok = true;
    }
    if (ok) {
        a->fails = 0;
        return WEBAUTH_OK;
    }
    if (++a->fails >= WEBAUTH_LOCK_AFTER) {
        a->fails = 0;
        a->locked_until_ms = now_ms + WEBAUTH_LOCK_MS;
    }
    return WEBAUTH_WRONG;
}

/* ── tokens ──────────────────────────────────────────────────────── */

bool webauth_make(const webauth_t *a, char *out, size_t cap, bool ticket, int64_t now_s, uint32_t life_s,
                  const char *host, const uint8_t nonce[8])
{
    char nonce_hex[17];
    to_hex(nonce, 8, nonce_hex);
    /* An unknown clock: a far expiry (it is checked only where a clock is set). */
    long long expiry = now_s >= WEBAUTH_TIME_KNOWN ? (long long)now_s + life_s : 4102444800LL;
    int n = ticket ? snprintf(out, cap, "t1.%lu.%lld.%s.%s", (unsigned long)a->gen, expiry, nonce_hex, host ? host : "")
                   : snprintf(out, cap, "s1.%lu.%lld.%s", (unsigned long)a->gen, expiry, nonce_hex);
    if (n < 0 || (size_t)n + 34 >= cap) return false;
    char tag[33];
    mac_of(a, out, (size_t)n, tag);
    snprintf(out + n, cap - (size_t)n, ".%s", tag);
    return true;
}

/* Splits and checks a token: kind, MAC, generation, expiry. fields[] point into buf. */
static int check_token(const webauth_t *a, const char *token, char kind, char *buf, size_t cap, char *fields[5],
                       int64_t now_s)
{
    if (!token) return 0;
    size_t len = strlen(token);
    if (len < 40 || len >= cap) return 0;
    memcpy(buf, token, len + 1);
    char *dot = strrchr(buf, '.');
    if (!dot || strlen(dot + 1) != 32) return 0;
    char want[33];
    mac_of(a, buf, (size_t)(dot - buf), want);
    if (!equal_ct(want, dot + 1, 32)) return 0;
    *dot = '\0';
    int count = 0;
    char *p = buf;
    while (count < 5) {
        fields[count++] = p;
        if (count == 5) break;  /* the host (a ticket's last field) may contain dots */
        char *d = strchr(p, '.');
        if (!d) break;
        *d = '\0';
        p = d + 1;
    }
    if (count < 4 || fields[0][0] != kind || fields[0][1] != '1' || fields[0][2] != '\0') return 0;
    char *end = NULL;
    unsigned long gen = strtoul(fields[1], &end, 10);
    if (*end || gen != a->gen) return 0;
    long long expiry = strtoll(fields[2], &end, 10);
    if (*end) return 0;
    if (now_s >= WEBAUTH_TIME_KNOWN && expiry < now_s) return 0;
    return count;
}

bool webauth_valid_session(const webauth_t *a, const char *token, int64_t now_s)
{
    char buf[WEBAUTH_TOKEN_MAX];
    char *f[5];
    return check_token(a, token, 's', buf, sizeof(buf), f, now_s) == 4;
}

bool webauth_accept_ticket(webauth_t *a, const char *token, const char *host, int64_t now_s)
{
    char buf[WEBAUTH_TOKEN_MAX];
    char *f[5];
    if (check_token(a, token, 't', buf, sizeof(buf), f, now_s) != 5 || !host || strcmp(f[4], host) != 0) return false;
    if (strlen(f[3]) != 16) return false;
    for (unsigned i = 0; i < WEBAUTH_NONCES; ++i)
        if (strcmp(a->nonces[i], f[3]) == 0) return false;  /* used already */
    snprintf(a->nonces[a->nonce_next], sizeof(a->nonces[0]), "%s", f[3]);
    a->nonce_next = (a->nonce_next + 1) % WEBAUTH_NONCES;
    return true;
}

/* ── HTTP helpers ────────────────────────────────────────────────── */

bool webauth_cookie(const char *header, char *out, size_t cap)
{
    const size_t name_len = strlen(WEBAUTH_COOKIE);
    const char *p = header;
    while (p && *p) {
        while (*p == ' ' || *p == ';') ++p;
        if (strncmp(p, WEBAUTH_COOKIE, name_len) == 0 && p[name_len] == '=') {
            const char *v = p + name_len + 1;
            size_t n = strcspn(v, ";");
            if (n == 0 || n >= cap) return false;
            memcpy(out, v, n);
            out[n] = '\0';
            return true;
        }
        p = strchr(p, ';');
    }
    return false;
}

void webauth_safe_next(const char *in, char *out, size_t cap)
{
    bool ok = in && in[0] == '/' && in[1] != '/' && strlen(in) < 200 && strlen(in) < cap;
    for (const char *p = in; ok && *p; ++p)
        if (*p == '\\' || *p == '\r' || *p == '\n') ok = false;
    snprintf(out, cap, "%s", ok ? in : "/");
}

bool webauth_same_origin(const char *origin, const char *host)
{
    if (!origin || !*origin) return true;  /* not a browser's cross-site request */
    const char *rest = strstr(origin, "://");
    rest = rest ? rest + 3 : origin;
    size_t n = strcspn(rest, "/");
    return host && strlen(host) == n && strncmp(rest, host, n) == 0;
}
