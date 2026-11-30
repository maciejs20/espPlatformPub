#pragma once

// Time per CPU clock since boot from the power management statistics of ESP-IDF (docs/contract.md section 18, since
// 0.17.0): parser of the "Mode stats" table that esp_pm_dump_locks() prints with CONFIG_PM_PROFILING, and the
// "clock" JSON object of the CPU load reply; since 0.50.0 also the "Lock stats" table (which power management lock
// holds the clock up) and its "locks" array.  Pure logic: no SDK, no log, no RTOS; a call reads only its arguments,
// so any thread.  Native tests: test/native/core/test_core_pm_stats.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace pmstats
{

// Rows of the table: PM_MODE_COUNT of ESP-IDF v5.5.4 (SLEEP, APB_MIN, APB_MAX, CPU_MAX; esp_pm/pm_impl.c
// s_mode_names); SLEEP is printed only with light sleep enabled.
constexpr size_t kMaxModes = 4;
// Longest mode name printed (s_mode_names, "APB_MIN").
constexpr size_t kModeNameMax = 8;
// Highest clock accepted in a row [MHz]; the chips run at most 240 MHz, a larger value is a damaged line.
constexpr uint32_t kMaxMhz = 1000;

// Why a parse failed (Ok = valid result).
enum class Error : uint8_t
{
  Ok,
  NoTable,   // no "Mode stats:" line or no header line after it
  BadRow,    // a row that does not match the print format
  TooMany,   // more than kMaxModes rows
  NoRows,    // the table has no row
  Overflow,  // a time or the sum of the times does not fit in 64 bits
  ZeroTime,  // the times sum to 0: no share can be computed
};

// One row: a power management mode, its CPU clock and the time spent in it since boot.
struct Mode
{
  char name[kModeNameMax + 1] = {};
  uint16_t mhz = 0;
  uint64_t time_us = 0;
  uint16_t permille = 0; // share of the sum of the times (not the printed integer percent)
};

// Parsed table, rows in the printed (ESP-IDF mode) order.
struct Stats
{
  Error error = Error::NoTable;
  Mode modes[kMaxModes];
  size_t count = 0;
  uint64_t total_us = 0; // sum of the times
  bool valid() const { return error == Error::Ok; }
};

// Parses the text of esp_pm_dump_locks(): the lines after "Mode stats:" and its header up to an empty line or the
// end.  A row is `<NAME> <mhz>M <time_us> <percent>%` separated by spaces, spaces also before M and % (format of
// esp_pm_impl_dump_stats in ESP-IDF v5.5.4).  Returns the rows with their per-mille shares or the first error.
Stats parse(std::string_view text);

// Short English name of `e` for the log.
const char *error_name(Error e);

// Writes the valid `s` into `o` as {"since_ms": total/1000, "modes": [{"mode", "mhz", "ms", "permille"}, ...]}, rows
// with zero time included; nothing when `s` is not valid.
void fill_json(JsonObject o, const Stats &s);

// Longest lock name printed: esp_pm_dump_locks() prints "%-15.15s " (esp_pm/pm_locks.c, ESP-IDF v5.5.4).
constexpr size_t kLockNameMax = 15;
// Longest lock type printed (s_lock_type_names of esp_pm/pm_locks.c, "NO_LIGHT_SLEEP").
constexpr size_t kLockTypeMax = 14;

// Why the lock table could not be read (Ok = valid table, possibly without rows).
enum class LockError : uint8_t
{
  Ok,
  NoTable,  // no "Lock stats:" line or no header line after it
  NoUptime, // no "Time since bootup: <n> us" line (the base of the shares)
  BadRow,   // a row that does not match the print format
  BadType,  // a type that is not one of the lock types of ESP-IDF v5.5.4
  Overflow, // a number above its printed type (int for the counters, 64 bits for times)
  ZeroTime, // the time since boot is 0: no share can be computed
};

// One row of the lock table: a power management lock and its use since boot.
struct Lock
{
  char name[kLockNameMax + 1] = {}; // as printed, trailing padding removed ("lock@0x..." for an unnamed lock)
  char type[kLockTypeMax + 1] = {}; // CPU_FREQ_MAX, APB_FREQ_MAX or NO_LIGHT_SLEEP
  uint32_t count = 0;               // takes not yet released: > 0 means held now
  uint32_t taken = 0;               // times taken since boot
  uint64_t held_us = 0;             // time held since boot, the current hold included
  uint16_t permille = 0;            // held_us per mille of the time since boot, rounded down, at most 1000
};

// The located lock table: its rows are read one at a time with next_lock(), so a caller needs no array (the
// function stack limit of 512 B).  `rows` points into the parsed text, which must outlive this value.
struct Locks
{
  LockError error = LockError::NoTable;
  uint64_t since_us = 0;  // "Time since bootup"
  std::string_view rows;  // the row lines, each ended by '\n' except possibly the last
  size_t count = 0;       // number of rows, all checked
  bool valid() const { return error == LockError::Ok; }
};

// Locates the lock table in the text of esp_pm_dump_locks() and checks every row: the lines after "Lock stats:" and
// its header up to an empty line or the end; a row is the format of esp_pm_dump_locks with WITH_PROFILING
// (`%-15.15s %-14s  %-5d  %-8d  %-13d  %-14lld  %-3lld%%`, ESP-IDF v5.5.4).  The first bad row makes the whole
// table invalid.  A table with a header and no row is valid with count 0.
Locks find_locks(std::string_view text);

// Reads the row at `pos` (start with 0) of the valid table `t` into `out` and advances `pos`; false after the last
// row or when `t` is not valid.
bool next_lock(const Locks &t, size_t &pos, Lock &out);

// Short English name of `e` for the log.
const char *lock_error_name(LockError e);

// Writes the valid table `t` into `clock` as "locks": [{"name", "type", "count", "taken", "held_ms", "permille"},
// ...] in the printed order (newest lock first), an empty array for a table without rows; nothing when `t` is not
// valid or `clock` is null.
void fill_locks_json(JsonObject clock, const Locks &t);

} // namespace pmstats
