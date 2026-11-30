// Native tests of lib/core/core_retry_gate (retry_gate::RetryGate: first try at once, then one per interval).
// Run: pio test -e native -f native/core/test_retry_gate

#include <unity.h>

#include "retry_gate.h"

#include <cstdint>

namespace
{

constexpr uint32_t kInterval = 1000;

} // namespace

// Nothing to reset: every test makes its own gate.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// A fresh gate allows a try at once.
void test_first_try_due_at_once()
{
  const retry_gate::RetryGate g(kInterval);
  TEST_ASSERT_TRUE(g.due(0));
  TEST_ASSERT_TRUE(g.due(12345));
}

// After a try the next one is due exactly one interval later (below, at, above).
void test_next_try_after_interval()
{
  retry_gate::RetryGate g(kInterval);
  g.mark(500);
  TEST_ASSERT_FALSE(g.due(500));
  TEST_ASSERT_FALSE(g.due(500 + kInterval - 1));
  TEST_ASSERT_TRUE(g.due(500 + kInterval));
  TEST_ASSERT_TRUE(g.due(500 + kInterval + 1));
}

// The interval counts across the wrap of the millisecond clock.
void test_interval_across_clock_wrap()
{
  retry_gate::RetryGate g(kInterval);
  g.mark(UINT32_MAX - 100);
  TEST_ASSERT_FALSE(g.due(500));
  TEST_ASSERT_TRUE(g.due(kInterval - 101));
}

// A reset makes the next try due at once again; a second mark restarts the interval.
void test_reset_and_second_mark()
{
  retry_gate::RetryGate g(kInterval);
  g.mark(0);
  g.reset();
  TEST_ASSERT_TRUE(g.due(1));
  g.mark(1);
  TEST_ASSERT_FALSE(g.due(2));
  TEST_ASSERT_TRUE(g.due(1 + kInterval));
}

// Unity entry point.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_first_try_due_at_once);
  RUN_TEST(test_next_try_after_interval);
  RUN_TEST(test_interval_across_clock_wrap);
  RUN_TEST(test_reset_and_second_mark);
  return UNITY_END();
}
