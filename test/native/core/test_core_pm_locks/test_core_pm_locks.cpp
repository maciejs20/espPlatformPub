// Native tests of the power management lock table parser and its "locks" JSON (lib/core/core_cpu_load pm_stats.h).
// Run: pio test -e native -f native/core/test_core_pm_locks
#include <unity.h>

#include <string>

#include "pm_dump_locks.h"
#include "pm_stats.h"

using pmstats::Lock;
using pmstats::LockError;
using pmstats::Locks;

namespace
{

// Uptime line, table mark and header (exact printf layout of ESP-IDF v5.5.4) followed by `rows`.
std::string table(const std::string &rows, const std::string &uptime = "Time since bootup: 1000000 us\n")
{
  return uptime + "Lock stats:\n"
                  "Name            Type            Arg    Active    Total_count    Time(us)        Time(%) \n" +
         rows;
}

// Serialised "clock" object with the "locks" array of `t`.
std::string locks_json(const Locks &t)
{
  JsonDocument doc;
  pmstats::fill_locks_json(doc["clock"].to<JsonObject>(), t);
  std::string out;
  serializeJson(doc, out);
  return out;
}

// Error of the table made of the one row `row`.
LockError row_error(const std::string &row)
{
  return pmstats::find_locks(table(row)).error;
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

// The full table of the real format gives five rows with names, types, counters, times and shares.
void test_full_table_rows()
{
  const Locks t = pmstats::find_locks(pmdump::kClcLocks);
  TEST_ASSERT_TRUE(t.valid());
  TEST_ASSERT_EQUAL_UINT32(5, t.count);
  TEST_ASSERT_EQUAL_UINT64(1058123456ULL, t.since_us);
  size_t pos = 0;
  Lock l;
  TEST_ASSERT_TRUE(pmstats::next_lock(t, pos, l));
  TEST_ASSERT_EQUAL_STRING("aes_cpu", l.name);
  TEST_ASSERT_EQUAL_STRING("CPU_FREQ_MAX", l.type);
  TEST_ASSERT_EQUAL_UINT32(1, l.count);
  TEST_ASSERT_EQUAL_UINT32(37, l.taken);
  TEST_ASSERT_EQUAL_UINT64(1050234567ULL, l.held_us);
  TEST_ASSERT_EQUAL_UINT16(992, l.permille);
  TEST_ASSERT_TRUE(pmstats::next_lock(t, pos, l));
  TEST_ASSERT_EQUAL_STRING("aes_sleep", l.name);
  TEST_ASSERT_EQUAL_STRING("NO_LIGHT_SLEEP", l.type);
  TEST_ASSERT_TRUE(pmstats::next_lock(t, pos, l));
  TEST_ASSERT_EQUAL_STRING("uart_driver", l.name);
  TEST_ASSERT_EQUAL_STRING("APB_FREQ_MAX", l.type);
  TEST_ASSERT_EQUAL_UINT32(0, l.count);
  TEST_ASSERT_EQUAL_UINT16(0, l.permille);
  TEST_ASSERT_TRUE(pmstats::next_lock(t, pos, l));
  TEST_ASSERT_EQUAL_STRING("rtos1", l.name);
  TEST_ASSERT_TRUE(pmstats::next_lock(t, pos, l));
  TEST_ASSERT_EQUAL_STRING("rtos0", l.name);
  TEST_ASSERT_EQUAL_UINT32(90577, l.taken);
  TEST_ASSERT_EQUAL_UINT16(90, l.permille);
  TEST_ASSERT_FALSE(pmstats::next_lock(t, pos, l));
}

// Exact JSON of the full table, in the printed order.
void test_full_table_json()
{
  TEST_ASSERT_EQUAL_STRING(
      "{\"clock\":{\"locks\":["
      "{\"name\":\"aes_cpu\",\"type\":\"CPU_FREQ_MAX\",\"count\":1,\"taken\":37,\"held_ms\":1050234,\"permille\":992},"
      "{\"name\":\"aes_sleep\",\"type\":\"NO_LIGHT_SLEEP\",\"count\":1,\"taken\":37,\"held_ms\":1050234,"
      "\"permille\":992},"
      "{\"name\":\"uart_driver\",\"type\":\"APB_FREQ_MAX\",\"count\":0,\"taken\":212,\"held_ms\":76,\"permille\":0},"
      "{\"name\":\"rtos1\",\"type\":\"CPU_FREQ_MAX\",\"count\":0,\"taken\":48211,\"held_ms\":31744,\"permille\":30},"
      "{\"name\":\"rtos0\",\"type\":\"CPU_FREQ_MAX\",\"count\":1,\"taken\":90577,\"held_ms\":95231,\"permille\":90}]}}",
      locks_json(pmstats::find_locks(pmdump::kClcLocks)).c_str());
}

// The older fixtures parse too: one row before the mode table, and a table with no row before an empty line.
void test_other_fixtures()
{
  const Locks wifi = pmstats::find_locks(pmdump::kAutoNoSleep);
  TEST_ASSERT_TRUE(wifi.valid());
  TEST_ASSERT_EQUAL_UINT32(1, wifi.count);
  const Locks none = pmstats::find_locks(pmdump::kWithSleep);
  TEST_ASSERT_TRUE(none.valid());
  TEST_ASSERT_EQUAL_UINT32(0, none.count);
}

// A table with a header and no row (end of text or an empty line) is valid and gives an empty array.
void test_empty_table()
{
  const Locks t = pmstats::find_locks(table(""));
  TEST_ASSERT_TRUE(t.valid());
  TEST_ASSERT_EQUAL_UINT32(0, t.count);
  TEST_ASSERT_EQUAL_STRING("{\"clock\":{\"locks\":[]}}", locks_json(t).c_str());
  TEST_ASSERT_TRUE(pmstats::find_locks(table("\nrtos0           CPU_FREQ_MAX    0      1  1  1  1 %\n")).valid());
  size_t pos = 0;
  Lock l;
  TEST_ASSERT_FALSE(pmstats::next_lock(t, pos, l));
}

// No table mark, no header line or an empty text: NoTable, and no "locks" key.
void test_missing_table()
{
  TEST_ASSERT_EQUAL(LockError::NoTable, pmstats::find_locks("").error);
  TEST_ASSERT_EQUAL(LockError::NoTable, pmstats::find_locks("Time since bootup: 5 us\nMode stats:\n").error);
  TEST_ASSERT_EQUAL(LockError::NoTable, pmstats::find_locks("Time since bootup: 5 us\nLock stats:\n").error);
  TEST_ASSERT_EQUAL(LockError::NoTable,
                    pmstats::find_locks("Time since bootup: 5 us\nLock stats:\nrtos0  CPU_FREQ_MAX  0  1  1  1  1 %\n")
                        .error);
  TEST_ASSERT_EQUAL_STRING("{\"clock\":{}}", locks_json(pmstats::find_locks("")).c_str());
}

// The uptime line missing, malformed or 0 makes the table invalid.
void test_uptime_required()
{
  TEST_ASSERT_EQUAL(LockError::NoUptime, pmstats::find_locks(table("", "")).error);
  TEST_ASSERT_EQUAL(LockError::NoUptime, pmstats::find_locks(table("", "Time since bootup: 5 ms\n")).error);
  TEST_ASSERT_EQUAL(LockError::NoUptime, pmstats::find_locks(table("", "Time since bootup: us\n")).error);
  TEST_ASSERT_EQUAL(LockError::ZeroTime, pmstats::find_locks(table("", "Time since bootup: 0 us\n")).error);
  TEST_ASSERT_EQUAL(LockError::Overflow,
                    pmstats::find_locks(table("", "Time since bootup: 18446744073709551616 us\n")).error);
}

// Truncated and malformed rows: each part of the format missing or wrong; the whole table is then invalid.
void test_malformed_rows()
{
  const char *bad[] = {
      "rtos0\n",                                                      // truncated in the name field
      "rtos0           \n",                                           // truncated after the name
      "rtos0           CPU_FREQ_MAX    0      1         90577\n",     // truncated in the counters
      "rtos0           CPU_FREQ_MAX    0      1  90577  95231987  10\n", // no % sign
      "                CPU_FREQ_MAX    0      1  2  3  4 %\n",        // empty name
      "rtos0_with_long_nameCPU_FREQ_MAX  0  1  2  3  4 %\n",           // no space after 15 name characters
      "rtos0           CPU_FREQ_MAX0  1  2  3  4 %\n",               // no space after the type
      "rtos0           CPU_FREQ_MAX    x  1  2  3  4 %\n",            // arg not a number
      "rtos0           CPU_FREQ_MAX    0  -1  2  3  4 %\n",           // negative count
      "rtos0           CPU_FREQ_MAX    0  1  2  3  4 % x\n",          // trailing text
      "rtos0           1               0  1  2  3  4 %\n",            // no type word
  };
  for (const char *row : bad)
  {
    TEST_ASSERT_EQUAL_MESSAGE(LockError::BadRow, row_error(row), row);
  }
  const std::string good = "rtos0           CPU_FREQ_MAX    0      1         2              3               1  %\n";
  const Locks t = pmstats::find_locks(table(good + "rtos1\n"));
  TEST_ASSERT_EQUAL(LockError::BadRow, t.error);
  TEST_ASSERT_EQUAL_UINT32(0, t.count);
  TEST_ASSERT_EQUAL_STRING("{\"clock\":{}}", locks_json(t).c_str());
}

// A type outside the three of ESP-IDF v5.5.4 is rejected.
void test_unknown_type()
{
  TEST_ASSERT_EQUAL(LockError::BadType, row_error("rtos0           CPU_FREQ_MIN    0  1  2  3  4 %\n"));
  TEST_ASSERT_EQUAL(LockError::BadType, row_error("rtos0           NO_LIGHT_SLEEPX 0  1  2  3  4 %\n"));
}

// Accepted edge rows: a 15-character name, an unnamed lock, a negative arg, trailing spaces, the int limit, the
// 64-bit time limit and a time held above the uptime (share capped at 1000).
void test_edge_rows_accepted()
{
  const Locks t = pmstats::find_locks(table("name_is_15_char CPU_FREQ_MAX    -2147483648  2147483647  2147483647  "
                                            "18446744073709551615  100%   \n"
                                            "lock@0x3fc9a8b4 APB_FREQ_MAX    2147483647  0  0  0  0 %"));
  TEST_ASSERT_TRUE(t.valid());
  TEST_ASSERT_EQUAL_UINT32(2, t.count);
  size_t pos = 0;
  Lock l;
  TEST_ASSERT_TRUE(pmstats::next_lock(t, pos, l));
  TEST_ASSERT_EQUAL_STRING("name_is_15_char", l.name);
  TEST_ASSERT_EQUAL_UINT32(2147483647u, l.count);
  TEST_ASSERT_EQUAL_UINT32(2147483647u, l.taken);
  TEST_ASSERT_EQUAL_UINT64(18446744073709551615ULL, l.held_us);
  TEST_ASSERT_EQUAL_UINT16(1000, l.permille);
  TEST_ASSERT_TRUE(pmstats::next_lock(t, pos, l));
  TEST_ASSERT_EQUAL_STRING("lock@0x3fc9a8b4", l.name);
  TEST_ASSERT_FALSE(pmstats::next_lock(t, pos, l));
}

// Numbers above their printed type overflow: the counters above int, the arg outside int, the time above 64 bits.
void test_overflow_numbers()
{
  TEST_ASSERT_EQUAL(LockError::Overflow, row_error("rtos0           CPU_FREQ_MAX    0  2147483648  2  3  4 %\n"));
  TEST_ASSERT_EQUAL(LockError::Overflow, row_error("rtos0           CPU_FREQ_MAX    0  1  2147483648  3  4 %\n"));
  TEST_ASSERT_EQUAL(LockError::Overflow, row_error("rtos0           CPU_FREQ_MAX    2147483648  1  2  3  4 %\n"));
  TEST_ASSERT_EQUAL(LockError::Overflow, row_error("rtos0           CPU_FREQ_MAX    -2147483649  1  2  3  4 %\n"));
  TEST_ASSERT_EQUAL(LockError::Overflow,
                    row_error("rtos0           CPU_FREQ_MAX    0  1  2  18446744073709551616  4 %\n"));
  TEST_ASSERT_EQUAL(LockError::Overflow,
                    row_error("rtos0           CPU_FREQ_MAX    0  1  2  3  184467440737095516160 %\n"));
}

// An invalid table, a null object and next_lock on an invalid table write or read nothing.
void test_invalid_writes_nothing()
{
  pmstats::fill_locks_json(JsonObject(), pmstats::find_locks(pmdump::kClcLocks));
  size_t pos = 0;
  Lock l;
  TEST_ASSERT_FALSE(pmstats::next_lock(Locks{}, pos, l));
}

// Every lock error has its own log name.
void test_lock_error_names()
{
  TEST_ASSERT_EQUAL_STRING("ok", pmstats::lock_error_name(LockError::Ok));
  TEST_ASSERT_EQUAL_STRING("no lock table", pmstats::lock_error_name(LockError::NoTable));
  TEST_ASSERT_EQUAL_STRING("no time since boot", pmstats::lock_error_name(LockError::NoUptime));
  TEST_ASSERT_EQUAL_STRING("malformed lock row", pmstats::lock_error_name(LockError::BadRow));
  TEST_ASSERT_EQUAL_STRING("unknown lock type", pmstats::lock_error_name(LockError::BadType));
  TEST_ASSERT_EQUAL_STRING("lock number overflow", pmstats::lock_error_name(LockError::Overflow));
  TEST_ASSERT_EQUAL_STRING("zero time since boot", pmstats::lock_error_name(LockError::ZeroTime));
  TEST_ASSERT_EQUAL_STRING("unknown", pmstats::lock_error_name(static_cast<LockError>(99)));
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_full_table_rows);
  RUN_TEST(test_full_table_json);
  RUN_TEST(test_other_fixtures);
  RUN_TEST(test_empty_table);
  RUN_TEST(test_missing_table);
  RUN_TEST(test_uptime_required);
  RUN_TEST(test_malformed_rows);
  RUN_TEST(test_unknown_type);
  RUN_TEST(test_edge_rows_accepted);
  RUN_TEST(test_overflow_numbers);
  RUN_TEST(test_invalid_writes_nothing);
  RUN_TEST(test_lock_error_names);
  return UNITY_END();
}
