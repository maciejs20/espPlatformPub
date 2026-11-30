// Native tests of the power management mode table parser and its "clock" JSON (lib/core/core_cpu_load pm_stats.h).
// Run: pio test -e native -f native/core/test_core_pm_stats
#include <unity.h>

#include <string>

#include "pm_dump_locks.h"
#include "pm_stats.h"

using pmstats::Error;
using pmstats::Stats;

namespace
{

// Header of a table followed by `rows` (each line with its '\n').
std::string table(const std::string &rows)
{
  return "Mode stats:\nMode      CPU_freq    Time(us)    Time(%)   \n" + rows;
}

// Serialised "clock" object of `s`.
std::string clock_json(const Stats &s)
{
  JsonDocument doc;
  pmstats::fill_json(doc["clock"].to<JsonObject>(), s);
  std::string out;
  serializeJson(doc, out);
  return out;
}

} // namespace

// Resets nothing: the parser keeps no state.
void setUp()
{
}

// Nothing to clean up.
void tearDown()
{
}

// The real-format text without light sleep gives three rows with names, clocks, times and shares from the times.
void test_auto_without_sleep()
{
  const Stats s = pmstats::parse(pmdump::kAutoNoSleep);
  TEST_ASSERT_TRUE(s.valid());
  TEST_ASSERT_EQUAL_UINT32(3, s.count);
  TEST_ASSERT_EQUAL_STRING("APB_MIN", s.modes[0].name);
  TEST_ASSERT_EQUAL_UINT16(80, s.modes[0].mhz);
  TEST_ASSERT_EQUAL_UINT64(1234567890ULL, s.modes[0].time_us);
  TEST_ASSERT_EQUAL_UINT16(689, s.modes[0].permille);
  TEST_ASSERT_EQUAL_STRING("APB_MAX", s.modes[1].name);
  TEST_ASSERT_EQUAL_UINT16(55, s.modes[1].permille);
  TEST_ASSERT_EQUAL_STRING("CPU_MAX", s.modes[2].name);
  TEST_ASSERT_EQUAL_UINT16(240, s.modes[2].mhz);
  TEST_ASSERT_EQUAL_UINT16(255, s.modes[2].permille);
  TEST_ASSERT_EQUAL_UINT64(1790122334ULL, s.total_us);
}

// Exact JSON of the real-format text.
void test_json_exact()
{
  TEST_ASSERT_EQUAL_STRING("{\"clock\":{\"since_ms\":1790122,\"modes\":["
                           "{\"mode\":\"APB_MIN\",\"mhz\":80,\"ms\":1234567,\"permille\":689},"
                           "{\"mode\":\"APB_MAX\",\"mhz\":80,\"ms\":98765,\"permille\":55},"
                           "{\"mode\":\"CPU_MAX\",\"mhz\":240,\"ms\":456789,\"permille\":255}]}}",
                           clock_json(pmstats::parse(pmdump::kAutoNoSleep)).c_str());
}

// Four rows (light sleep) are accepted, the zero-time row is kept, the sleep counters after the table are ignored.
void test_four_rows_with_sleep_and_zero_row()
{
  const Stats s = pmstats::parse(pmdump::kWithSleep);
  TEST_ASSERT_TRUE(s.valid());
  TEST_ASSERT_EQUAL_UINT32(4, s.count);
  TEST_ASSERT_EQUAL_STRING("SLEEP", s.modes[0].name);
  TEST_ASSERT_EQUAL_UINT16(250, s.modes[0].permille);
  TEST_ASSERT_EQUAL_UINT64(0, s.modes[2].time_us);
  TEST_ASSERT_EQUAL_UINT16(0, s.modes[2].permille);
  TEST_ASSERT_EQUAL_UINT16(500, s.modes[3].permille);
  TEST_ASSERT_EQUAL_STRING("{\"clock\":{\"since_ms\":4000,\"modes\":["
                           "{\"mode\":\"SLEEP\",\"mhz\":40,\"ms\":1000,\"permille\":250},"
                           "{\"mode\":\"APB_MIN\",\"mhz\":40,\"ms\":1000,\"permille\":250},"
                           "{\"mode\":\"APB_MAX\",\"mhz\":80,\"ms\":0,\"permille\":0},"
                           "{\"mode\":\"CPU_MAX\",\"mhz\":160,\"ms\":2000,\"permille\":500}]}}",
                           clock_json(s).c_str());
}

// Five rows are rejected.
void test_five_rows_rejected()
{
  const std::string row = "CPU_MAX   240M        1           0 %\n";
  const Stats s = pmstats::parse(table(row + row + row + row + row));
  TEST_ASSERT_EQUAL(Error::TooMany, s.error);
  TEST_ASSERT_EQUAL_UINT32(0, s.count);
}

// Text without the table, an empty text and a table without its header line are rejected.
void test_missing_table_rejected()
{
  TEST_ASSERT_EQUAL(Error::NoTable, pmstats::parse("Lock stats:\n").error);
  TEST_ASSERT_EQUAL(Error::NoTable, pmstats::parse("").error);
  TEST_ASSERT_EQUAL(Error::NoTable, pmstats::parse("Mode stats:\nCPU_MAX   240M  1  0%\n").error);
  TEST_ASSERT_EQUAL(Error::NoTable, pmstats::parse("Mode stats:\n").error);
}

