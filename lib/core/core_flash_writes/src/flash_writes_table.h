#pragma once

// Flash write counter table (docs/contract.md section 22): how often and how much each writer (NVS key group, file)
// wrote to flash since boot, and when it last did, for wear estimates and to match writes with stalls.
// Pure logic: no SDK, no log, no RTOS.  A Table is not thread-safe; the device glue src/core/flash_writes holds it
// under a mutex.  Native tests: test/native/core/test_flash_writes.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace flash_writes_table
{

// Writers kept by name: the platform has 2 writers and a product about 6 (settings, files, keys); 12 leaves room
// without an unbounded table (24 B per row).  Writers past it are counted under kOtherName.
constexpr std::size_t kMaxWriters = 12;
// Longest writer name the contract allows (docs/contract.md section 22); longer names are still compared in full.
constexpr std::size_t kNameMax = 15;
// Row that collects the writers once the table is full.
constexpr const char *kOtherName = "other";

// Counters of one writer; name points at a string with static storage (the caller's literal).
struct Writer
{
  const char *name = nullptr;
  std::uint32_t ops = 0;   // saturates at UINT32_MAX
  std::uint64_t bytes = 0; // saturates at UINT64_MAX
  std::uint32_t last_ms = 0;
};

// Counters of all writers in insertion order; the last row is kOtherName once the table filled up.
struct Table
{
  Writer rows[kMaxWriters + 1];
  std::size_t count = 0;
  bool full = false; // set once, when a writer did not fit and went to kOtherName
};

// Counts one write of `bytes` by `name` at `now_ms` (finds the row by string compare or adds it); a null name counts
// as kOtherName.  Returns the row index used.
std::size_t note(Table &t, const char *name, std::size_t bytes, std::uint32_t now_ms);

// Sum of bytes of all rows (saturating).
std::uint64_t total_bytes(const Table &t);

// Sum of operations of all rows (saturating).
std::uint32_t total_ops(const Table &t);

// Writes {"total_bytes", "total_ops", "writers": [{"name", "ops", "bytes", "last_ms"}], "full"} into `out`, rows in
// insertion order.
void to_json(const Table &t, JsonObject out);

} // namespace flash_writes_table
