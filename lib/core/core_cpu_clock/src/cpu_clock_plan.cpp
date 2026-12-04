// CPU clock values of the platform function: see cpu_clock_plan.h.
#include "cpu_clock_plan.h"

namespace cpu_clock
{

// Range of a mode for esp_pm_configure; {0, 0} outside the enum.
PmRange pm_range(const Mode mode)
{
  switch (mode)
  {
    case Mode::Mhz80:
      return PmRange{80, 80};
    case Mode::Mhz160:
      return PmRange{160, 160};
    case Mode::Mhz240:
      return PmRange{240, 240};
    case Mode::Auto:
      return PmRange{kAutoMinMhz, kAutoMaxMhz};
  }
  return PmRange{0, 0};
}

// Fixed clock lookup; `out` stays untouched when the value is not a fixed clock.
bool mode_from_mhz(const uint16_t mhz, Mode &out)
{
  switch (mhz)
  {
    case 80:
      out = Mode::Mhz80;
      return true;
    case 160:
      out = Mode::Mhz160;
      return true;
    case 240:
      out = Mode::Mhz240;
      return true;
    default:
      return false;
  }
}

// See header.
bool light_sleep_allowed(const bool on, const bool board_has_ethernet)
{
  return !on || !board_has_ethernet;
}

// See header.
PmRange range_in_effect(const bool mode_set, const Mode mode, const uint16_t start_mhz)
{
  if (mode_set)
  {
    return pm_range(mode);
  }
  return PmRange{start_mhz, start_mhz};
}

// Log text of a mode; "?" outside the enum.
const char *mode_name(const Mode mode)
{
  switch (mode)
  {
    case Mode::Mhz80:
      return "80";
    case Mode::Mhz160:
      return "160";
    case Mode::Mhz240:
      return "240";
    case Mode::Auto:
      return "auto";
  }
  return "?";
}

}  // namespace cpu_clock
