// Testy listy sieci ze skanowania (lib/net/wifi_scan_list) – pio test -e native
#include <unity.h>

#include <cstring>

#include "wifi_scan_list.h"

using wifiscan::Network;

namespace
{

constexpr size_t kCap = 4;
Network g_items[kCap];
size_t g_count = 0;

// Adds one scan result to the test list.
void add(const char *ssid, int rssi, bool secure = true)
{
  wifiscan::add(g_items, g_count, kCap, ssid, std::strlen(ssid), rssi, secure);
}

} // namespace

// Empties the list before every test.
void setUp()
{
  g_count = 0;
  for (Network &n : g_items)
  {
    n = Network{};
  }
}
void tearDown() {}

// One entry per SSID, keeping the strongest signal.
void test_one_entry_per_ssid_with_strongest_signal()
{
  add("Dom", -80, true);
  add("Dom", -50, false); // drugi AP tej samej sieci – silniejszy
  add("Dom", -70, true);
  TEST_ASSERT_EQUAL_UINT32(1, g_count);
  TEST_ASSERT_EQUAL_STRING("Dom", g_items[0].ssid);
  TEST_ASSERT_EQUAL_INT8(-50, g_items[0].rssi);
  TEST_ASSERT_FALSE(g_items[0].secure); // zabezpieczenie z najsilniejszego AP
}

// SSIDs are compared exactly.
void test_ssid_comparison_is_exact()
{
  add("Dom", -60);
  add("dom", -61);
  add("Dom ", -62);
  add("Do", -63);
  TEST_ASSERT_EQUAL_UINT32(4, g_count);
}

// Hidden networks (empty SSID) are not listed.
void test_hidden_networks_are_skipped()
{
  add("", -40);
  const char padded[4] = {'\0', '\0', '\0', '\0'};
  wifiscan::add(g_items, g_count, kCap, padded, sizeof(padded), -40, true);
  TEST_ASSERT_EQUAL_UINT32(0, g_count);
}

// A zero-padded SSID ends at its first zero byte.
void test_zero_padded_ssid_ends_at_first_zero()
{
  const char padded[8] = {'D', 'o', 'm', '\0', '\0', '\0', '\0', '\0'};
  wifiscan::add(g_items, g_count, kCap, padded, sizeof(padded), -60, true);
  add("Dom", -50);
  TEST_ASSERT_EQUAL_UINT32(1, g_count);
  TEST_ASSERT_EQUAL_INT8(-50, g_items[0].rssi);
}

// An SSID longer than 32 bytes is cut to 32.
void test_long_ssid_is_truncated_to_32()
{
  const char *longer = "0123456789012345678901234567890123456789";
  add(longer, -60);
  TEST_ASSERT_EQUAL_UINT32(1, g_count);
  TEST_ASSERT_EQUAL_UINT32(32, std::strlen(g_items[0].ssid));
}

// A full list replaces its weakest entry only with a stronger one.
void test_full_list_replaces_weakest_only_with_stronger()
{
  add("A", -60);
  add("B", -90);
  add("C", -70);
  add("D", -80);
  add("E", -95); // słabsza od wszystkich – pomijana
  TEST_ASSERT_EQUAL_UINT32(4, g_count);
  for (size_t i = 0; i < g_count; ++i)
  {
    TEST_ASSERT_NOT_EQUAL(0, std::strcmp(g_items[i].ssid, "E"));
  }
  add("F", -50); // wypiera najsłabszą (B)
  TEST_ASSERT_EQUAL_UINT32(4, g_count);
  bool has_b = false;
  bool has_f = false;
  for (size_t i = 0; i < g_count; ++i)
  {
    has_b = has_b || std::strcmp(g_items[i].ssid, "B") == 0;
    has_f = has_f || std::strcmp(g_items[i].ssid, "F") == 0;
  }
  TEST_ASSERT_FALSE(has_b);
  TEST_ASSERT_TRUE(has_f);
}

// The list is sorted by signal, then by name.
void test_sort_by_signal_then_name()
{
  add("Zeta", -70);
  add("Alfa", -70);
  add("Beta", -40);
  add("Gamma", -90);
  wifiscan::sort(g_items, g_count);
  TEST_ASSERT_EQUAL_STRING("Beta", g_items[0].ssid);
  TEST_ASSERT_EQUAL_STRING("Alfa", g_items[1].ssid);
  TEST_ASSERT_EQUAL_STRING("Zeta", g_items[2].ssid);
  TEST_ASSERT_EQUAL_STRING("Gamma", g_items[3].ssid);
}

