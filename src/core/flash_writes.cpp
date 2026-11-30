// Flash write counter (flash_writes.h): the table of lib/core/core_flash_writes under a mutex, the lost counter and
// the last write for stall diagnostics.

#include "core/flash_writes.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>

#include "core/rtos_lock.h"
#include "flash_writes_table.h"

namespace flash_writes
{
namespace
{
// Longest wait of a writer for the mutex: a writer holds it for a few microseconds (find in 12 rows), so 1 ms only
// loses a count under real contention and never delays a flash writer noticeably (op. 2026-11-15).
constexpr std::uint32_t kNoteWaitMs = 1;
// Longest wait of a reader (status reply, stall report): readers are not time-critical (op. 2026-11-15).
constexpr std::uint32_t kReadWaitMs = 20;

// Written by any task under the mutex (s_table, s_last_name, s_last_ms); s_lost atomic, SRAM (CAS needs it).
flash_writes_table::Table s_table;
const char *s_last_name = nullptr;
std::uint32_t s_last_ms = 0;
std::atomic<std::uint32_t> s_lost{0};

// The mutex, created on first use (function-local static: its initialisation is thread-safe).
SemaphoreHandle_t mutex()
{
  static StaticSemaphore_t buf;
  static const SemaphoreHandle_t m = xSemaphoreCreateMutexStatic(&buf);
  return m;
}
} // namespace

// Counts one write; see the header.
void note(const char *name, std::size_t bytes)
{
  const std::uint32_t now = millis();
  rtos::MutexLock lock(mutex(), pdMS_TO_TICKS(kNoteWaitMs));
  if (!lock.locked())
  {
    s_lost.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  const std::size_t i = flash_writes_table::note(s_table, name, bytes, now);
  s_last_name = s_table.rows[i].name;
  s_last_ms = now;
}

// Status JSON; see the header.
void fill(JsonObject out)
{
  flash_writes_table::Table copy;
  bool ok = false;
  {
    rtos::MutexLock lock(mutex(), pdMS_TO_TICKS(kReadWaitMs));
    if (lock.locked())
    {
      copy = s_table;
      ok = true;
    }
  }
  if (ok)
  {
    flash_writes_table::to_json(copy, out);
  }
  else
  {
    out["busy"] = true;
  }
  out["lost"] = s_lost.load(std::memory_order_relaxed);
}

// Last write; see the header.
bool last_write(const char *&name, std::uint32_t &ms)
{
  rtos::MutexLock lock(mutex(), pdMS_TO_TICKS(kReadWaitMs));
  if (!lock.locked() || s_last_name == nullptr)
  {
    return false;
  }
  name = s_last_name;
  ms = s_last_ms;
  return true;
}

} // namespace flash_writes
