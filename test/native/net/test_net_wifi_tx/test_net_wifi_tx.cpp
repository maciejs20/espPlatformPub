// Tests of lib/net/net_wifi_tx: the Wi-Fi transmit power limit for the radio and the change-only tracker.
// Run: pio test -e native -f native/net/test_net_wifi_tx (in platform/)

#include <unity.h>

#include "net_wifi_tx.h"

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// Request range: 0 (auto) and 8..84 valid; 7, 85 and negative refused.
void test_valid_request_boundaries()
{
  TEST_ASSERT_TRUE(net_tx::valid_request(0));
  TEST_ASSERT_FALSE(net_tx::valid_request(7));
  TEST_ASSERT_TRUE(net_tx::valid_request(8));
  TEST_ASSERT_TRUE(net_tx::valid_request(84));
  TEST_ASSERT_FALSE(net_tx::valid_request(85));
  TEST_ASSERT_FALSE(net_tx::valid_request(-1));
}

// Auto request: the baseline, 0 while it is unknown; the AP does not change that.
void test_wanted_auto()
{
  TEST_ASSERT_EQUAL_INT8(0, net_tx::wanted(0, false, 0));
  TEST_ASSERT_EQUAL_INT8(0, net_tx::wanted(0, true, 0));
  TEST_ASSERT_EQUAL_INT8(80, net_tx::wanted(0, false, 80));
  TEST_ASSERT_EQUAL_INT8(80, net_tx::wanted(0, true, 80));
}

// A limit: the limit without the AP, the baseline with the AP (0 while the baseline is unknown).
void test_wanted_limit()
{
  TEST_ASSERT_EQUAL_INT8(34, net_tx::wanted(34, false, 0));
  TEST_ASSERT_EQUAL_INT8(34, net_tx::wanted(34, false, 80));
  TEST_ASSERT_EQUAL_INT8(0, net_tx::wanted(34, true, 0));
  TEST_ASSERT_EQUAL_INT8(80, net_tx::wanted(34, true, 80));
}

// Start state: nothing applied, never a call for 0.
void test_tracker_start()
{
  const net_tx::TxTracker t;
  TEST_ASSERT_EQUAL_INT8(0, t.applied());
  TEST_ASSERT_FALSE(t.needs_apply(0));
  TEST_ASSERT_TRUE(t.needs_apply(34));
}

// Only on change: the second call for the same limit needs no apply.
void test_tracker_only_on_change()
{
  net_tx::TxTracker t;
  TEST_ASSERT_TRUE(t.on_applied(34));
  TEST_ASSERT_FALSE(t.needs_apply(34));
  TEST_ASSERT_FALSE(t.on_applied(34));
  TEST_ASSERT_TRUE(t.needs_apply(80));
}

// Interface restart: the same limit is applied again, and only once.
void test_tracker_restart_reapplies()
{
  net_tx::TxTracker t;
  t.on_applied(34);
  t.on_interface_restart();
  TEST_ASSERT_TRUE(t.needs_apply(34));
  TEST_ASSERT_FALSE(t.needs_apply(0));
  TEST_ASSERT_FALSE(t.on_applied(34));
  TEST_ASSERT_FALSE(t.needs_apply(34));
}

// Failure: reported once, not retried for the same limit, retried after a change or a restart.
void test_tracker_failure_once()
{
  net_tx::TxTracker t;
  TEST_ASSERT_TRUE(t.on_failed(34));
  TEST_ASSERT_FALSE(t.needs_apply(34));
  TEST_ASSERT_FALSE(t.on_failed(34));
  TEST_ASSERT_EQUAL_INT8(0, t.applied());
  TEST_ASSERT_TRUE(t.needs_apply(20));
  t.on_interface_restart();
  TEST_ASSERT_TRUE(t.needs_apply(34));
}

// Runs every test of this file.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_valid_request_boundaries);
  RUN_TEST(test_wanted_auto);
  RUN_TEST(test_wanted_limit);
  RUN_TEST(test_tracker_start);
  RUN_TEST(test_tracker_only_on_change);
  RUN_TEST(test_tracker_restart_reapplies);
  RUN_TEST(test_tracker_failure_once);
  return UNITY_END();
}
