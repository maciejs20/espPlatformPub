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

// Automatic light sleep allowed (since 0.62.0, cpu_clock::set_light_sleep): turning it off always is; turning it on
// not on a board with an Ethernet interface (the RMII EMAC holds an APB power management lock while it runs,
// esp_eth_mac_esp.c:715, so the chip never sleeps; a W5500 board is not checked, so refused too).
bool light_sleep_allowed(bool on, bool board_has_ethernet);

// Clock range handed to esp_pm_configure together with the light sleep switch: the range of the last accepted mode,
// or min = max = `start_mhz` (the start-up clock) while no mode was set, so the light sleep switch alone never
// changes the clock.
PmRange range_in_effect(bool mode_set, Mode mode, uint16_t start_mhz);

// Log text: "80", "160", "240", "auto", "?" outside the enum.
const char *mode_name(Mode mode);

}  // namespace cpu_clock
