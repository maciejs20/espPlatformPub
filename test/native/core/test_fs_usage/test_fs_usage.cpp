// Tests of lib/core/fs_usage: when the cached LittleFS usage figure is walked again (Z-752) – no figure, asked for
// below, at and above the maximum age, not asked for, across the clock wrap – and the age of the figure.

#include <unity.h>

#include "fs_usage.h"

namespace
{

// Maximum age used by the tests (the firmware value is cfg::kFsUsageMaxAgeMs).
constexpr std::uint32_t kMaxAge = 30000;

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Without a figure the walk is due at once, asked for or not.
void test_due_without_figure()
{
  fs_usage::CacheState s;
  TEST_ASSERT_TRUE(fs_usage::refresh_due(s, 0, kMaxAge));
  s.requested = true;
  TEST_ASSERT_TRUE(fs_usage::refresh_due(s, 5, kMaxAge));
}

// Asked for: due only once the figure is at least the maximum age old (below, at, above).
void test_due_when_asked_and_old()
{
  fs_usage::CacheState s{true, true, 1000};
  TEST_ASSERT_FALSE(fs_usage::refresh_due(s, 1000 + kMaxAge - 1, kMaxAge));
  TEST_ASSERT_TRUE(fs_usage::refresh_due(s, 1000 + kMaxAge, kMaxAge));
  TEST_ASSERT_TRUE(fs_usage::refresh_due(s, 1000 + kMaxAge + 1, kMaxAge));
}

// Not asked for: never due, however old the figure is.
void test_not_due_without_reader()
{
  const fs_usage::CacheState s{true, false, 1000};
  TEST_ASSERT_FALSE(fs_usage::refresh_due(s, 1000 + kMaxAge, kMaxAge));
  TEST_ASSERT_FALSE(fs_usage::refresh_due(s, 1000 + 100 * kMaxAge, kMaxAge));
}

// A walk just before the 32-bit clock wraps: the age counts across the wrap.
void test_due_across_clock_wrap()
{
  const fs_usage::CacheState s{true, true, UINT32_MAX - 999};
  TEST_ASSERT_FALSE(fs_usage::refresh_due(s, kMaxAge - 1001, kMaxAge));
  TEST_ASSERT_TRUE(fs_usage::refresh_due(s, kMaxAge - 1000, kMaxAge));
  TEST_ASSERT_EQUAL_UINT32(29, fs_usage::age_s(s, kMaxAge - 1001));
}

// Age in whole seconds (truncated), 0 without a figure.
void test_age_seconds()
{
  fs_usage::CacheState s;
  TEST_ASSERT_EQUAL_UINT32(0, fs_usage::age_s(s, 123456));
  s = fs_usage::CacheState{true, false, 2000};
  TEST_ASSERT_EQUAL_UINT32(0, fs_usage::age_s(s, 2999));
  TEST_ASSERT_EQUAL_UINT32(1, fs_usage::age_s(s, 3000));
  TEST_ASSERT_EQUAL_UINT32(30, fs_usage::age_s(s, 32999));
}

// Unity entry point.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_due_without_figure);
  RUN_TEST(test_due_when_asked_and_old);
  RUN_TEST(test_not_due_without_reader);
  RUN_TEST(test_due_across_clock_wrap);
  RUN_TEST(test_age_seconds);
  return UNITY_END();
}
