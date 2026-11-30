// Native tests of lib/core/crash_escalation: the retry of parts switched off by the crash escalation (retry_in_ms,
// retry_due) and that a restart of class Other is not counted as a crash.
// Run: pio test -e native -f native/core/test_crash_retry

#include <unity.h>

#include <cstdint>

#include "crash_escalation.h"

using namespace crash_escalation;

namespace
{

// Part 2, web off 4, safe mode 4, Rescue 8 crashes or 6 fault restarts.
constexpr Thresholds kT{2, 4, 4, 8, 6};
constexpr std::uint32_t kDelay = 1800000;

// Decision after `n` crashes of subsystem `s`.
Decision after_crashes(std::uint8_t n, Subsystem s = Subsystem::Unknown)
{
  Counters c;
  for (std::uint8_t i = 0; i < n; ++i)
  {
    record(c, BootKind::Crash, s);
  }
  return decide(c, kT);
}

// Checks the retry before, at and after the delay for a decision that left something out.
void check_pending(const Decision &d)
{
  TEST_ASSERT_EQUAL_UINT32(kDelay, retry_in_ms(d, 0, kDelay));
  TEST_ASSERT_EQUAL_UINT32(1, retry_in_ms(d, kDelay - 1, kDelay));
  TEST_ASSERT_FALSE(retry_due(d, kDelay - 1, kDelay));
  TEST_ASSERT_EQUAL_UINT32(1, retry_in_ms(d, kDelay, kDelay));
  TEST_ASSERT_TRUE(retry_due(d, kDelay, kDelay));
  TEST_ASSERT_EQUAL_UINT32(1, retry_in_ms(d, kDelay + 1, kDelay));
  TEST_ASSERT_TRUE(retry_due(d, kDelay + 1, kDelay));
}

} // namespace

// Nothing to reset: every test builds its own counters.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// A Normal decision has no retry pending, at any uptime.
void test_normal_no_retry()
{
  const Decision d = after_crashes(0);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(Level::Normal), static_cast<std::uint8_t>(d.level));
  TEST_ASSERT_EQUAL_UINT32(0, retry_in_ms(d, 0, kDelay));
  TEST_ASSERT_FALSE(retry_due(d, 0, kDelay));
  TEST_ASSERT_EQUAL_UINT32(0, retry_in_ms(d, kDelay + 1, kDelay));
  TEST_ASSERT_FALSE(retry_due(d, kDelay + 1, kDelay));
}

// Limited (web Minimal after two web crashes): retry pending, due at the delay.
void test_limited_retry()
{
  const Decision d = after_crashes(2, Subsystem::Web);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(Level::Limited), static_cast<std::uint8_t>(d.level));
  check_pending(d);
}

// Rescue: the retry is pending and due at the delay like any other level.
void test_rescue_retry()
{
  const Decision d = after_crashes(8);
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(Level::Rescue), static_cast<std::uint8_t>(d.level));
  check_pending(d);
}

// A restart of class Other (the retry restart) counts against no subsystem, so it is a clean boot: no counter rises.
void test_other_restart_not_counted()
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(Subsystem::Count),
                          static_cast<std::uint8_t>(subsystem_of_restart(Restart::Other)));
  Counters c;
  record(c, BootKind::Clean, subsystem_of_restart(Restart::Other));
  TEST_ASSERT_TRUE(is_clear(c));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_normal_no_retry);
  RUN_TEST(test_limited_retry);
  RUN_TEST(test_rescue_retry);
  RUN_TEST(test_other_restart_not_counted);
  return UNITY_END();
}