// A table with a header but no row (end of text or an empty line) is rejected.
void test_no_rows_rejected()
{
  TEST_ASSERT_EQUAL(Error::NoRows, pmstats::parse(table("")).error);
  TEST_ASSERT_EQUAL(Error::NoRows, pmstats::parse(table("\nCPU_MAX   240M  1  0%\n")).error);
}

// Malformed rows: each part of the format missing or wrong.
void test_malformed_rows_rejected()
{
  const char *bad[] = {
      "cpu_max   240M  1  0%\n",   // lower-case name
      "CPU_MAX_XX 240M  1  0%\n",  // name longer than 8
      "CPU_MAX240M  1  0%\n",      // no space after the name
      "CPU_MAX   M  1  0%\n",      // no clock
      "CPU_MAX   240  1  0%\n",    // no M
      "CPU_MAX   1001M  1  0%\n",  // clock above the limit
      "CPU_MAX   240M1  0%\n",     // no space after M
      "CPU_MAX   240M  -1  0%\n",  // negative time
      "CPU_MAX   240M  1\n",       // no percent
      "CPU_MAX   240M  1  0\n",    // no % sign
      "CPU_MAX   240M  1  0% x\n", // trailing text
  };
  for (const char *row : bad)
  {
    const Stats s = pmstats::parse(table(row));
    TEST_ASSERT_EQUAL_MESSAGE(Error::BadRow, s.error, row);
  }
}

// Trailing spaces and a last row without '\n' are accepted; the clock limit itself is accepted.
void test_trailing_space_and_limit_accepted()
{
  const Stats s = pmstats::parse(table("CPU_MAX   1000M  7  100%   "));
  TEST_ASSERT_TRUE(s.valid());
  TEST_ASSERT_EQUAL_UINT16(1000, s.modes[0].mhz);
  TEST_ASSERT_EQUAL_UINT16(1000, s.modes[0].permille);
}

// A time of max uint64 is accepted; one more digit overflows; a sum above 64 bits overflows.
void test_time_boundaries()
{
  const Stats max = pmstats::parse(table("CPU_MAX   240M  18446744073709551615  100%\nAPB_MAX   80 M  0  0%\n"));
  TEST_ASSERT_TRUE(max.valid());
  TEST_ASSERT_EQUAL_UINT64(18446744073709551615ULL, max.total_us);
  TEST_ASSERT_EQUAL_UINT16(1000, max.modes[0].permille);
  TEST_ASSERT_EQUAL_UINT16(0, max.modes[1].permille);
  TEST_ASSERT_EQUAL(Error::Overflow, pmstats::parse(table("CPU_MAX   240M  18446744073709551616  0%\n")).error);
  TEST_ASSERT_EQUAL(Error::Overflow, pmstats::parse(table("CPU_MAX   240M  1  184467440737095516160%\n")).error);
  TEST_ASSERT_EQUAL(Error::Overflow,
                    pmstats::parse(table("CPU_MAX   240M  18446744073709551615  0%\nAPB_MAX   80 M  1  0%\n")).error);
}

// All times 0 is rejected (no share can be computed).
void test_zero_total_rejected()
{
  TEST_ASSERT_EQUAL(Error::ZeroTime, pmstats::parse(table("CPU_MAX   240M  0  0%\nAPB_MAX   80 M  0  0%\n")).error);
}

// An invalid result and a null object write nothing.
void test_json_skips_invalid_and_null()
{
  TEST_ASSERT_EQUAL_STRING("{\"clock\":{}}", clock_json(pmstats::parse("")).c_str());
  pmstats::fill_json(JsonObject(), pmstats::parse(pmdump::kAutoNoSleep));
}

// Every error has its own log name.
void test_error_names()
{
  TEST_ASSERT_EQUAL_STRING("ok", pmstats::error_name(Error::Ok));
  TEST_ASSERT_EQUAL_STRING("no mode table", pmstats::error_name(Error::NoTable));
  TEST_ASSERT_EQUAL_STRING("malformed row", pmstats::error_name(Error::BadRow));
  TEST_ASSERT_EQUAL_STRING("too many rows", pmstats::error_name(Error::TooMany));
  TEST_ASSERT_EQUAL_STRING("no rows", pmstats::error_name(Error::NoRows));
  TEST_ASSERT_EQUAL_STRING("time overflow", pmstats::error_name(Error::Overflow));
  TEST_ASSERT_EQUAL_STRING("zero total time", pmstats::error_name(Error::ZeroTime));
  TEST_ASSERT_EQUAL_STRING("unknown", pmstats::error_name(static_cast<Error>(99)));
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_auto_without_sleep);
  RUN_TEST(test_json_exact);
  RUN_TEST(test_four_rows_with_sleep_and_zero_row);
  RUN_TEST(test_five_rows_rejected);
  RUN_TEST(test_missing_table_rejected);
  RUN_TEST(test_no_rows_rejected);
  RUN_TEST(test_malformed_rows_rejected);
  RUN_TEST(test_trailing_space_and_limit_accepted);
  RUN_TEST(test_time_boundaries);
  RUN_TEST(test_zero_total_rejected);
  RUN_TEST(test_json_skips_invalid_and_null);
  RUN_TEST(test_error_names);
  return UNITY_END();
}
