// Tests of the AP map (lib/net/net_ap_map) – pio test -e native -f native/net/test_net_ap_map
#include <unity.h>

#include <cstring>

#include "net_ap_map.h"

using ap_map::Entry;
using wifi_roam::Auth;

namespace
{

constexpr uint8_t kCap = 4;
Entry g_store[kCap];
ap_map::Map g_map;

// One map entry: SSID text (empty = hidden), last BSSID byte, RSSI, security.
Entry entry(const char *ssid, uint8_t mac, int8_t rssi, Auth auth = Auth::Wpa2Psk)
{
  Entry e;
  e.bss.ssid_len = static_cast<uint8_t>(std::strlen(ssid));
  std::memcpy(e.bss.ssid, ssid, e.bss.ssid_len);
  e.bss.bssid[5] = mac;
  e.bss.channel = static_cast<uint8_t>(mac % 13 + 1);
  e.bss.rssi = rssi;
  e.bss.auth = auth;
  return e;
}

// Best entry of `ssid` (text) into `out`/`aps`.
bool best(const char *ssid, bool pass, Entry &out, uint16_t &aps)
{
  return g_map.best(reinterpret_cast<const uint8_t *>(ssid), std::strlen(ssid), pass, out, aps);
}

} // namespace

// Fresh storage and an empty map before every test.
void setUp()
{
  for (Entry &e : g_store)
  {
    e = Entry{};
  }
  g_map.attach(g_store, kCap);
}
// Nothing to release.
void tearDown() {}

// A map never filled is invalid and has no age.
void test_empty_map_is_invalid()
{
  TEST_ASSERT_FALSE(g_map.valid());
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, g_map.age_ms(1000));
  TEST_ASSERT_EQUAL_UINT8(0, g_map.count());
}

// Every BSSID gets its entry.
void test_fill_keeps_every_bssid()
{
  g_map.begin();
  g_map.add(entry("Dom", 1, -60));
  g_map.add(entry("Dom", 2, -70));
  g_map.add(entry("Inna", 3, -80));
  g_map.finish(100);
  TEST_ASSERT_TRUE(g_map.valid());
  TEST_ASSERT_EQUAL_UINT8(3, g_map.count());
  TEST_ASSERT_EQUAL_UINT8(3, g_map.at(2).bss.bssid[5]);
}

// A BSSID heard twice keeps the stronger reading.
void test_same_bssid_keeps_stronger_reading()
{
  g_map.begin();
  g_map.add(entry("Dom", 1, -70));
  g_map.add(entry("Dom", 1, -50));
  g_map.add(entry("Dom", 1, -80));
  TEST_ASSERT_EQUAL_UINT8(1, g_map.count());
  TEST_ASSERT_EQUAL_INT8(-50, g_map.at(0).bss.rssi);
}

// A full map replaces its weakest entry by a stronger newcomer.
void test_full_map_replaces_weakest_with_stronger()
{
  g_map.begin();
  g_map.add(entry("A", 1, -60));
  g_map.add(entry("B", 2, -90));
  g_map.add(entry("C", 3, -70));
  g_map.add(entry("D", 4, -65));
  g_map.add(entry("E", 5, -50));
  TEST_ASSERT_EQUAL_UINT8(4, g_map.count());
  TEST_ASSERT_EQUAL_UINT8(5, g_map.at(1).bss.bssid[5]);
}

// A full map drops a newcomer weaker than its weakest entry.
void test_full_map_drops_weaker_newcomer()
{
  g_map.begin();
  g_map.add(entry("A", 1, -60));
  g_map.add(entry("B", 2, -70));
  g_map.add(entry("C", 3, -75));
  g_map.add(entry("D", 4, -65));
  g_map.add(entry("E", 5, -80));
  for (uint8_t i = 0; i < g_map.count(); ++i)
  {
    TEST_ASSERT_NOT_EQUAL(5, g_map.at(i).bss.bssid[5]);
  }
}

// A hidden access point stays in the map but not in the list.
void test_hidden_entry_kept_not_listed()
{
  g_map.begin();
  g_map.add(entry("", 1, -40));
  g_map.add(entry("Dom", 2, -60));
  g_map.finish(0);
  wifiscan::Network list[4];
  TEST_ASSERT_EQUAL_UINT8(2, g_map.count());
  TEST_ASSERT_EQUAL_UINT32(1, g_map.networks(list, 4));
  TEST_ASSERT_EQUAL_STRING("Dom", list[0].ssid);
}

// best() takes the strongest entry of the SSID whose security fits.
void test_best_picks_strongest_matching_security()
{
  g_map.begin();
  g_map.add(entry("Dom", 1, -70));
  g_map.add(entry("Dom", 2, -40, Auth::Wep));
  g_map.add(entry("Dom", 3, -55));
  g_map.finish(0);
  Entry out;
  uint16_t aps = 0;
  TEST_ASSERT_TRUE(best("Dom", true, out, aps));
  TEST_ASSERT_EQUAL_UINT8(3, out.bss.bssid[5]);
  TEST_ASSERT_EQUAL_UINT16(2, aps);
}

// best() never takes another SSID and never matches a hidden entry.
void test_best_ignores_other_ssid_and_hidden()
{
  g_map.begin();
  g_map.add(entry("Inna", 1, -30));
  g_map.add(entry("", 2, -30));
  g_map.finish(0);
  Entry out;
  uint16_t aps = 9;
  TEST_ASSERT_FALSE(best("Dom", true, out, aps));
  TEST_ASSERT_EQUAL_UINT16(0, aps);
  TEST_ASSERT_FALSE(best("", true, out, aps));
}

