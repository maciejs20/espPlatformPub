// Native tests of lib/core/core_flash_route (flash_route::route) and board_model::flash_proxy of lib/core/board_base.
// Run: pio test -e native -f native/core/test_flash_route

#include <unity.h>

#include "board_base.h"
#include "flash_route.h"

namespace
{

using flash_route::Context;
using flash_route::Route;

// A caller on a PSRAM stack of a proxy board that can block, with the I/O task running: the Proxy case.
constexpr Context proxy_case()
{
  return Context{true, true, false, false, true};
}

} // namespace

// Nothing to reset: every test builds its own context.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// A board without the proxy calls flash directly whatever the caller's context.
void test_no_proxy_board_is_direct()
{
  Context c = proxy_case();
  c.proxy_board = false;
  TEST_ASSERT_EQUAL(static_cast<int>(Route::Direct), static_cast<int>(flash_route::route(c)));
  c.in_isr = true;
  c.server_running = false;
  TEST_ASSERT_EQUAL(static_cast<int>(Route::Direct), static_cast<int>(flash_route::route(c)));
}

// A caller on an internal stack calls flash directly on a proxy board, also before the I/O task runs.
void test_internal_stack_is_direct()
{
  Context c = proxy_case();
  c.stack_external = false;
  TEST_ASSERT_EQUAL(static_cast<int>(Route::Direct), static_cast<int>(flash_route::route(c)));
  c.server_running = false;
  TEST_ASSERT_EQUAL(static_cast<int>(Route::Direct), static_cast<int>(flash_route::route(c)));
}

// A caller on a PSRAM stack that can block goes through the I/O task.
void test_psram_stack_is_proxied()
{
  TEST_ASSERT_EQUAL(static_cast<int>(Route::Proxy), static_cast<int>(flash_route::route(proxy_case())));
}

// A caller on a PSRAM stack in an interrupt is refused.
void test_isr_is_refused()
{
  Context c = proxy_case();
  c.in_isr = true;
  TEST_ASSERT_EQUAL(static_cast<int>(Route::Refuse), static_cast<int>(flash_route::route(c)));
}

// A caller on a PSRAM stack that cannot yield (critical section, scheduler stopped) is refused.
void test_no_yield_is_refused()
{
  Context c = proxy_case();
  c.no_yield = true;
  TEST_ASSERT_EQUAL(static_cast<int>(Route::Refuse), static_cast<int>(flash_route::route(c)));
}

// A caller on a PSRAM stack before the I/O task runs is refused.
void test_server_not_running_is_refused()
{
  Context c = proxy_case();
  c.server_running = false;
  TEST_ASSERT_EQUAL(static_cast<int>(Route::Refuse), static_cast<int>(flash_route::route(c)));
}

// Only a plain ESP32 with a PSRAM stack needs the proxy.
void test_flash_proxy_by_chip_and_stacks()
{
  TEST_ASSERT_TRUE(board_model::flash_proxy(board_model::Chip::Esp32, true));
  TEST_ASSERT_FALSE(board_model::flash_proxy(board_model::Chip::Esp32, false));
  TEST_ASSERT_FALSE(board_model::flash_proxy(board_model::Chip::Esp32S3, true));
  TEST_ASSERT_FALSE(board_model::flash_proxy(board_model::Chip::Esp32S3, false));
  TEST_ASSERT_FALSE(board_model::flash_proxy(board_model::Chip::Esp32P4, true));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_no_proxy_board_is_direct);
  RUN_TEST(test_internal_stack_is_direct);
  RUN_TEST(test_psram_stack_is_proxied);
  RUN_TEST(test_isr_is_refused);
  RUN_TEST(test_no_yield_is_refused);
  RUN_TEST(test_server_not_running_is_refused);
  RUN_TEST(test_flash_proxy_by_chip_and_stacks);
  return UNITY_END();
}
