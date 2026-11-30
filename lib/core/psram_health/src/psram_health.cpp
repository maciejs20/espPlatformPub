// PSRAM health decisions (psram_health.h): low-memory threshold and the one boot report.

#include "psram_health.h"

namespace psram_health
{

// No PSRAM (total 0) is not "low": the board then has no PSRAM heap to warn about.
bool is_low(std::size_t total, std::size_t free, std::size_t threshold)
{
  return total > 0 && free < threshold;
}

// Once: after the start and the delay, or at the deadline.
bool should_report(bool &reported, bool started, std::uint32_t now_ms, std::uint32_t after_ms,
                   std::uint32_t max_ms)
{
  if (reported)
  {
    return false;
  }
  if ((started && now_ms >= after_ms) || now_ms >= max_ms)
  {
    reported = true;
    return true;
  }
  return false;
}

// One bit per stage; a reached stage is due once.
bool StageOnce::due(std::uint8_t stage, bool reached)
{
  if (stage >= 32 || !reached || done(stage))
  {
    return false;
  }
  mask_ |= (1u << stage);
  return true;
}

// Bit of `stage` set.
bool StageOnce::done(std::uint8_t stage) const
{
  return stage < 32 && (mask_ & (1u << stage)) != 0;
}

} // namespace psram_health
