// CPU clock function: hands the range of the mode to ESP-IDF power management (cpu_clock.h). Fixed clocks too:
// setCpuFrequencyMhz writes the clock past the power management tables, and the next mode switch would restore the
// table clock. Light sleep stays off unless the product turns it on (set_light_sleep, since 0.62.0). An SDK package
// without CONFIG_PM_ENABLE (before esp32-3.3.8-h-panel.2) still compiles, so a product on it can take later tags: set()
// then changes nothing and refuses.

#include "core/cpu_clock.h"

#include <esp_err.h>
#include <esp_pm.h>
#include <esp_private/esp_clk.h>
#include <sdkconfig.h>

#include <atomic>

#include "bsp/board.h"
#include "core/log.h"

namespace cpu_clock
{

namespace
{
constexpr const char *kTag = "cpu_clock";
// Marker of "no mode accepted yet" in s_mode.
constexpr uint8_t kNoMode = 0xFF;

// Last accepted mode (kNoMode before the first) and the light sleep switch. Written by the caller of set() or
// set_light_sleep() (any task), read by the next call and by the net task (light_sleep()); module statics in internal
// RAM, only load/store.
std::atomic<uint8_t> s_mode{kNoMode};
std::atomic<bool> s_light_sleep{false};

// Hands `range` and `light` to esp_pm_configure; true when accepted, a refusal is logged with `what`.
bool configure(const PmRange range, const bool light, const char *what)
{
#if CONFIG_PM_ENABLE
  const esp_pm_config_t config{.max_freq_mhz = range.max_mhz, .min_freq_mhz = range.min_mhz,
                               .light_sleep_enable = light};
  const esp_err_t err = esp_pm_configure(&config);
  if (err != ESP_OK)
  {
    LOGW(kTag, "%s refused: %s", what, esp_err_to_name(err));
    return false;
  }
  return true;
#else
  (void)range;
  (void)light;
  LOGW(kTag, "%s refused: SDK package without CONFIG_PM_ENABLE", what);
  return false;
#endif
}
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
  char what[24];
  snprintf(what, sizeof what, "mode %s", mode_name(mode));
  if (!configure(range, s_light_sleep.load(), what))
  {
    return false;
  }
  s_mode.store(static_cast<uint8_t>(mode));
  return true;
}

// See cpu_clock.h.
bool set_light_sleep(const bool on)
{
  if (!light_sleep_allowed(on, board::kNetOffer.eth))
  {
    LOGW(kTag, "light sleep refused: board with an Ethernet interface");
    return false;
  }
  const uint8_t mode = s_mode.load();
  const auto start_mhz = static_cast<uint16_t>(esp_clk_cpu_freq() / 1000000);
  const PmRange range = range_in_effect(mode != kNoMode, static_cast<Mode>(mode), start_mhz);
  if (!configure(range, on, on ? "light sleep on" : "light sleep off"))
  {
    return false;
  }
  s_light_sleep.store(on);
  LOGI(kTag, "light sleep %s", on ? "on" : "off");
  return true;
}

// See cpu_clock.h.
bool light_sleep()
{
  return s_light_sleep.load();
}

}  // namespace cpu_clock
