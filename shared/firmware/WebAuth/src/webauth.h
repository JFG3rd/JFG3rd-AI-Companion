/* WebAuth: the one login of the robot's three web pages, on the head and the body (M1.4, 2026-12-05).
 *
 * The same tokens as the Pi (pi-companion/src/companion/web/auth.py), so a cookie or a ticket made on
 * one page is accepted by the others:
 *
 *   session cookie  s1.<gen>.<expiry>.<nonce>.<mac>
 *   ticket          t1.<gen>.<expiry>.<nonce>.<host>.<mac>      (one page to another: 60 s, once)
 *
 * mac = the first 16 bytes (32 hex digits) of HMAC-SHA256(key, everything before the last dot).
 *
 * The Pi sends a paired device its settings (auth_config: generation, signing key, the PBKDF2-SHA256
 * hash of the password). Until then (a device that never met the Pi) the device signs with a key of
 * its own for this run, and only its OTA password logs in. The OTA password always works on the
 * device's own page: the maintenance login and the way back in after a lost password.
 *
 * Plain C (the body's web server is C, the head is C++). On the ESP32s the hashing is mbedtls (the
 * SHA hardware); in the host tests a small portable SHA-256.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WEBAUTH_COOKIE         "jfg_session"
#define WEBAUTH_SESSION_S      (30u * 24u * 3600u)
#define WEBAUTH_TICKET_S       60u
#define WEBAUTH_TOKEN_MAX      200   /* buffer size for a token */
#define WEBAUTH_NONCES         32
#define WEBAUTH_LOCK_AFTER     5
#define WEBAUTH_LOCK_MS        30000
#define WEBAUTH_MAX_ROUNDS     200000u
#define WEBAUTH_TIME_KNOWN     1700000000LL  /* a clock below this (2023) is not set: expiry unchecked */

typedef enum { WEBAUTH_OK = 0, WEBAUTH_WRONG = 1, WEBAUTH_WAIT = 2 } webauth_result_t;

typedef struct {
    bool shared;              /* settings from the Pi (else: a key of this run, OTA password only) */
    uint32_t gen;
    uint8_t key[32];
    uint8_t salt[32];
    size_t salt_len;
    uint32_t rounds;
    uint8_t hash[32];
    char ota_password[65];    /* the maintenance login */
    char nonces[WEBAUTH_NONCES][17];
    unsigned nonce_next;
    unsigned fails;
    int64_t locked_until_ms;
} webauth_t;

/* At start: the OTA password and 32 random bytes (the key until the Pi's settings arrive). */
void webauth_init(webauth_t *a, const char *ota_password, const uint8_t random_key[32]);

/* The Pi's settings (hex strings as in auth_config). False (nothing changed) if any is malformed. */
bool webauth_set_shared(webauth_t *a, uint32_t gen, const char *key_hex, const char *salt_hex, uint32_t rounds,
                        const char *hash_hex);

/* A password from the login form (surrounding whitespace ignored); now_ms: a monotonic clock. */
webauth_result_t webauth_check_password(webauth_t *a, const char *password, int64_t now_ms);

/* A new session cookie value or ticket (host: NULL for a session). now_s: the wall clock (0: unknown;
 * the token then carries a far expiry). nonce: 8 random bytes. False if out is too small. */
bool webauth_make(const webauth_t *a, char *out, size_t cap, bool ticket, int64_t now_s, uint32_t life_s,
                  const char *host, const uint8_t nonce[8]);

bool webauth_valid_session(const webauth_t *a, const char *token, int64_t now_s);

/* A ticket for this host (as the browser's Host header says), once only. */
bool webauth_accept_ticket(webauth_t *a, const char *token, const char *host, int64_t now_s);

/* The value of our cookie in a Cookie header, copied into out (false: none). */
bool webauth_cookie(const char *header, char *out, size_t cap);

/* Where to go after a login: a path on this site only ("/" otherwise). Copies into out. */
void webauth_safe_next(const char *in, char *out, size_t cap);

/* A POST/PUT from a page of this site: no Origin header, or Origin's host:port equal to Host. */
bool webauth_same_origin(const char *origin, const char *host);

/* Helpers, exposed for the tests. */
void webauth_hmac_sha256(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t msg_len, uint8_t out[32]);
void webauth_pbkdf2_sha256(const uint8_t *pw, size_t pw_len, const uint8_t *salt, size_t salt_len, uint32_t rounds,
                           uint8_t out[32]);

#ifdef __cplusplus
}
#endif
