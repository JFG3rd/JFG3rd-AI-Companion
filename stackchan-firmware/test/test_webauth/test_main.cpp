// WebAuth (shared/firmware/WebAuth): the login tokens of the head and the body, the same as the Pi's.
// The expected values come from pi-companion/src/companion/web/auth.py (tests/test_web_auth.py checks
// the same ones), so a cookie made on one page is accepted on the others.
#include <unity.h>

#include <cstring>
#include <initializer_list>

#include "webauth.h"

static const char* KEY_HEX  = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
static const char* SALT_HEX = "000102030405060708090a0b0c0d0e0f";
static const char* HASH_HEX = "e515070e0353a7db013961984b87babb9edccff4aadff4d081a0cfffc316e8bf";  // "correct horse"
static const uint8_t NONCE[8] = {0, 1, 2, 3, 4, 5, 6, 7};
static const int64_t NOW      = 1800000000;

static webauth_t make_shared()
{
    webauth_t a;
    uint8_t random_key[32] = {9};
    webauth_init(&a, "ota-pass-123", random_key);
    TEST_ASSERT_TRUE(webauth_set_shared(&a, 3, KEY_HEX, SALT_HEX, 10000, HASH_HEX));
    return a;
}

void setUp() {}
void tearDown() {}

void test_hmac_rfc4231_case2()
{
    uint8_t out[32];
    const char* msg = "what do ya want for nothing?";
    webauth_hmac_sha256(reinterpret_cast<const uint8_t*>("Jefe"), 4, reinterpret_cast<const uint8_t*>(msg),
                        strlen(msg), out);
    const uint8_t want[4] = {0x5b, 0xdc, 0xc1, 0x46};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, 4);
    TEST_ASSERT_EQUAL_HEX8(0x43, out[31]);
}

void test_tokens_match_the_pi()
{
    webauth_t a = make_shared();
    char tok[WEBAUTH_TOKEN_MAX];
    TEST_ASSERT_TRUE(webauth_make(&a, tok, sizeof(tok), false, NOW, 3600, nullptr, NONCE));
    TEST_ASSERT_EQUAL_STRING("s1.3.1800003600.0001020304050607.7dcbcda2dab352dbc47039f34dac4df3", tok);
    TEST_ASSERT_TRUE(webauth_make(&a, tok, sizeof(tok), true, NOW, 60, "192.168.1.12", NONCE));
    TEST_ASSERT_EQUAL_STRING("t1.3.1800000060.0001020304050607.192.168.1.12.ebf39b95c1c9a4d9431e556e34fbdfe2",
                             tok);
}

void test_sessions()
{
    webauth_t a = make_shared();
    const char* s = "s1.3.1800003600.0001020304050607.7dcbcda2dab352dbc47039f34dac4df3";
    TEST_ASSERT_TRUE(webauth_valid_session(&a, s, NOW));
    TEST_ASSERT_TRUE(webauth_valid_session(&a, s, 0));             // clock not set: not checked
    TEST_ASSERT_FALSE(webauth_valid_session(&a, s, NOW + 3601));   // expired
    TEST_ASSERT_FALSE(webauth_valid_session(&a, "s1.3.1800003600.0001020304050607.7dcbcda2dab352dbc47039f34dac4df4",
                                            NOW));                 // forged
    TEST_ASSERT_FALSE(webauth_valid_session(&a, "t1.3.1800000060.0001020304050607.192.168.1.12."
                                                "ebf39b95c1c9a4d9431e556e34fbdfe2", NOW));  // a ticket
    TEST_ASSERT_FALSE(webauth_valid_session(&a, nullptr, NOW));
    TEST_ASSERT_TRUE(webauth_set_shared(&a, 4, KEY_HEX, SALT_HEX, 10000, HASH_HEX));  // log out everywhere
    TEST_ASSERT_FALSE(webauth_valid_session(&a, s, NOW));
}

void test_tickets_once_and_for_this_host()
{
    webauth_t a = make_shared();
    const char* t = "t1.3.1800000060.0001020304050607.192.168.1.12.ebf39b95c1c9a4d9431e556e34fbdfe2";
    TEST_ASSERT_FALSE(webauth_accept_ticket(&a, t, "192.168.1.11", NOW));
    TEST_ASSERT_TRUE(webauth_accept_ticket(&a, t, "192.168.1.12", NOW));
    TEST_ASSERT_FALSE(webauth_accept_ticket(&a, t, "192.168.1.12", NOW));
    webauth_t b = make_shared();
    TEST_ASSERT_FALSE(webauth_accept_ticket(&b, t, "192.168.1.12", NOW + 61));
}

void test_passwords_and_lockout()
{
    webauth_t a = make_shared();
    TEST_ASSERT_EQUAL(WEBAUTH_OK, webauth_check_password(&a, " correct horse\n", 0));
    TEST_ASSERT_EQUAL(WEBAUTH_OK, webauth_check_password(&a, "ota-pass-123", 0));  // the maintenance login
    for (int i = 0; i < WEBAUTH_LOCK_AFTER; ++i) TEST_ASSERT_EQUAL(WEBAUTH_WRONG, webauth_check_password(&a, "x", 10));
    TEST_ASSERT_EQUAL(WEBAUTH_WAIT, webauth_check_password(&a, "correct horse", 100));
    TEST_ASSERT_EQUAL(WEBAUTH_OK, webauth_check_password(&a, "correct horse", 10 + WEBAUTH_LOCK_MS));

    webauth_t local;
    uint8_t k[32] = {1};
    webauth_init(&local, "ota-pass-123", k);  // never met the Pi
    TEST_ASSERT_EQUAL(WEBAUTH_WRONG, webauth_check_password(&local, "correct horse", 0));
    TEST_ASSERT_EQUAL(WEBAUTH_OK, webauth_check_password(&local, "ota-pass-123", 0));
    TEST_ASSERT_FALSE(webauth_set_shared(&local, 1, "zz", SALT_HEX, 10000, HASH_HEX));
    TEST_ASSERT_FALSE(local.shared);
}

void test_http_helpers()
{
    char out[WEBAUTH_TOKEN_MAX];
    TEST_ASSERT_TRUE(webauth_cookie("a=1; jfg_session=s1.x; b=2", out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("s1.x", out);
    TEST_ASSERT_FALSE(webauth_cookie("xjfg_session=1", out, sizeof(out)));
    TEST_ASSERT_FALSE(webauth_cookie(nullptr, out, sizeof(out)));
    webauth_safe_next("/api/x?y=1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("/api/x?y=1", out);
    for (const char* bad : {"//evil", "https://evil", "/\\evil", "/a\r\nb", ""}) {
        webauth_safe_next(bad, out, sizeof(out));
        TEST_ASSERT_EQUAL_STRING("/", out);
    }
    TEST_ASSERT_TRUE(webauth_same_origin("https://192.168.1.12", "192.168.1.12"));
    TEST_ASSERT_TRUE(webauth_same_origin(nullptr, "192.168.1.12"));
    TEST_ASSERT_FALSE(webauth_same_origin("https://evil.example", "192.168.1.12"));
    TEST_ASSERT_FALSE(webauth_same_origin("https://192.168.1.12.evil", "192.168.1.12"));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_hmac_rfc4231_case2);
    RUN_TEST(test_tokens_match_the_pi);
    RUN_TEST(test_sessions);
    RUN_TEST(test_tickets_once_and_for_this_host);
    RUN_TEST(test_passwords_and_lockout);
    RUN_TEST(test_http_helpers);
    return UNITY_END();
}
