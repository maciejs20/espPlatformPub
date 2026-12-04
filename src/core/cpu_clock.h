// CPU clock function of the platform: fixed 80, 160 or 240 MHz, or auto (ESP-IDF dynamic frequency scaling), and the
// optional automatic light sleep (since 0.62.0). Optional: a product that never calls them keeps its fixed start-up
// clock and no light sleep. Every clock change of a product goes through it. Any task, never an ISR. Module state: the
// last accepted mode and the light sleep switch (atomics in internal RAM, load/store only).
#pragma once

#include "cpu_clock_plan.h"

namespace cpu_clock
{

// Sets the CPU clock through ESP-IDF power management; true when accepted, a failure is logged (also an SDK package
// without CONFIG_PM_ENABLE: nothing changes, false, one warning per call). Light sleep keeps its switch
// (set_light_sleep). Any task, never an ISR (esp_pm_configure logs and takes a critical section); safe on a PSRAM
// stack (no flash access). Calls are not serialized here: the last one wins, the caller owns its state.
bool set(Mode mode);

// Automatic light sleep on or off (since 0.62.0, default off): esp_pm_configure with light_sleep_enable and the clock
// range in effect (the last accepted mode, else the start-up clock on both ends); while on, the net task keeps the
// station in modem sleep (WIFI_PS_MIN_MODEM), which light sleep needs. True when accepted. Refused (false, logged,
// nothing changes) on a board with an Ethernet interface (light_sleep_allowed) and on a package without
// CONFIG_FREERTOS_USE_TICKLESS_IDLE (esp_pm_configure answers NOT_SUPPORTED, package esp32-3.3.8-h-panel.8 has it).
// Same threads and ordering as set().
bool set_light_sleep(bool on);

// True while automatic light sleep is on (last accepted set_light_sleep). Any task.
bool light_sleep();

}  // namespace cpu_clock
