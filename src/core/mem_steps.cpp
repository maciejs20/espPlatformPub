// Boot memory breakdown (mem_steps.h): the mutex-guarded BootSteps table of lib/core/mem_registry, fed by the start
// steps of the modules with the largest free internal block after each, copied out for GET /api/memory and, on a
// board without PSRAM (board::kPlacement.log_boot_steps), logged row by row with the internal free bytes and largest
// free block after the step.

#include "core/mem_steps.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/heap_timing.h"
#include "core/log.h"
#include "core/rtos_lock.h"

namespace mem_steps
{
namespace
{

constexpr const char *kTag = "mem";
// Internal RAM as the heap API sees it (byte-addressable internal memory), as in mem_report.
constexpr std::uint32_t kInternalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

// Mutex of the table (static buffer: exists before any heap use of the start).
StaticSemaphore_t s_mutex_buf;
SemaphoreHandle_t s_mutex = nullptr;
// The rows of this boot (about 640 B, internal RAM: the table exists before PSRAM is checked and on every board).
mem_registry::BootSteps s_steps;
// Rows lost to a lock timeout (any task; static, so in SRAM where fetch_add is a valid CAS).
std::atomic<std::uint32_t> s_missed{0};

} // namespace

// Creates the mutex once.
void init()
{
  if (s_mutex == nullptr)
  {
    s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
  }
}

// Free internal bytes now.
std::uint32_t begin()
{
  return static_cast<std::uint32_t>(heap_caps_get_free_size(kInternalCaps));
}

// Measures the end (free bytes and the largest free block, on every board for /api/memory boot_steps[]) and adds the
// row under the lock; a new row is logged outside the lock when the board logs its boot steps (no PSRAM: the
// internal RAM is all the board has, Z-515).
void end(const char *name, const char *owner, std::uint32_t free_before)
{
  const std::uint32_t free_after = begin();
  if (s_mutex == nullptr)
  {
    return;
  }
  // Timed walk of the internal heap (heap_timing.h), outside the lock: boot steps, a few dozen per run.
  static heap_timing::Site s_site{"mem_steps largest"};
  const auto largest = static_cast<std::uint32_t>(heap_timing::largest_free_block(kInternalCaps, s_site));
  mem_registry::StepAdd added = mem_registry::StepAdd::Invalid;
  {
    rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kMemRegistryLockWaitMs));
    if (!lock.locked())
    {
      s_missed.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    added = s_steps.add(name, owner, free_before, free_after, largest);
  }
  if constexpr (board::kPlacement.log_boot_steps)
  {
    if (added == mem_registry::StepAdd::Added)
    {
      LOGI(kTag, "step %s/%s took %d B, free %u B, largest %u B", owner, name,
           static_cast<int>(mem_registry::taken_bytes(free_before, free_after)), static_cast<unsigned>(free_after),
           static_cast<unsigned>(largest));
    }
  }
}

// Copies the rows under the lock.
std::size_t copy(mem_registry::BootStep *out, std::size_t cap, std::uint32_t &dropped)
{
  dropped = s_missed.load(std::memory_order_relaxed);
  if (s_mutex == nullptr)
  {
    return 0;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kMemRegistryLockWaitMs));
  if (!lock.locked())
  {
    return 0;
  }
  dropped += s_steps.dropped();
  const std::size_t n = s_steps.count() < cap ? s_steps.count() : cap;
  for (std::size_t i = 0; i < n; ++i)
  {
    out[i] = s_steps.at(i);
  }
  return n;
}

} // namespace mem_steps
