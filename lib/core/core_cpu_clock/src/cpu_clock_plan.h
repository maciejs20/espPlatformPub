// CPU clock values of the platform function (src/core/cpu_clock.h): modes, power management range, log names.
// Pure logic without state: usable from any task.
#pragma once

#include <cstdint>

namespace cpu_clock
{

// Clock a product can ask for: a fixed clock or ESP-IDF dynamic frequency scaling.
enum class Mode : uint8_t
{
  Mhz80,
  Mhz160,
  Mhz240,
  Auto
};

// Clock limits handed to esp_pm_configure.
struct PmRange
{
  uint16_t min_mhz;
  uint16_t max_mhz;
};

// Auto limits: chip facts, not product tuning (min keeps the PLL and APB 80 MHz, max is the top clock of esp32 and
// esp32s3).
inline constexpr uint16_t kAutoMinMhz = 80;
inline constexpr uint16_t kAutoMaxMhz = 240;

// Range for esp_pm_configure: min = max for a fixed clock, the auto limits for Auto. A value outside the enum gives
// {0, 0}.
PmRange pm_range(Mode mode);

// Mode of a fixed clock; false, `out` untouched, for any other value.
bool mode_from_mhz(uint16_t mhz, Mode &out);

// Log text: "80", "160", "240", "auto", "?" outside the enum.
const char *mode_name(Mode mode);

}  // namespace cpu_clock
