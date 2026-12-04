// Tests of lib/net/net_wifi_roam, run-time switches (since 0.62.0): the roaming switch of the Roamer, when roaming is
// allowed and when a connect asks for 802.11r fast transition.
// Run: pio test -e native -f native/net/test_net_wifi_roam_switch

#include <unity.h>

#include "net_wifi_roam.h"

namespace
{

constexpr wifi_roam::RoamPolicy kOn{true, -70, 30000, 300000, 0};
constexpr wifi_roam::RoamPolicy kOff{false, -70, 30000, 300000, 0};

} // namespace

// Fresh state per test: every test builds its own objects.
void setUp()
{
}

// Nothing to clean up.
void tearDown()
{
}

// The switch starts at the policy value.
void test_enabled_starts_at_policy()
{
  const wifi_roam::Roamer on(kOn);
  const wifi_roam::Roamer off(kOff);
  TEST_ASSERT_TRUE(on.enabled());
  TEST_ASSERT_FALSE(off.enabled());
}

// Switched off: no scan and the weak period ends at once.
void test_switch_off_stops_scans_and_weak()
{
  wifi_roam::Roamer m(kOn);
  m.want_scan(0, true, -90, false);
  TEST_ASSERT_TRUE(m.weak());
  m.set_enabled(false);
  TEST_ASSERT_FALSE(m.enabled());
  TEST_ASSERT_FALSE(m.weak());
  TEST_ASSERT_FALSE(m.want_scan(40000, true, -90, false));
}

// Switched on at run time: a weak connection scans after the hold, as with the policy on.
void test_switch_on_scans_after_hold()
{
  wifi_roam::Roamer m(kOff);
  TEST_ASSERT_FALSE(m.want_scan(0, true, -90, false));
  m.set_enabled(true);
  TEST_ASSERT_FALSE(m.want_scan(1000, true, -90, false));
  TEST_ASSERT_FALSE(m.want_scan(30999, true, -90, false));
  TEST_ASSERT_TRUE(m.want_scan(31000, true, -90, false));
}

// Switched on twice: the second call keeps the running weak period.
void test_switch_on_twice_keeps_weak()
{
  wifi_roam::Roamer m(kOn);
  m.want_scan(0, true, -90, false);
  m.set_enabled(true);
  TEST_ASSERT_TRUE(m.weak());
  TEST_ASSERT_TRUE(m.want_scan(30000, true, -90, false));
}

// Roaming needs both the wish and the reconnect by scan.
void test_roaming_allowed_table()
{
  TEST_ASSERT_TRUE(wifi_roam::roaming_allowed(true, true));
  TEST_ASSERT_FALSE(wifi_roam::roaming_allowed(true, false));
  TEST_ASSERT_FALSE(wifi_roam::roaming_allowed(false, true));
  TEST_ASSERT_FALSE(wifi_roam::roaming_allowed(false, false));
}

// Fast transition only with all four conditions; each one missing turns it off.
void test_fast_transition_table()
{
  TEST_ASSERT_TRUE(wifi_roam::fast_transition_for_connect(true, true, true, true));
  TEST_ASSERT_FALSE(wifi_roam::fast_transition_for_connect(false, true, true, true));
  TEST_ASSERT_FALSE(wifi_roam::fast_transition_for_connect(true, false, true, true));
  TEST_ASSERT_FALSE(wifi_roam::fast_transition_for_connect(true, true, false, true));
  TEST_ASSERT_FALSE(wifi_roam::fast_transition_for_connect(true, true, true, false));
}

// Runs every test of the suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_enabled_starts_at_policy);
  RUN_TEST(test_switch_off_stops_scans_and_weak);
  RUN_TEST(test_switch_on_scans_after_hold);
  RUN_TEST(test_switch_on_twice_keeps_weak);
  RUN_TEST(test_roaming_allowed_table);
  RUN_TEST(test_fast_transition_table);
  return UNITY_END();
}
