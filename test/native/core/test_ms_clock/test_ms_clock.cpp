// Tests of lib/core/core_ms_clock: deadlines and ages below, at and above the deadline, across the 32-bit wrap and at
// the 2^31 - 1 ms limit.
// Run: pio test -e native -f native/core/test_ms_clock
#include <ms_clock.h>
#include <unity.h>

// No state to reset.
void setUp()
{
}

// Nothing to release.
void tearDown()
{
}

// One ms before the deadline is not reached; at and after it is.
void test_reached_boundaries()
{
  TEST_ASSERT_FALSE(ms_clock::reached(999, 1000));
  TEST_ASSERT_TRUE(ms_clock::reached(1000, 1000));
  TEST_ASSERT_TRUE(ms_clock::reached(1001, 1000));
}

// A deadline past the wrap is judged right on both sides of it.
void test_reached_across_wrap()
{
  TEST_ASSERT_FALSE(ms_clock::reached(0xFFFFFFF0u, 5));
  TEST_ASSERT_TRUE(ms_clock::reached(5, 5));
  TEST_ASSERT_TRUE(ms_clock::reached(6, 0xFFFFFFF0u));
}

// At kMaxSpanMs past the deadline it is reached; one ms more turns the sign (the documented limit).
void test_reached_limit()
{
  TEST_ASSERT_TRUE(ms_clock::reached(ms_clock::kMaxSpanMs, 0));
  TEST_ASSERT_FALSE(ms_clock::reached(ms_clock::kMaxSpanMs + 1u, 0));
}

// Ages: positive, zero, negative and across the wrap.
void test_elapsed()
{
  TEST_ASSERT_EQUAL_INT32(10, ms_clock::elapsed(110, 100));
  TEST_ASSERT_EQUAL_INT32(0, ms_clock::elapsed(100, 100));
  TEST_ASSERT_EQUAL_INT32(-1, ms_clock::elapsed(99, 100));
  TEST_ASSERT_EQUAL_INT32(21, ms_clock::elapsed(5, 0xFFFFFFF0u));
}

// Usable in constant expressions.
void test_constexpr()
{
  static_assert(ms_clock::reached(1, 1));
  static_assert(ms_clock::elapsed(3, 1) == 2);
  TEST_PASS();
}

// Runs every case.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_reached_boundaries);
  RUN_TEST(test_reached_across_wrap);
  RUN_TEST(test_reached_limit);
  RUN_TEST(test_elapsed);
  RUN_TEST(test_constexpr);
  return UNITY_END();
}
