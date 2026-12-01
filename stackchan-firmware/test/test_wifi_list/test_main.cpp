// WifiList: the saved networks, their order, addresses and the join order.
#include <unity.h>

#include <cstdio>

#include "WifiList.h"

using namespace wifi;

void setUp() {}
void tearDown() {}

void test_web_adds_to_the_top_secrets_append()
{
    WifiList l;
    TEST_ASSERT_TRUE(l.add("Home", "pw1", false));    // secrets.h: appended
    TEST_ASSERT_TRUE(l.add("Hospital", "pw2", false));
    TEST_ASSERT_TRUE(l.add("Phone", "pw3", true));    // the web page: on top
    TEST_ASSERT_EQUAL(3, l.count());
    TEST_ASSERT_EQUAL_STRING("Phone", l.at(0).ssid);
    TEST_ASSERT_EQUAL_STRING("Home", l.at(1).ssid);
    // Seeding an existing network again keeps its place but takes the new password.
    TEST_ASSERT_TRUE(l.add("Home", "new", false));
    TEST_ASSERT_EQUAL_STRING("Home", l.at(1).ssid);
    TEST_ASSERT_EQUAL_STRING("new", l.at(1).pass);
    // Refused: empty or too long.
    TEST_ASSERT_FALSE(l.add("", "x", true));
    TEST_ASSERT_FALSE(l.add("123456789012345678901234567890123", "x", true));
}

void test_full_list_drops_the_last()
{
    WifiList l;
    char name[8];
    for (int i = 0; i < 8; ++i) {
        std::snprintf(name, sizeof(name), "N%d", i);
        l.add(name, "", false);
    }
    TEST_ASSERT_TRUE(l.add("New", "", true));
    TEST_ASSERT_EQUAL(8, l.count());
    TEST_ASSERT_EQUAL_STRING("New", l.at(0).ssid);
    TEST_ASSERT_EQUAL(-1, l.find("N7"));  // the least preferred made room
}

void test_move_and_forget()
{
    WifiList l;
    l.add("A", "", false);
    l.add("B", "", false);
    l.add("C", "", false);
    TEST_ASSERT_TRUE(l.move("C", 0));
    TEST_ASSERT_EQUAL_STRING("C", l.at(0).ssid);
    TEST_ASSERT_EQUAL_STRING("A", l.at(1).ssid);
    TEST_ASSERT_TRUE(l.move("C", 9));  // past the end: last
    TEST_ASSERT_EQUAL_STRING("C", l.at(2).ssid);
    TEST_ASSERT_FALSE(l.move("Z", 0));
    TEST_ASSERT_TRUE(l.forget("A"));
    TEST_ASSERT_EQUAL(2, l.count());
    TEST_ASSERT_EQUAL_STRING("B", l.at(0).ssid);
    TEST_ASSERT_FALSE(l.forget("A"));
}

void test_join_order_puts_networks_in_range_first()
{
    WifiList l;
    l.add("Hospital", "", false);  // preferred, but not here
    l.add("Home", "", false);
    l.add("Phone", "", false);
    const char* scan[] = {"Neighbour", "Phone", "Home"};
    const JoinOrder o = l.joinOrder(scan, 3);
    TEST_ASSERT_EQUAL(3, o.count);
    TEST_ASSERT_EQUAL(1, o.index[0]);  // Home: in range, before Phone in the user's order
    TEST_ASSERT_TRUE(o.seen[0]);
    TEST_ASSERT_EQUAL(2, o.index[1]);
    TEST_ASSERT_EQUAL(0, o.index[2]);  // Hospital: not seen, tried last
    TEST_ASSERT_FALSE(o.seen[2]);
    // No scan: the user's order, nothing seen.
    const JoinOrder blind = l.joinOrder(nullptr, 0);
    TEST_ASSERT_EQUAL(0, blind.index[0]);
    TEST_ASSERT_FALSE(blind.seen[0]);
}

void test_addresses_and_ip_text()
{
    uint32_t ip = 0;
    TEST_ASSERT_TRUE(parseIp("192.168.1.33", ip));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80121, ip);
    char text[16];
    formatIp(ip, text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("192.168.1.33", text);
    TEST_ASSERT_FALSE(parseIp("192.168.1", ip));
    TEST_ASSERT_FALSE(parseIp("192.168.1.300", ip));
    TEST_ASSERT_FALSE(parseIp("1.2.3.4x", ip));

    WifiList l;
    l.add("Home", "pw", false);
    IpConfig cfg;
    cfg.use_static = true;
    parseIp("192.168.1.33", cfg.ip);
    parseIp("255.255.255.0", cfg.netmask);
    parseIp("192.168.1.1", cfg.gateway);
    TEST_ASSERT_TRUE(l.setIp("Home", cfg));
    TEST_ASSERT_TRUE(l.at(0).ip.use_static);
    l.add("Home", "pw2", true);  // re-saving keeps the address
    TEST_ASSERT_TRUE(l.at(0).ip.use_static);
    IpConfig bad;
    bad.use_static = true;  // no address
    TEST_ASSERT_FALSE(l.setIp("Home", bad));
    TEST_ASSERT_FALSE(l.setIp("Nowhere", cfg));
}

void test_blob_round_trip()
{
    WifiList l;
    l.add("A", "pa", false);
    l.add("B", "pb", true);
    WifiList::Blob blob;
    l.save(blob);
    WifiList back;
    TEST_ASSERT_TRUE(back.load(blob));
    TEST_ASSERT_EQUAL(2, back.count());
    TEST_ASSERT_EQUAL_STRING("B", back.at(0).ssid);
    TEST_ASSERT_EQUAL_STRING("pa", back.at(1).pass);
    blob.version = 99;
    TEST_ASSERT_FALSE(back.load(blob));
    blob.version = WifiList::kBlobVersion;
    blob.count   = 20;
    TEST_ASSERT_FALSE(back.load(blob));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_web_adds_to_the_top_secrets_append);
    RUN_TEST(test_full_list_drops_the_last);
    RUN_TEST(test_move_and_forget);
    RUN_TEST(test_join_order_puts_networks_in_range_first);
    RUN_TEST(test_addresses_and_ip_text);
    RUN_TEST(test_blob_round_trip);
    return UNITY_END();
}
