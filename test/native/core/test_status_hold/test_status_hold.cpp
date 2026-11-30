// Tests of lib/core/status_hold: a status read without the lock never replaces the last good value (Z-152).

#include <unity.h>

#include <cstdint>

#include "status_hold.h"

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Snapshot-like struct with a flag that an empty copy would clear.
struct Snap
{
  bool lua_loaded = false;
  std::uint32_t sn = 0;
};

// A successful read gives the fresh value, a failed one the last value.
void test_pick_keeps_last_on_failed_read()
{
  const Snap last{true, 7};
  const Snap empty{};
  TEST_ASSERT_TRUE(status_hold::pick(false, empty, last).lua_loaded);
  TEST_ASSERT_EQUAL_UINT32(7, status_hold::pick(false, empty, last).sn);
  TEST_ASSERT_FALSE(status_hold::pick(true, empty, last).lua_loaded);
}

// Held starts unknown with a value-initialised value.
void test_held_starts_unknown()
{
  const status_hold::Held<Snap> held;
  TEST_ASSERT_FALSE(held.known());
  TEST_ASSERT_FALSE(held.value().lua_loaded);
  TEST_ASSERT_EQUAL_UINT32(0, held.value().sn);
}

// A failed read before the first good one keeps it unknown.
void test_held_failed_first_read_stays_unknown()
{
  status_hold::Held<Snap> held;
  held.update(false, Snap{true, 3});
  TEST_ASSERT_FALSE(held.known());
  TEST_ASSERT_FALSE(held.value().lua_loaded);
}

// Good read, then a failed read with an empty copy: the good value stays; the next good read replaces it.
void test_held_keeps_value_across_failed_read()
{
  status_hold::Held<Snap> held;
  held.update(true, Snap{true, 5});
  const Snap &after_fail = held.update(false, Snap{});
  TEST_ASSERT_TRUE(held.known());
  TEST_ASSERT_TRUE(after_fail.lua_loaded);
  TEST_ASSERT_EQUAL_UINT32(5, after_fail.sn);
  held.update(true, Snap{false, 6});
  TEST_ASSERT_FALSE(held.value().lua_loaded);
  TEST_ASSERT_EQUAL_UINT32(6, held.value().sn);
}

// Runs the tests.
// lua_reloaded: first load, steady state, fast reload by the counter, unload, counter change while unloaded.
void test_lua_reloaded()
{
  TEST_ASSERT_TRUE(status_hold::lua_reloaded(true, 1, false, 0));
  TEST_ASSERT_FALSE(status_hold::lua_reloaded(true, 1, true, 1));
  TEST_ASSERT_TRUE(status_hold::lua_reloaded(true, 2, true, 1));
  TEST_ASSERT_FALSE(status_hold::lua_reloaded(false, 1, true, 1));
  TEST_ASSERT_FALSE(status_hold::lua_reloaded(false, 2, false, 1));
}

// Test runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_pick_keeps_last_on_failed_read);
  RUN_TEST(test_held_starts_unknown);
  RUN_TEST(test_held_failed_first_read_stays_unknown);
  RUN_TEST(test_held_keeps_value_across_failed_read);
  RUN_TEST(test_lua_reloaded);
  return UNITY_END();
}
