// Native tests of a:\WATCHDOG.LOG (lib/core/clu_watchdog_log, F-94, D-40): the exact CLU line (year without
// padding, MQX %p), the time of the expiry from the RTC samples, the write decision and the size check.

#include <unity.h>

#include <cstring>
#include <ctime>

#include "clu_watchdog_log.h"

// Unity hooks (no shared state).
void setUp() {}
void tearDown() {}

// Builds a broken-down time.
static std::tm make_tm(int year, int mon, int day, int hour, int min, int sec)
{
  std::tm t{};
  t.tm_year = year - 1900;
  t.tm_mon = mon - 1;
  t.tm_mday = day;
  t.tm_hour = hour;
  t.tm_min = min;
  t.tm_sec = sec;
  return t;
}

// The whole line, "\n" included; pointer lowercase hex without "0x".
void test_line_exact_text()
{
  char out[clu_watchdog_log::kLineCap] = {};
  const std::size_t n =
      clu_watchdog_log::format_line(make_tm(2026, 10, 3, 7, 5, 9), 0x3fcab1c0u, "clu", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("[2026-10-03 07:05:09] OS watchdog expired for task [3fcab1c0] clu\n", out);
  TEST_ASSERT_EQUAL_UINT32(std::strlen(out), n);
}

// MQX %p drops leading zeros; 0 prints as "0".  The year is %d (1970 for an unset clock).
void test_line_pointer_without_leading_zeros()
{
  char out[clu_watchdog_log::kLineCap] = {};
  clu_watchdog_log::format_line(make_tm(1970, 1, 1, 0, 0, 12), 0x00abcdefu, "ui", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("[1970-01-01 00:00:12] OS watchdog expired for task [abcdef] ui\n", out);
  clu_watchdog_log::format_line(make_tm(1970, 1, 1, 0, 0, 0), 0u, "net", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("[1970-01-01 00:00:00] OS watchdog expired for task [0] net\n", out);
}

// A buffer one byte too short gives 0 and an empty text; exactly long enough works.
void test_line_does_not_fit()
{
  const char *expected = "[2026-10-03 07:05:09] OS watchdog expired for task [1] app\n";
  const std::size_t len = std::strlen(expected);
  char out[clu_watchdog_log::kLineCap] = {};
  TEST_ASSERT_EQUAL_UINT32(0u, clu_watchdog_log::format_line(make_tm(2026, 10, 3, 7, 5, 9), 1u, "app", out, len));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_EQUAL_UINT32(len, clu_watchdog_log::format_line(make_tm(2026, 10, 3, 7, 5, 9), 1u, "app", out,
                                                              len + 1));
}

// Across the millis() wrap: a sample 1 s before the wrap and an expiry 2 s after it are 3 s apart; a sample just after
// the expiry across the wrap still adds nothing.
void test_expiry_epoch_across_wrap()
{
  TEST_ASSERT_TRUE(clu_watchdog_log::expiry_epoch(1790000000u, 0xFFFFFFFFu - 999u, 2000u) == 1790000003);
  TEST_ASSERT_TRUE(clu_watchdog_log::expiry_epoch(1790000000u, 100u, 0xFFFFFFFFu - 99u) == 1790000000);
}

// Expiry time: unknown without a clock sample; the sample plus whole seconds until the expiry.
void test_expiry_epoch()
{
  TEST_ASSERT_TRUE(clu_watchdog_log::expiry_epoch(0, 0, 5000) == -1);
  TEST_ASSERT_TRUE(clu_watchdog_log::expiry_epoch(1790000000u, 10000, 10000) == 1790000000);
  TEST_ASSERT_TRUE(clu_watchdog_log::expiry_epoch(1790000000u, 10000, 10999) == 1790000000);
  TEST_ASSERT_TRUE(clu_watchdog_log::expiry_epoch(1790000000u, 10000, 21000) == 1790000011);
  TEST_ASSERT_TRUE(clu_watchdog_log::expiry_epoch(1790000000u, 10000, 9000) == 1790000000);
}

// Decision: nothing without an expiry; known time waits for the clock of this run; unknown writes now.
void test_decide()
{
  using clu_watchdog_log::Step;
  TEST_ASSERT_TRUE(Step::Nothing == clu_watchdog_log::decide(false, true, true));
  TEST_ASSERT_TRUE(Step::Nothing == clu_watchdog_log::decide(false, false, false));
  TEST_ASSERT_TRUE(Step::Wait == clu_watchdog_log::decide(true, true, false));
  TEST_ASSERT_TRUE(Step::WriteKnown == clu_watchdog_log::decide(true, true, true));
  TEST_ASSERT_TRUE(Step::WriteUptime == clu_watchdog_log::decide(true, false, false));
  TEST_ASSERT_TRUE(Step::WriteUptime == clu_watchdog_log::decide(true, false, true));
}

// Size check: equal to a limit fits, one byte over does not (store and file).
void test_fits_limits()
{
  TEST_ASSERT_TRUE(clu_watchdog_log::fits(900, 100, 100, 1000, 200));
  TEST_ASSERT_FALSE(clu_watchdog_log::fits(901, 100, 100, 1000, 200));
  TEST_ASSERT_FALSE(clu_watchdog_log::fits(0, 101, 100, 1000, 200));
}

// Runs the tests.
// A-11: the Lua task is "Lua_Task" in the line; any other task keeps its ESP-IDF name; nullptr gives "".
void test_clu_task_name()
{
  TEST_ASSERT_EQUAL_STRING("Lua_Task", clu_watchdog_log::clu_task_name("clu", "clu"));
  TEST_ASSERT_EQUAL_STRING("httpd", clu_watchdog_log::clu_task_name("httpd", "clu"));
  TEST_ASSERT_EQUAL_STRING("", clu_watchdog_log::clu_task_name(nullptr, "clu"));
}

// The pointer of a caught name: first equal entry (16-byte names compared like the stored ones), 0 otherwise.
void test_match_pointer()
{
  const clu_watchdog_log::NamedPtr table[3] = {{"IDLE0", 0x3fc90000u}, {"http_req", 0x3fcb1234u}, {"IDLE0", 1u}};
  TEST_ASSERT_EQUAL_HEX32(0x3fc90000u, clu_watchdog_log::match_pointer("IDLE0", table, 3));
  TEST_ASSERT_EQUAL_HEX32(0x3fcb1234u, clu_watchdog_log::match_pointer("http_req", table, 3));
  TEST_ASSERT_EQUAL_HEX32(0u, clu_watchdog_log::match_pointer("net", table, 3));
  TEST_ASSERT_EQUAL_HEX32(0u, clu_watchdog_log::match_pointer("", table, 3));
}

// The first name after " - " in the pieces of the ESP-IDF message is kept; later tasks are ignored.
void test_name_catcher()
{
  clu_watchdog_log::NameCatcher catcher;
  const char *pieces[] = {"Task watchdog got triggered.", " - ", "clu", " (CPU 1)", "\n", " - ", "net"};
  for (const char *piece : pieces)
  {
    catcher.piece(piece);
  }
  TEST_ASSERT_TRUE(catcher.done);
  TEST_ASSERT_EQUAL_STRING("clu", catcher.name);
}

// The pieces exactly as the SDK sends them (Z-726 core dump 2026-10-19: "cluplug (CPU 0), IDLE0 (CPU 0)"; the literals
// "\n - " and " (CPU 0)" of task_wdt.c.obj): the first task name is caught, the second ignored.
void test_name_catcher_sdk_pieces()
{
  clu_watchdog_log::NameCatcher catcher;
  const char *pieces[] = {"Task watchdog got triggered. The following tasks/users did not reset the watchdog in time:",
                          "\n - ", "cluplug", " (CPU 0)", "\n - ", "IDLE0", " (CPU 0)"};
  for (const char *piece : pieces)
  {
    catcher.piece(piece);
  }
  TEST_ASSERT_TRUE(catcher.done);
  TEST_ASSERT_EQUAL_STRING("cluplug", catcher.name);
}

// A piece that only starts like the dash piece is not one: no name is caught.
void test_name_catcher_needs_exact_dash()
{
  clu_watchdog_log::NameCatcher catcher;
  const char *pieces[] = {"\n - x", "cluplug", "\n -", "net", "\n\n - ", "ui"};
  for (const char *piece : pieces)
  {
    catcher.piece(piece);
  }
  TEST_ASSERT_FALSE(catcher.done);
  TEST_ASSERT_EQUAL_STRING("", catcher.name);
}

// Unity runner of the WATCHDOG.LOG line tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_line_exact_text);
  RUN_TEST(test_line_pointer_without_leading_zeros);
  RUN_TEST(test_line_does_not_fit);
  RUN_TEST(test_expiry_epoch);
  RUN_TEST(test_expiry_epoch_across_wrap);
  RUN_TEST(test_decide);
  RUN_TEST(test_fits_limits);
  RUN_TEST(test_clu_task_name);
  RUN_TEST(test_match_pointer);
  RUN_TEST(test_name_catcher);
  RUN_TEST(test_name_catcher_sdk_pieces);
  RUN_TEST(test_name_catcher_needs_exact_dash);
  return UNITY_END();
}
