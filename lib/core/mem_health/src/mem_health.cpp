// Internal memory and task stack health decisions (mem_health.h): strict "below the threshold" comparisons, the
// low/recovered edge and the "not measured yet" mark of the periodic figures.

#include "mem_health.h"

namespace mem_health
{

// Low when either internal figure is strictly below its threshold.
bool heap_low(std::uint32_t free_bytes, std::uint32_t largest, const Thresholds &t)
{
  return free_bytes < t.free_min || largest < t.block_min;
}

// Low when the free stack is strictly below the threshold.
bool stack_low(std::uint32_t stack_free, const Thresholds &t)
{
  return stack_free < t.stack_min;
}

// Not running: no figure, not low; running: the free stack against the threshold.
bool task_stack_low(bool running, std::uint32_t min_free, const Thresholds &t)
{
  return running && stack_low(min_free, t);
}

// Measured unless it is the kBlockNotMeasured mark.
bool block_measured(std::uint32_t value)
{
  return value != kBlockNotMeasured;
}

// Measured unless it is the kStackNotMeasured mark.
bool stack_measured(std::uint32_t value)
{
  return value != kStackNotMeasured;
}

// Edge only when the state changes.
Edge edge(bool was_low, bool low)
{
  if (was_low == low)
  {
    return Edge::None;
  }
  return low ? Edge::Low : Edge::Recovered;
}

} // namespace mem_health
