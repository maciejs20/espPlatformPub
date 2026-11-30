// Tests of lib/net/net_text: the dotted IPv4 and MAC texts equal the Arduino ones, the buffer bounds (one byte below
// the needed size refuses and leaves an empty text), the missing MAC, the missing or zero-size output buffer and the
// broker URL parser.

#include <unity.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "net_text.h"

using net_broker::BrokerUrl;
using net_broker::kHostMax;
using net_broker::parse_broker_url;

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// Octets in order, decimal, the widest text fits exactly kIpv4Cap.
void test_ipv4_text()
{
  char out[net_text::kIpv4Cap];
  const std::uint8_t a[4] = {10, 20, 30, 46};
  TEST_ASSERT_TRUE(net_text::ipv4(a, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("10.20.30.46", out);
  const std::uint8_t wide[4] = {255, 255, 255, 255};
  TEST_ASSERT_TRUE(net_text::ipv4(wide, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("255.255.255.255", out);
  const std::uint8_t zero[4] = {0, 0, 0, 0};
  TEST_ASSERT_TRUE(net_text::ipv4(zero, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("0.0.0.0", out);
}

// A buffer one byte short refuses and is left empty.
void test_ipv4_small_buffer()
{
  char out[net_text::kIpv4Cap - 1] = {'x'};
  const std::uint8_t a[4] = {1, 2, 3, 4};
  TEST_ASSERT_FALSE(net_text::ipv4(a, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// The address word in lwIP order: first octet in the lowest byte; a short buffer refuses as the octet form.
void test_ipv4_word()
{
  char out[net_text::kIpv4Cap];
  TEST_ASSERT_TRUE(net_text::ipv4(0x0401A8C0u, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("192.168.1.4", out);
  TEST_ASSERT_FALSE(net_text::ipv4(0x0401A8C0u, out, sizeof out - 1));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// Valid dotted texts at the value and digit bounds parse into octets and into the lwIP word.
void test_parse_ipv4_valid()
{
  std::uint8_t o[4] = {};
  TEST_ASSERT_TRUE(net_text::parse_ipv4("0.0.0.0", o));
  TEST_ASSERT_EQUAL_UINT8(0, o[3]);
  TEST_ASSERT_TRUE(net_text::parse_ipv4("255.9.10.199", o));
  const std::uint8_t want[4] = {255, 9, 10, 199};
  TEST_ASSERT_EQUAL_MEMORY(want, o, 4);
  std::uint32_t w = 0;
  TEST_ASSERT_TRUE(net_text::parse_ipv4("192.168.1.4", w));
  TEST_ASSERT_EQUAL_HEX32(0x0401A8C0u, w);
}

// Every malformed form is refused and leaves the output unchanged.
void test_parse_ipv4_invalid()
{
  const char *bad[] = {
    "", "1.2.3", "1.2.3.4.5", "256.1.1.1", "1.2.3.256", "01.2.3.4", "1.2.3.00", "1.2.3.0001", "1..3.4",
    ".1.2.3", "1.2.3.", " 1.2.3.4", "1.2.3.4 ", "+1.2.3.4", "-1.2.3.4", "0x1.2.3.4", "1.2.3.4a", "1,2,3,4",
  };
  for (const char *text : bad)
  {
    std::uint8_t o[4] = {7, 7, 7, 7};
    TEST_ASSERT_FALSE_MESSAGE(net_text::parse_ipv4(text, o), text);
    TEST_ASSERT_EQUAL_UINT8(7, o[0]);
  }
  std::uint32_t w = 5;
  TEST_ASSERT_FALSE(net_text::parse_ipv4(nullptr, w));
  TEST_ASSERT_EQUAL_UINT32(5, w);
}

// Upper-case hex pairs with colons; the text fits exactly kMacCap.
void test_mac_text()
{
  char out[net_text::kMacCap];
  const std::uint8_t m[6] = {0x24, 0x0a, 0xc4, 0x00, 0xff, 0x1b};
  TEST_ASSERT_TRUE(net_text::mac(m, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("24:0A:C4:00:FF:1B", out);
}

// No address (nullptr) or a buffer one byte short: false and an empty text.
void test_mac_missing_or_small()
{
  char out[net_text::kMacCap] = {'x'};
  TEST_ASSERT_FALSE(net_text::mac(nullptr, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  char small[net_text::kMacCap - 1] = {'x'};
  const std::uint8_t m[6] = {1, 2, 3, 4, 5, 6};
  TEST_ASSERT_FALSE(net_text::mac(m, small, sizeof small));
  TEST_ASSERT_EQUAL_STRING("", small);
}

// No output buffer, or a buffer of size 0 (nothing may be written into it): false, and the byte stays untouched.
void test_no_output_buffer()
{
  const std::uint8_t a[4] = {1, 2, 3, 4};
  const std::uint8_t m[6] = {1, 2, 3, 4, 5, 6};
  TEST_ASSERT_FALSE(net_text::ipv4(a, nullptr, net_text::kIpv4Cap));
  TEST_ASSERT_FALSE(net_text::mac(m, nullptr, net_text::kMacCap));
  char guard = 'x';
  TEST_ASSERT_FALSE(net_text::ipv4(a, &guard, 0));
  TEST_ASSERT_EQUAL_CHAR('x', guard);
  TEST_ASSERT_FALSE(net_text::mac(m, &guard, 0));
  TEST_ASSERT_EQUAL_CHAR('x', guard);
}

// Valid MAC text in upper and lower case parses into the six bytes.
void test_parse_mac_valid()
{
  std::uint8_t out[6] = {};
  TEST_ASSERT_TRUE(net_text::parse_mac("24:0A:C4:00:FF:1B", out));
  const std::uint8_t want[6] = {0x24, 0x0A, 0xC4, 0x00, 0xFF, 0x1B};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, 6);
  TEST_ASSERT_TRUE(net_text::parse_mac("aa:bb:cc:dd:ee:0f", out));
  const std::uint8_t want2[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x0F};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(want2, out, 6);
}

// Null, empty, short, long, wrong separator and non-hex text: false and the output untouched.
void test_parse_mac_invalid()
{
  const char *bad[] = {nullptr, "", "24:0A:C4:00:FF", "24:0A:C4:00:FF:1", "24:0A:C4:00:FF:1B:", "24-0A-C4-00-FF-1B",
                       "24:0A:C4:00:FG:1B", "240A:C4:00:FF:1B:2"};
  for (const char *t : bad)
  {
    std::uint8_t out[6] = {9, 9, 9, 9, 9, 9};
    TEST_ASSERT_FALSE(net_text::parse_mac(t, out));
    const std::uint8_t keep[6] = {9, 9, 9, 9, 9, 9};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(keep, out, 6);
  }
}

// Uplink MAC text present: it is reported (also on an Ethernet board).
void test_pick_report_mac_uplink()
{
  const std::uint8_t sta[6] = {1, 2, 3, 4, 5, 6};
  std::uint8_t out[6] = {};
  net_text::pick_report_mac("01:02:03:04:05:09", "01:02:03:04:05:0A", true, sta, out);
  const std::uint8_t want[6] = {1, 2, 3, 4, 5, 9};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, 6);
}

// No uplink MAC on an Ethernet board: the Ethernet link MAC.
void test_pick_report_mac_ethernet()
{
  const std::uint8_t sta[6] = {1, 2, 3, 4, 5, 6};
  std::uint8_t out[6] = {};
  net_text::pick_report_mac("", "01:02:03:04:05:09", true, sta, out);
  const std::uint8_t want[6] = {1, 2, 3, 4, 5, 9};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, 6);
}

// No uplink MAC and no Ethernet (or an unreadable Ethernet MAC): the station MAC.
void test_pick_report_mac_sta()
{
  const std::uint8_t sta[6] = {1, 2, 3, 4, 5, 6};
  std::uint8_t out[6] = {};
  net_text::pick_report_mac("", "01:02:03:04:05:09", false, sta, out);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(sta, out, 6);
  std::uint8_t out2[6] = {};
  net_text::pick_report_mac(nullptr, "", true, sta, out2);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(sta, out2, 6);
}

// Checks: url plain and tls.
void test_url_plain_and_tls()
{
  BrokerUrl u;
  TEST_ASSERT_TRUE(parse_broker_url("mqtt://192.168.1.10:1883", u));
  TEST_ASSERT_FALSE(u.tls);
  TEST_ASSERT_EQUAL_STRING("192.168.1.10", u.host);
  TEST_ASSERT_EQUAL_UINT16(1883, u.port);
  TEST_ASSERT_TRUE(parse_broker_url("mqtts://broker.example-1.org:8883", u));
  TEST_ASSERT_TRUE(u.tls);
  TEST_ASSERT_EQUAL_STRING("broker.example-1.org", u.host);
  TEST_ASSERT_EQUAL_UINT16(8883, u.port);
}

// Checks: url port limits.
void test_url_port_limits()
{
  BrokerUrl u;
  TEST_ASSERT_TRUE(parse_broker_url("mqtt://h:1", u));
  TEST_ASSERT_TRUE(parse_broker_url("mqtt://h:65535", u));
  TEST_ASSERT_FALSE(parse_broker_url("mqtt://h:65536", u));
  TEST_ASSERT_FALSE(parse_broker_url("mqtt://h:0", u));
  TEST_ASSERT_FALSE(parse_broker_url("mqtt://h:01883", u));
  TEST_ASSERT_FALSE(parse_broker_url("mqtt://h:", u));
  TEST_ASSERT_FALSE(parse_broker_url("mqtt://h", u));
  TEST_ASSERT_FALSE(parse_broker_url("mqtt://h:1883/", u));
}

// Checks: url rejects other forms.
void test_url_rejects_other_forms()
{
  BrokerUrl u;
  TEST_ASSERT_FALSE(parse_broker_url("", u));
  TEST_ASSERT_FALSE(parse_broker_url("tcp://h:1883", u));
  TEST_ASSERT_FALSE(parse_broker_url("MQTT://h:1883", u));
  TEST_ASSERT_FALSE(parse_broker_url("mqtt://:1883", u));
  TEST_ASSERT_FALSE(parse_broker_url("mqtt://user@h:1883", u));
  TEST_ASSERT_FALSE(parse_broker_url("mqtt://-h:1883", u));
  TEST_ASSERT_FALSE(parse_broker_url("mqtt://h.:1883", u));
  TEST_ASSERT_FALSE(parse_broker_url(nullptr, u));
}

// Checks: url host length limit.
void test_url_host_length_limit()
{
  char url[100];
  char host[kHostMax + 2];
  std::memset(host, 'a', kHostMax);
  host[kHostMax] = '\0';
  std::snprintf(url, sizeof url, "mqtt://%s:1883", host);
  BrokerUrl u;
  TEST_ASSERT_TRUE(parse_broker_url(url, u));
  host[kHostMax] = 'a';
  host[kHostMax + 1] = '\0';
  std::snprintf(url, sizeof url, "mqtt://%s:1883", host);
  TEST_ASSERT_FALSE(parse_broker_url(url, u));
}

// The AP name suffix: 1 to 4 letters or digits, either case.
void test_ap_suffix_ok_bounds()
{
  TEST_ASSERT_FALSE(net_text::ap_suffix_ok(nullptr));
  TEST_ASSERT_FALSE(net_text::ap_suffix_ok(""));
  TEST_ASSERT_TRUE(net_text::ap_suffix_ok("A"));
  TEST_ASSERT_TRUE(net_text::ap_suffix_ok("ED24"));
  TEST_ASSERT_TRUE(net_text::ap_suffix_ok("ed2z"));
  TEST_ASSERT_FALSE(net_text::ap_suffix_ok("ED245"));
  TEST_ASSERT_FALSE(net_text::ap_suffix_ok("E-24"));
}

// The MAC suffix is the last two bytes in upper-case hex.
void test_mac_suffix_last_two_bytes()
{
  const std::uint8_t mac[6] = {0x11, 0x22, 0x33, 0x44, 0xED, 0x0a};
  char out[net_text::kApSuffixCap] = {};
  net_text::mac_suffix(mac, out);
  TEST_ASSERT_EQUAL_STRING("ED0A", out);
}

// The AP name is the prefix followed by the suffix.
void test_ap_ssid_joins()
{
  char out[33] = {};
  TEST_ASSERT_TRUE(net_text::ap_ssid("Dev-", "ED24", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("Dev-ED24", out);
  TEST_ASSERT_FALSE(net_text::ap_ssid(nullptr, "ED24", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
}

// A name over 32 characters or over the buffer is refused with an empty output.
void test_ap_ssid_too_long()
{
  char out[33] = {};
  const char *p28 = "abcdefghijklmnopqrstuvwxyz01";
  TEST_ASSERT_TRUE(net_text::ap_ssid(p28, "ABCD", out, sizeof out));
  TEST_ASSERT_FALSE(net_text::ap_ssid("abcdefghijklmnopqrstuvwxyz012", "ABCD", out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("", out);
  char small[8] = {'x'};
  TEST_ASSERT_FALSE(net_text::ap_ssid("Dev-", "ED24", small, sizeof small));
  TEST_ASSERT_EQUAL_STRING("", small);
  TEST_ASSERT_FALSE(net_text::ap_ssid("Dev-", "ED24", nullptr, 0));
  char big[64] = {};
  TEST_ASSERT_FALSE(net_text::ap_ssid("abcdefghijklmnopqrstuvwxyz012", "ABCD", big, sizeof big));
}

// Wi-Fi modes 0..3 have their names, anything else is "?".
void test_wifi_mode_names()
{
  TEST_ASSERT_EQUAL_STRING("off", net_text::wifi_mode_name(0));
  TEST_ASSERT_EQUAL_STRING("STA", net_text::wifi_mode_name(1));
  TEST_ASSERT_EQUAL_STRING("AP", net_text::wifi_mode_name(2));
  TEST_ASSERT_EQUAL_STRING("AP+STA", net_text::wifi_mode_name(3));
  TEST_ASSERT_EQUAL_STRING("?", net_text::wifi_mode_name(4));
}

// Every scan owner has its name; a value outside the enum is "?".
void test_scan_owner_names()
{
  using net_text::ScanOwner;
  TEST_ASSERT_EQUAL_STRING("survey", net_text::scan_owner_name(ScanOwner::Survey));
  TEST_ASSERT_EQUAL_STRING("page", net_text::scan_owner_name(ScanOwner::Page));
  TEST_ASSERT_EQUAL_STRING("reconnect", net_text::scan_owner_name(ScanOwner::Reconnect));
  TEST_ASSERT_EQUAL_STRING("roam", net_text::scan_owner_name(ScanOwner::Roam));
  TEST_ASSERT_EQUAL_STRING("trial", net_text::scan_owner_name(ScanOwner::Trial));
  TEST_ASSERT_EQUAL_STRING("?", net_text::scan_owner_name(static_cast<ScanOwner>(5)));
}

// Power save types 0..2 have their names, anything else is "?".
void test_ps_names()
{
  TEST_ASSERT_EQUAL_STRING("none", net_text::ps_name(0));
  TEST_ASSERT_EQUAL_STRING("min-modem", net_text::ps_name(1));
  TEST_ASSERT_EQUAL_STRING("max-modem", net_text::ps_name(2));
  TEST_ASSERT_EQUAL_STRING("?", net_text::ps_name(3));
}

// The b/g/n bits give "b/g/n"; every bit in its order.
void test_protocol_text_bgn()
{
  char out[net_text::kProtocolCap];
  TEST_ASSERT_TRUE(net_text::protocol_text(0x07, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("b/g/n", out);
  TEST_ASSERT_TRUE(net_text::protocol_text(0x7F, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("b/g/n/LR/a/ac/ax", out);
}

// No bit gives "none"; a short buffer is refused with "".
void test_protocol_text_none()
{
  char out[net_text::kProtocolCap];
  TEST_ASSERT_TRUE(net_text::protocol_text(0, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("none", out);
  char small[net_text::kProtocolCap - 1];
  TEST_ASSERT_FALSE(net_text::protocol_text(0x07, small, sizeof small));
  TEST_ASSERT_EQUAL_STRING("", small);
}

// Auth mode names at both ends and above the table.
void test_auth_names()
{
  TEST_ASSERT_EQUAL_STRING("open", net_text::auth_name(0));
  TEST_ASSERT_EQUAL_STRING("WPA2-PSK", net_text::auth_name(3));
  TEST_ASSERT_EQUAL_STRING("WPA2/WPA3-PSK", net_text::auth_name(7));
  TEST_ASSERT_EQUAL_STRING("OWE", net_text::auth_name(9));
  TEST_ASSERT_EQUAL_STRING("WPA-Enterprise", net_text::auth_name(16));
  TEST_ASSERT_EQUAL_STRING("?", net_text::auth_name(17));
}

// Runs the tests of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_ipv4_text);
  RUN_TEST(test_ipv4_small_buffer);
  RUN_TEST(test_mac_text);
  RUN_TEST(test_mac_missing_or_small);
  RUN_TEST(test_no_output_buffer);
  RUN_TEST(test_parse_mac_valid);
  RUN_TEST(test_parse_mac_invalid);
  RUN_TEST(test_pick_report_mac_uplink);
  RUN_TEST(test_pick_report_mac_ethernet);
  RUN_TEST(test_pick_report_mac_sta);
  RUN_TEST(test_url_plain_and_tls);
  RUN_TEST(test_url_port_limits);
  RUN_TEST(test_url_rejects_other_forms);
  RUN_TEST(test_url_host_length_limit);
  RUN_TEST(test_ap_suffix_ok_bounds);
  RUN_TEST(test_mac_suffix_last_two_bytes);
  RUN_TEST(test_ap_ssid_joins);
  RUN_TEST(test_ap_ssid_too_long);
  RUN_TEST(test_wifi_mode_names);
  RUN_TEST(test_scan_owner_names);
  RUN_TEST(test_ps_names);
  RUN_TEST(test_protocol_text_bgn);
  RUN_TEST(test_protocol_text_none);
  RUN_TEST(test_auth_names);
  RUN_TEST(test_ipv4_word);
  RUN_TEST(test_parse_ipv4_valid);
  RUN_TEST(test_parse_ipv4_invalid);
  return UNITY_END();
}