// The RSSI is clamped to its range.
void test_rssi_is_clamped()
{
  add("X", -200);
  TEST_ASSERT_EQUAL_INT8(-128, g_items[0].rssi);
}

// Signal bars of the RSSI thresholds.
void test_signal_bars()
{
  TEST_ASSERT_EQUAL_UINT8(4, wifiscan::signal_bars(-30));
  TEST_ASSERT_EQUAL_UINT8(4, wifiscan::signal_bars(-55));
  TEST_ASSERT_EQUAL_UINT8(3, wifiscan::signal_bars(-56));
  TEST_ASSERT_EQUAL_UINT8(3, wifiscan::signal_bars(-67));
  TEST_ASSERT_EQUAL_UINT8(2, wifiscan::signal_bars(-75));
  TEST_ASSERT_EQUAL_UINT8(1, wifiscan::signal_bars(-85));
  TEST_ASSERT_EQUAL_UINT8(0, wifiscan::signal_bars(-86));
}

// NS-3: a refused publication is kept until taken (once); the latest wins; the list is copied and clamped to the
// storage; without storage a list cannot be kept; a state without a list needs none.
void test_pending_publish_latest_wins_and_clamps()
{
  wifiscan::PendingPublish p;
  wifiscan::Publication out;
  TEST_ASSERT_FALSE(p.take(out));
  TEST_ASSERT_TRUE(p.set(true, false, nullptr, 0, 5));
  wifiscan::Network list[3];
  std::strcpy(list[0].ssid, "A");
  std::strcpy(list[1].ssid, "B");
  std::strcpy(list[2].ssid, "C");
  TEST_ASSERT_FALSE(p.set(false, false, list, 3, 7));
  wifiscan::Network storage[2];
  p.attach(storage, 2);
  TEST_ASSERT_TRUE(p.set(false, false, list, 3, 9));
  std::strcpy(list[0].ssid, "X"); // the caller's list may change: the copy stays
  TEST_ASSERT_TRUE(p.pending());
  TEST_ASSERT_TRUE(p.take(out));
  TEST_ASSERT_FALSE(p.pending());
  TEST_ASSERT_FALSE(out.scanning);
  TEST_ASSERT_TRUE(out.has_list);
  TEST_ASSERT_EQUAL_UINT(2, out.count);
  TEST_ASSERT_EQUAL_UINT32(9, out.at);
  TEST_ASSERT_EQUAL_STRING("A", out.list[0].ssid);
  TEST_ASSERT_EQUAL_STRING("B", out.list[1].ssid);
  TEST_ASSERT_FALSE(p.take(out));
  // A retry of the taken publication (its list is the storage) keeps it.
  TEST_ASSERT_TRUE(p.set(out.scanning, out.failed, out.list, out.count, out.at));
  TEST_ASSERT_TRUE(p.take(out));
  TEST_ASSERT_EQUAL_STRING("B", out.list[1].ssid);
}

// Test runner.
// Every access point of an SSID is counted once (since 0.32.0); a new SSID starts at 1.
void test_ap_count_per_ssid()
{
  add("Dom", -60);
  add("Dom", -50);
  add("Dom", -70);
  add("Inna", -65);
  TEST_ASSERT_EQUAL_UINT32(2, g_count);
  TEST_ASSERT_EQUAL_UINT8(3, g_items[0].aps);
  TEST_ASSERT_EQUAL_UINT8(1, g_items[1].aps);
}

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_one_entry_per_ssid_with_strongest_signal);
  RUN_TEST(test_ssid_comparison_is_exact);
  RUN_TEST(test_hidden_networks_are_skipped);
  RUN_TEST(test_zero_padded_ssid_ends_at_first_zero);
  RUN_TEST(test_long_ssid_is_truncated_to_32);
  RUN_TEST(test_full_list_replaces_weakest_only_with_stronger);
  RUN_TEST(test_sort_by_signal_then_name);
  RUN_TEST(test_pending_publish_latest_wins_and_clamps);
  RUN_TEST(test_rssi_is_clamped);
  RUN_TEST(test_signal_bars);
  RUN_TEST(test_ap_count_per_ssid);
  return UNITY_END();
}