// Without a password only an open access point is taken.
void test_best_without_password_takes_open_only()
{
  g_map.begin();
  g_map.add(entry("Dom", 1, -40));
  g_map.add(entry("Dom", 2, -75, Auth::Open));
  g_map.finish(0);
  Entry out;
  uint16_t aps = 0;
  TEST_ASSERT_TRUE(best("Dom", false, out, aps));
  TEST_ASSERT_EQUAL_UINT8(2, out.bss.bssid[5]);
  TEST_ASSERT_EQUAL_UINT16(1, aps);
}

// The list has one row per SSID with its access point count, strongest first.
void test_networks_group_by_ssid_with_ap_count()
{
  g_map.begin();
  g_map.add(entry("Dom", 1, -70));
  g_map.add(entry("Inna", 2, -50, Auth::Open));
  g_map.add(entry("Dom", 3, -45));
  g_map.finish(0);
  wifiscan::Network list[4];
  TEST_ASSERT_EQUAL_UINT32(2, g_map.networks(list, 4));
  TEST_ASSERT_EQUAL_STRING("Dom", list[0].ssid);
  TEST_ASSERT_EQUAL_INT8(-45, list[0].rssi);
  TEST_ASSERT_EQUAL_UINT8(2, list[0].aps);
  TEST_ASSERT_TRUE(list[0].secure);
  TEST_ASSERT_EQUAL_STRING("Inna", list[1].ssid);
  TEST_ASSERT_EQUAL_UINT8(1, list[1].aps);
  TEST_ASSERT_FALSE(list[1].secure);
}

// begin() drops the previous fill and makes the map invalid.
void test_begin_clears_previous_fill()
{
  g_map.begin();
  g_map.add(entry("Dom", 1, -60));
  g_map.finish(0);
  g_map.begin();
  TEST_ASSERT_FALSE(g_map.valid());
  TEST_ASSERT_EQUAL_UINT8(0, g_map.count());
}

// The age counts from finish(), also across the 32-bit wrap of the clock.
void test_age_counts_from_finish_across_wrap()
{
  g_map.begin();
  g_map.finish(UINT32_MAX - 99);
  TEST_ASSERT_EQUAL_UINT32(0, g_map.age_ms(UINT32_MAX - 99));
  TEST_ASSERT_EQUAL_UINT32(300, g_map.age_ms(200));
}

// Runs the AP map tests.
// Rows leave hidden entries out and come strongest first, ties by BSSID; secure follows the auth.
void test_rows_sorted_without_hidden()
{
  g_map.begin();
  g_map.add(entry("Dom", 3, -70));
  g_map.add(entry("", 4, -40));
  g_map.add(entry("Kawa", 2, -70, Auth::Open));
  g_map.add(entry("Dom", 1, -50));
  g_map.finish(10);
  ap_map::Row rows[kCap];
  TEST_ASSERT_EQUAL_size_t(3, g_map.rows(rows, kCap));
  TEST_ASSERT_EQUAL_STRING("Dom", rows[0].ssid);
  TEST_ASSERT_EQUAL_UINT8(1, rows[0].bssid[5]);
  TEST_ASSERT_EQUAL_INT8(-50, rows[0].rssi);
  TEST_ASSERT_EQUAL_UINT8(2, rows[0].channel);
  TEST_ASSERT_TRUE(rows[0].secure);
  TEST_ASSERT_EQUAL_STRING("Kawa", rows[1].ssid);
  TEST_ASSERT_FALSE(rows[1].secure);
  TEST_ASSERT_EQUAL_UINT8(3, rows[2].bssid[5]);
}

// A cap smaller than the map keeps the strongest rows.
void test_rows_cap_keeps_strongest()
{
  g_map.begin();
  g_map.add(entry("A", 1, -80));
  g_map.add(entry("B", 2, -50));
  g_map.add(entry("C", 3, -90));
  g_map.add(entry("D", 4, -60));
  g_map.finish(10);
  ap_map::Row rows[2];
  TEST_ASSERT_EQUAL_size_t(2, g_map.rows(rows, 2));
  TEST_ASSERT_EQUAL_STRING("B", rows[0].ssid);
  TEST_ASSERT_EQUAL_STRING("D", rows[1].ssid);
}

// An invalid map (fill not finished) gives no rows.
void test_rows_invalid_map_empty()
{
  g_map.begin();
  g_map.add(entry("A", 1, -80));
  ap_map::Row rows[kCap];
  TEST_ASSERT_EQUAL_size_t(0, g_map.rows(rows, kCap));
}

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_empty_map_is_invalid);
  RUN_TEST(test_fill_keeps_every_bssid);
  RUN_TEST(test_same_bssid_keeps_stronger_reading);
  RUN_TEST(test_full_map_replaces_weakest_with_stronger);
  RUN_TEST(test_full_map_drops_weaker_newcomer);
  RUN_TEST(test_hidden_entry_kept_not_listed);
  RUN_TEST(test_best_picks_strongest_matching_security);
  RUN_TEST(test_best_ignores_other_ssid_and_hidden);
  RUN_TEST(test_best_without_password_takes_open_only);
  RUN_TEST(test_networks_group_by_ssid_with_ap_count);
  RUN_TEST(test_begin_clears_previous_fill);
  RUN_TEST(test_age_counts_from_finish_across_wrap);
  RUN_TEST(test_rows_sorted_without_hidden);
  RUN_TEST(test_rows_cap_keeps_strongest);
  RUN_TEST(test_rows_invalid_map_empty);
  return UNITY_END();
}
