// Tests of lib/core/psram_health: the low-PSRAM threshold (strictly below, never without PSRAM) and the one boot
// report (after the start and the delay, at the latest at the deadline, never twice).

#include <unity.h>

#include "psram_health.h"

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Below the threshold is low, at it is not; a board without PSRAM is never low.
void test_is_low_threshold()
{
  constexpr std::size_t kT = 256u * 1024u;
  TEST_ASSERT_TRUE(psram_health::is_low(4718592u, 8400u, kT));
  TEST_ASSERT_TRUE(psram_health::is_low(4718592u, kT - 1, kT));
  TEST_ASSERT_FALSE(psram_health::is_low(4718592u, kT, kT));
  TEST_ASSERT_FALSE(psram_health::is_low(4718592u, 900000u, kT));
  TEST_ASSERT_FALSE(psram_health::is_low(0u, 0u, kT));
}

// The report waits for the start and the delay, comes once, and comes at the deadline without the start.
void test_should_report_once()
{
  bool reported = false;
  TEST_ASSERT_FALSE(psram_health::should_report(reported, false, 20000, 15000, 60000));
  TEST_ASSERT_FALSE(psram_health::should_report(reported, true, 14999, 15000, 60000));
  TEST_ASSERT_TRUE(psram_health::should_report(reported, true, 15000, 15000, 60000));
  TEST_ASSERT_TRUE(reported);
  TEST_ASSERT_FALSE(psram_health::should_report(reported, true, 16000, 15000, 60000));
  bool late = false;
  TEST_ASSERT_FALSE(psram_health::should_report(late, false, 59999, 15000, 60000));
  TEST_ASSERT_TRUE(psram_health::should_report(late, false, 60000, 15000, 60000));
  TEST_ASSERT_FALSE(psram_health::should_report(late, false, 70000, 15000, 60000));
}

// A boot stage is logged once: not before it is reached, once when reached, never again; stages are independent,
// stage 32 is out of range.
void test_stage_once()
{
  psram_health::StageOnce s;
  TEST_ASSERT_FALSE(s.due(3, false));
  TEST_ASSERT_FALSE(s.done(3));
  TEST_ASSERT_TRUE(s.due(3, true));
  TEST_ASSERT_TRUE(s.done(3));
  TEST_ASSERT_FALSE(s.due(3, true));
  TEST_ASSERT_TRUE(s.due(31, true));
  TEST_ASSERT_FALSE(s.due(32, true));
  TEST_ASSERT_FALSE(s.done(32));
  TEST_ASSERT_TRUE(s.due(0, true));
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_is_low_threshold);
  RUN_TEST(test_should_report_once);
  RUN_TEST(test_stage_once);
  return UNITY_END();
}
