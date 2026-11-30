// CPU clock function: hands the range of the mode to ESP-IDF power management (cpu_clock.h). Fixed clocks too:
// setCpuFrequencyMhz writes the clock past the power management tables, and the next mode switch would restore the
// table clock. Light sleep stays off. An SDK package without CONFIG_PM_ENABLE (before esp32-3.3.8-h-panel.2) still
// compiles, so a product on it can take later tags: set() then changes nothing and refuses.

#include "core/cpu_clock.h"

#include <esp_err.h>
#include <esp_pm.h>
#include <sdkconfig.h>

#include "core/log.h"

namespace cpu_clock
{

namespace
{
constexpr const char *kTag = "cpu_clock";
}  // namespace

// See cpu_clock.h.
bool set(const Mode mode)
{
  const PmRange range = pm_range(mode);
  if (range.min_mhz == 0)
  {
    LOGW(kTag, "unknown mode %s refused", mode_name(mode));
    return false;
  }
#if CONFIG_PM_ENABLE
  const esp_pm_config_t config{.max_freq_mhz = range.max_mhz, .min_freq_mhz = range.min_mhz,
                               .light_sleep_enable = false};
  const esp_err_t err = esp_pm_configure(&config);
  if (err != ESP_OK)
  {
    LOGW(kTag, "mode %s refused: %s", mode_name(mode), esp_err_to_name(err));
    return false;
  }
  return true;
#else
  LOGW(kTag, "mode %s refused: SDK package without CONFIG_PM_ENABLE", mode_name(mode));
  return false;
#endif
}

}  // namespace cpu_clock
