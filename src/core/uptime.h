#pragma once

// Device uptime in whole seconds from the 64-bit ESP-IDF timer and its unit conversion (Z-933).
// Part of src/core. Any task, no lock. Arduino millis() is 32 bit on Xtensa and wraps after 49.7 days, so every
// uptime in seconds (status pages, a product's own uptime fields) reads this one function.

#include <cstdint>

#include <esp_timer.h>

namespace uptime
{

// Microseconds per millisecond: unit conversion of esp_timer_get_time(), the one copy for every module (Z-933).
constexpr std::int64_t kUsPerMs = 1000;

// Seconds since boot; monotonic, wraps only after 136 years. Any task.
inline std::uint32_t seconds()
{
  constexpr std::int64_t kUsPerS = 1000000;  // unit conversion
  return static_cast<std::uint32_t>(esp_timer_get_time() / kUsPerS);
}

}  // namespace uptime
