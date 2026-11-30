// CPU load from FreeRTOS run-time counters (see cpu_stats.h); pure logic tested natively.

#include "cpu_stats.h"

#include <algorithm>

namespace cpustats
{

// Share of `busy_us` in `elapsed_us` in permille, rounded and capped at kFullCore; 0 for an empty window.
uint16_t permille(uint32_t busy_us, uint32_t elapsed_us)
{
  if (elapsed_us == 0)
  {
    return 0;
  }
  const uint64_t p = (static_cast<uint64_t>(busy_us) * kFullCore + elapsed_us / 2) / elapsed_us;
  return static_cast<uint16_t>(std::min<uint64_t>(p, kFullCore));
}

// Load of tasks present in both samples, matched by id; returns the number of entries written.
size_t compute(const Sample *prev, size_t prev_count, const Sample *now, size_t now_count, uint32_t elapsed_us,
               Load *out, size_t capacity)
{
  size_t n = 0;
  for (size_t i = 0; i < now_count && n < capacity; ++i)
  {
    for (size_t j = 0; j < prev_count; ++j)
    {
      if (prev[j].id == now[i].id)
      {
        // różnica bez znaku – poprawna także po przepełnieniu licznika
        const uint32_t busy = now[i].runtime_us - prev[j].runtime_us;
        out[n++] = Load{now[i].id, permille(busy, elapsed_us)};
        break;
      }
    }
  }
  return n;
}

// Sorts by load descending, ties by id ascending.
void sort_desc(Load *items, size_t count)
{
  std::sort(items, items + count, [](const Load &a, const Load &b) {
    if (a.permille != b.permille)
    {
      return a.permille > b.permille;
    }
    return a.id < b.id;
  });
}

// True while the last request is at most `window_ms` old (unsigned difference: correct across the wrap).
bool sampling_wanted(bool viewed, uint32_t last_view_ms, uint32_t now_ms, uint32_t window_ms)
{
  return viewed && now_ms - last_view_ms <= window_ms;
}

// Stores a new maximum; true only when `value` is above the old one.
bool note_max(uint32_t &max, uint32_t value)
{
  if (value <= max)
  {
    return false;
  }
  max = value;
  return true;
}

// Usable while it holds tasks and the task count is unchanged.
bool cache_usable(size_t cached, size_t live)
{
  return cached > 0 && live == cached;
}

// Current only with the same handle and the same task number.
bool entry_current(bool same_handle, uint32_t cached_id, uint32_t read_id)
{
  return same_handle && read_id == cached_id;
}

// kFullCore minus the idle task's load; idle 0 when it is unknown or has no load in the window.
uint16_t core_permille(const Load *loads, size_t count, bool idle_known, uint32_t idle_id)
{
  uint16_t idle = 0;
  for (size_t i = 0; idle_known && i < count; ++i)
  {
    if (loads[i].id == idle_id)
    {
      idle = loads[i].permille;
      break;
    }
  }
  return static_cast<uint16_t>(kFullCore - idle);
}

// -1 for "any core", else the core number.
int8_t pinned_core(int32_t core, int32_t no_affinity)
{
  return core == no_affinity ? static_cast<int8_t>(-1) : static_cast<int8_t>(core);
}

} // namespace cpustats
