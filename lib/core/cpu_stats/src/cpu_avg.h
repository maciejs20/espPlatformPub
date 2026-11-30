#pragma once

// Load averages of the cores over 1 min, 15 min and 1 h (docs/contract.md section 18, since 0.11.0): the arithmetic
// of the always-running light sampler of src/core/cpu_load.  The sampler hands in, about once a second, how long the
// run-time clock advanced and how long each core's idle task ran in that interval; this class keeps per core a ring
// of 60 one-minute idle shares plus the current partial minute and answers the mean load over a window.
//
// Window mean: the newest data first – the current partial minute, then the complete minutes from the newest – until
// the window is covered; the oldest minute that only partly falls into the window counts with that part of its
// length (its load taken as even within the minute).  A window longer than the recorded time covers the recorded
// time.  Load = 1000 - idle share, in per mille of one core.
//
// Counters: the idle counters of FreeRTOS are configRUN_TIME_COUNTER_TYPE (32 or 64 bit) and wrap; counter_delta()
// takes the difference modulo the counter width, so a wrap between two samples does not matter as long as one
// interval is shorter than one wrap (about 71 min for 32 bits of microseconds).
//
// Pure logic: no SDK, no log, no RTOS.  Not thread-safe: one writer (the sampler) and readers under the caller's
// lock.  Native tests: test/native/core/test_cpu_avg.

#include <cstddef>
#include <cstdint>

namespace cpustats
{

constexpr std::size_t kAvgCores = 2;       // cores of the supported chips; the sampler checks it
constexpr std::size_t kAvgSlots = 60;      // complete minutes kept: the longest window is one hour
constexpr uint32_t kAvgSlotMs = 60000;     // length of one slot: one minute
constexpr std::size_t kAvgWindows = 3;     // windows of the result, in this order:
constexpr uint32_t kAvgWindowMs[kAvgWindows] = {60000u, 15u * 60000u, 60u * 60000u}; // 1 min, 15 min, 1 h

// Difference `now` - `prev` of a wrapping counter of type T (uint32_t or uint64_t), modulo its width.
template <typename T> constexpr uint64_t counter_delta(T prev, T now)
{
  return static_cast<T>(now - prev);
}

// Mean loads of one window: per core in per mille and the time the window covers.
struct AvgWindow
{
  uint16_t permille[kAvgCores] = {};
  uint32_t covered_ms = 0; // the window length, or less while less time is recorded; 0 = no data
};

// The minute ring of the idle shares of every core (see the file comment).
class LoadAverages
{
public:
  // Adds one interval of `elapsed_us` of the run-time clock in which the idle task of core c ran `idle_us[c]`
  // (clamped to `elapsed_us`).  An interval of 0 is ignored.  When the current minute reaches kAvgSlotMs it becomes
  // the newest complete minute (the oldest of a full ring goes) and a new minute starts.
  void add(uint64_t elapsed_us, const uint64_t (&idle_us)[kAvgCores]);

  // Mean load per core over the last `window_ms` (see the file comment).
  AvgWindow mean(uint32_t window_ms) const;

  // Complete minutes in the ring (0..kAvgSlots).
  std::size_t slots() const
  {
    return count_;
  }

private:
  uint32_t slot_ms_[kAvgSlots] = {};               // length of each complete minute (ms)
  uint16_t slot_idle_[kAvgCores][kAvgSlots] = {};  // idle share of each core in that minute (per mille)
  uint64_t cur_us_ = 0;                            // length of the current partial minute (us)
  uint64_t cur_idle_us_[kAvgCores] = {};           // idle time of each core in it (us)
  std::size_t head_ = 0;                           // index the next complete minute is written to
  std::size_t count_ = 0;                          // complete minutes in the ring
};

} // namespace cpustats
