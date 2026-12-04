// Tests of lib/net/net_wifi_ps: the Wi-Fi power save mode for the radio and the change-only tracker.
// Run: pio test -e native -f native/net/test_net_wifi_ps

#include <unity.h>

#include "net_wifi_ps.h"

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// Power save wanted, no AP: modem sleep.
void test_wifi_ps_wanted_without_ap()
{
  TEST_ASSERT_TRUE(power::wifi_ps_mode(true, false) == power::WifiPsMode::MinModem);
}

// Power save wanted, AP active: the AP keeps the radio awake.
void test_wifi_ps_wanted_with_ap()
{
  TEST_ASSERT_TRUE(power::wifi_ps_mode(true, true) == power::WifiPsMode::None);
}

// Power save not wanted, no AP: radio awake.
void test_wifi_ps_not_wanted_without_ap()
{
  TEST_ASSERT_TRUE(power::wifi_ps_mode(false, false) == power::WifiPsMode::None);
}

// Power save not wanted, AP active: radio awake.
void test_wifi_ps_not_wanted_with_ap()
{
  TEST_ASSERT_TRUE(power::wifi_ps_mode(false, true) == power::WifiPsMode::None);
}

// Start state: no power save applied and nothing to call for None.
void test_wifi_ps_tracker_starts_without_power_save()
{
  const power::WifiPsTracker t;
  TEST_ASSERT_TRUE(t.applied() == power::WifiPsMode::None);
  TEST_ASSERT_FALSE(t.needs_apply(power::WifiPsMode::None));
  TEST_ASSERT_TRUE(t.needs_apply(power::WifiPsMode::MinModem));
}

// Only on change: after a successful call the same mode needs no call and on_applied reports a change
// once; going back is a change again.
void test_wifi_ps_tracker_only_on_change()
{
  power::WifiPsTracker t;
  TEST_ASSERT_TRUE(t.on_applied(power::WifiPsMode::MinModem));
  TEST_ASSERT_TRUE(t.applied() == power::WifiPsMode::MinModem);
  TEST_ASSERT_FALSE(t.needs_apply(power::WifiPsMode::MinModem));
  TEST_ASSERT_TRUE(t.needs_apply(power::WifiPsMode::None));
  TEST_ASSERT_TRUE(t.on_applied(power::WifiPsMode::None));
  TEST_ASSERT_FALSE(t.needs_apply(power::WifiPsMode::None));
}

// A failure keeps the applied mode, is reported once, is not retried for the same mode and a new
// wanted mode is tried at once.
void test_wifi_ps_tracker_failure_once()
{
  power::WifiPsTracker t;
  TEST_ASSERT_TRUE(t.on_failed(power::WifiPsMode::MinModem));
  TEST_ASSERT_TRUE(t.applied() == power::WifiPsMode::None);
  TEST_ASSERT_FALSE(t.needs_apply(power::WifiPsMode::MinModem));
  TEST_ASSERT_FALSE(t.needs_apply(power::WifiPsMode::None));
  TEST_ASSERT_FALSE(t.on_failed(power::WifiPsMode::MinModem));
  t.on_applied(power::WifiPsMode::MinModem);
  TEST_ASSERT_TRUE(t.on_failed(power::WifiPsMode::None));
  TEST_ASSERT_TRUE(t.applied() == power::WifiPsMode::MinModem);
  TEST_ASSERT_TRUE(t.needs_apply(power::WifiPsMode::MinModem) == false);
}

// Interface restart: the wanted mode is applied again (also the one in effect, also after a failure);
// on_applied with the same mode is not a change (no second log).
void test_wifi_ps_tracker_reapply_after_restart()
{
  power::WifiPsTracker t;
  t.on_applied(power::WifiPsMode::MinModem);
  t.on_interface_restart();
  TEST_ASSERT_TRUE(t.needs_apply(power::WifiPsMode::MinModem));
  TEST_ASSERT_FALSE(t.on_applied(power::WifiPsMode::MinModem));
  TEST_ASSERT_FALSE(t.needs_apply(power::WifiPsMode::MinModem));
  t.on_failed(power::WifiPsMode::None);
  TEST_ASSERT_FALSE(t.needs_apply(power::WifiPsMode::None));
  t.on_interface_restart();
  TEST_ASSERT_TRUE(t.needs_apply(power::WifiPsMode::None));
  TEST_ASSERT_TRUE(t.on_failed(power::WifiPsMode::None));
}

// Modem sleep is wanted by the request, by light sleep, or both (since 0.62.0).
void test_modem_sleep_wanted_table()
{
  TEST_ASSERT_FALSE(power::modem_sleep_wanted(false, false));
  TEST_ASSERT_TRUE(power::modem_sleep_wanted(true, false));
  TEST_ASSERT_TRUE(power::modem_sleep_wanted(false, true));
  TEST_ASSERT_TRUE(power::modem_sleep_wanted(true, true));
}

// Runs the tests of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_wifi_ps_wanted_without_ap);
  RUN_TEST(test_wifi_ps_wanted_with_ap);
  RUN_TEST(test_wifi_ps_not_wanted_without_ap);
  RUN_TEST(test_wifi_ps_not_wanted_with_ap);
  RUN_TEST(test_wifi_ps_tracker_starts_without_power_save);
  RUN_TEST(test_wifi_ps_tracker_only_on_change);
  RUN_TEST(test_wifi_ps_tracker_failure_once);
  RUN_TEST(test_wifi_ps_tracker_reapply_after_restart);
  RUN_TEST(test_modem_sleep_wanted_table);
  return UNITY_END();
}
