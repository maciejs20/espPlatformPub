// Native tests of lib/core/crash_escalation with the shortest lists a product may have (fixture/lib/crash_parts): empty
// safe mode and fault restart lists, one optional part.
// Run: pio test -e native -f native/core/test_crash_parts_fixture

#include <unity.h>

#include <cstdint>

#include "crash_escalation.h"

using namespace crash_escalation;

namespace
{

// Part 2, web off 4, safe mode 4, Rescue 8 crashes or 6 fault restarts.
constexpr Thresholds kT{2, 4, 4, 8, 6};

// Counters with `n` crashes of subsystem `s`.
Counters crashes_of(Subsystem s, std::uint8_t n)
{
  Counters c;
  for (std::uint8_t i = 0; i < n; ++i)
  {
    record(c, BootKind::Crash, s);
  }
  return c;
}

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Task names of the list map to their subsystem; other names to Unknown.
void test_tasks_of_the_list()
{
  TEST_ASSERT_EQUAL(Subsystem::Web, subsystem_of_task("httpd", false));
  TEST_ASSERT_EQUAL(Subsystem::Net, subsystem_of_task("portal", false));
  TEST_ASSERT_EQUAL(Subsystem::Boot, subsystem_of_task("loopTask", true));
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_task("other", false));
}

// With an empty fault restart list only HeapLow counts.
void test_fault_restarts_of_an_empty_list()
{
  TEST_ASSERT_EQUAL(Subsystem::Unknown, subsystem_of_restart(Restart::HeapLow));
  TEST_ASSERT_EQUAL(Subsystem::Count, subsystem_of_restart(Restart::User));
}

// Below, at and above the part threshold: the optional part stays, then is left out.
void test_optional_part_threshold()
{
  TEST_ASSERT_FALSE(decide(crashes_of(Subsystem::App, 1), kT).disabled(Subsystem::App));
  TEST_ASSERT_TRUE(decide(crashes_of(Subsystem::App, 2), kT).disabled(Subsystem::App));
  TEST_ASSERT_TRUE(decide(crashes_of(Subsystem::App, 3), kT).disabled(Subsystem::App));
}

// A crash of a part that is not optional leaves no part out at the part threshold.
void test_required_part_is_not_left_out()
{
  TEST_ASSERT_EQUAL_UINT8(0, decide(crashes_of(Subsystem::Net, 2), kT).disabled_mask);
}

// The routes of the list stay in the minimal web mode; another one does not.
void test_minimal_routes_of_the_list()
{
  TEST_ASSERT_TRUE(web_route_allowed(WebMode::Minimal, "/api/ota"));
  TEST_ASSERT_FALSE(web_route_allowed(WebMode::Minimal, "/api/other"));
}

// The shared login routes stay in the minimal web mode beside the product's list; the password change does not.
void test_minimal_keeps_login_routes()
{
  TEST_ASSERT_TRUE(web_route_allowed(WebMode::Minimal, "/api/auth"));
  TEST_ASSERT_TRUE(web_route_allowed(WebMode::Minimal, "/api/setup"));
  TEST_ASSERT_TRUE(web_route_allowed(WebMode::Minimal, "/api/login"));
  TEST_ASSERT_TRUE(web_route_allowed(WebMode::Minimal, "/api/logout"));
  TEST_ASSERT_FALSE(web_route_allowed(WebMode::Minimal, "/api/password"));
  TEST_ASSERT_FALSE(web_route_allowed(WebMode::Off, "/api/login"));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_tasks_of_the_list);
  RUN_TEST(test_fault_restarts_of_an_empty_list);
  RUN_TEST(test_optional_part_threshold);
  RUN_TEST(test_required_part_is_not_left_out);
  RUN_TEST(test_minimal_routes_of_the_list);
  RUN_TEST(test_minimal_keeps_login_routes);
  return UNITY_END();
}
