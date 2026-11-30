#pragma once

// Internal memory and task stack health decisions (LITE stage 4c): whether the internal heap or a task stack is
// below the thresholds of the board spec (Limits::heap_min_free_internal, heap_min_block_internal, stack_min_free)
// and the edge of a low state for the log written only on a state change (project rules).  Pure logic, callable from
// any task; the caller reads the heap and stack figures and keeps the previous state in its own task.

#include <cstdint>

namespace mem_health
{

// Thresholds of one board (from its spec).
struct Thresholds
{
  std::uint32_t free_min;  // internal free bytes below which memory is low
  std::uint32_t block_min; // largest free internal block below which memory is low
  std::uint32_t stack_min; // free stack bytes of a task below which its stack is low
};

// True when the internal heap is low: fewer than `t.free_min` bytes free or a largest block below `t.block_min`.
bool heap_low(std::uint32_t free_bytes, std::uint32_t largest, const Thresholds &t);

// True when a task with `stack_free` free stack bytes (its high-water mark) is below `t.stack_min`.
bool stack_low(std::uint32_t stack_free, const Thresholds &t);

// Row of the memory page's stack list (Z-766): a task that does not run has no high-water mark (its 0 is not a
// measurement), so it is never low; a running task is low by stack_low().
bool task_stack_low(bool running, std::uint32_t min_free, const Thresholds &t);

// Marks of a periodic figure the supervisor has not measured yet: the readers (/api/status, /api/memory,
// /health/ready) then read the live value (Z-726: no heap or stack walk per request).  Largest free block: UINT32_MAX
// (a real block is smaller than the heap).  Free stack: 0 (a stored high-water mark is never 0: a full stack trips the
// FreeRTOS stack overflow check first).
constexpr std::uint32_t kBlockNotMeasured = UINT32_MAX;
constexpr std::uint32_t kStackNotMeasured = 0;

// True when the largest-block figure `value` was measured (not kBlockNotMeasured).
bool block_measured(std::uint32_t value);

// True when the free-stack figure `value` was measured (not kStackNotMeasured).
bool stack_measured(std::uint32_t value);

// Change of a low state between two checks.
enum class Edge : std::uint8_t
{
  None,      // same state as before
  Low,       // became low
  Recovered, // back above the threshold
};

// Edge from `was_low` to `low`.
Edge edge(bool was_low, bool low);

} // namespace mem_health
