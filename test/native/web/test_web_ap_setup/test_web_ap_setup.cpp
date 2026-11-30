// Tests of lib/web/web_ap_setup: the offer of the Wi-Fi setup wizard (apSetup) at every input.
// Run: pio test -e native -f native/web/test_web_ap_setup

#include <unity.h>

#include "web_ap_setup.h"

using ap_setup::Offer;

namespace
{

// The offered case: on the AP, Wi-Fi board, Wi-Fi uplink without an address, no trial.
Offer base()
{
  Offer o;
  o.on_ap = true;
  o.board_wifi = true;
  o.uplink_wifi_or_none = true;
  return o;
}

} // namespace

// Nothing to reset: every test builds its own input.
void setUp()
{
}

// Nothing to clean up.
void tearDown()
{
}

// On the AP of a Wi-Fi board without an uplink address: offered.
void test_offered_without_uplink()
{
  TEST_ASSERT_TRUE(ap_setup::offered(base()));
}

// A request from the LAN: not offered.
void test_not_on_ap()
{
  Offer o = base();
  o.on_ap = false;
  TEST_ASSERT_FALSE(ap_setup::offered(o));
}

// A board whose station cannot be the uplink: not offered.
void test_board_without_wifi_uplink()
{
  Offer o = base();
  o.board_wifi = false;
  TEST_ASSERT_FALSE(ap_setup::offered(o));
}

// Ethernet decided as the uplink: not offered.
void test_ethernet_uplink()
{
  Offer o = base();
  o.uplink_wifi_or_none = false;
  TEST_ASSERT_FALSE(ap_setup::offered(o));
}

// The uplink up and no trial: not offered.
void test_uplink_up_no_trial()
{
  Offer o = base();
  o.uplink_up = true;
  TEST_ASSERT_FALSE(ap_setup::offered(o));
}

// The uplink up by a running trial: offered, the page shows its result.
void test_uplink_up_with_trial()
{
  Offer o = base();
  o.uplink_up = true;
  o.trial_running = true;
  TEST_ASSERT_TRUE(ap_setup::offered(o));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_offered_without_uplink);
  RUN_TEST(test_not_on_ap);
  RUN_TEST(test_board_without_wifi_uplink);
  RUN_TEST(test_ethernet_uplink);
  RUN_TEST(test_uplink_up_no_trial);
  RUN_TEST(test_uplink_up_with_trial);
  return UNITY_END();
}
