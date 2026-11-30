// Minute ring of the core idle shares and its window means (see cpu_avg.h).  Pure logic; one writer, readers under
// the caller's lock.

#include "cpu_avg.h"

namespace cpustats
{

namespace
{

constexpr uint64_t kUsPerMs = 1000u;
constexpr uint64_t kFull = 1000u; // per mille of one core

// Smaller of two values.
constexpr uint64_t smaller(uint64_t a, uint64_t b)
{
  return a < b ? a : b;
}

// Share `part` of `whole` in per mille, rounded to the nearest, at most kFull; 0 for an empty `whole`.
uint16_t share_permille(uint64_t part, uint64_t whole)
{
  if (whole == 0)
  {
    return 0;
  }
  return static_cast<uint16_t>(smaller((part * kFull + whole / 2u) / whole, kFull));
}

} // namespace

// See cpu_avg.h.  The minute is closed by the interval that reaches kAvgSlotMs, so a slot may be a little longer
// than a minute; its real length is kept and weighs it in mean().
void LoadAverages::add(uint64_t elapsed_us, const uint64_t (&idle_us)[kAvgCores])
{
  if (elapsed_us == 0)
  {
    return;
  }
  cur_us_ += elapsed_us;
  for (std::size_t c = 0; c < kAvgCores; ++c)
  {
    cur_idle_us_[c] += smaller(idle_us[c], elapsed_us);
  }
  if (cur_us_ < static_cast<uint64_t>(kAvgSlotMs) * kUsPerMs)
  {
    return;
  }
  slot_ms_[head_] = static_cast<uint32_t>(smaller(cur_us_ / kUsPerMs, UINT32_MAX));
  for (std::size_t c = 0; c < kAvgCores; ++c)
  {
    slot_idle_[c][head_] = share_permille(cur_idle_us_[c], cur_us_);
    cur_idle_us_[c] = 0;
  }
  cur_us_ = 0;
  head_ = (head_ + 1u) % kAvgSlots;
  count_ = count_ < kAvgSlots ? count_ + 1u : kAvgSlots;
}

// See cpu_avg.h: the partial minute, then the complete minutes from the newest, the last one cut to the window.
AvgWindow LoadAverages::mean(uint32_t window_ms) const
{
  AvgWindow out;
  uint64_t remaining = static_cast<uint64_t>(window_ms) * kUsPerMs;
  uint64_t total = 0;
  uint64_t idle[kAvgCores] = {};
  const uint64_t cur_part = smaller(cur_us_, remaining);
  if (cur_part > 0)
  {
    for (std::size_t c = 0; c < kAvgCores; ++c)
    {
      idle[c] += cur_idle_us_[c] * cur_part / cur_us_;
    }
    total += cur_part;
    remaining -= cur_part;
  }
  for (std::size_t k = 0; k < count_ && remaining > 0; ++k)
  {
    const std::size_t i = (head_ + kAvgSlots - 1u - k) % kAvgSlots;
    const uint64_t part = smaller(static_cast<uint64_t>(slot_ms_[i]) * kUsPerMs, remaining);
    for (std::size_t c = 0; c < kAvgCores; ++c)
    {
      idle[c] += slot_idle_[c][i] * part / kFull;
    }
    total += part;
    remaining -= part;
  }
  if (total == 0)
  {
    return out;
  }
  for (std::size_t c = 0; c < kAvgCores; ++c)
  {
    out.permille[c] = static_cast<uint16_t>(kFull - share_permille(idle[c], total));
  }
  out.covered_ms = static_cast<uint32_t>(smaller(total / kUsPerMs, UINT32_MAX));
  return out;
}

} // namespace cpustats
