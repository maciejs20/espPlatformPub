// CPU clock function of the platform: fixed 80, 160 or 240 MHz, or auto (ESP-IDF dynamic frequency scaling). Optional:
// a product that never calls it keeps its fixed start-up clock. Every clock change of a product goes through it.
// Any task, never an ISR. No module state.
#pragma once

#include "cpu_clock_plan.h"

namespace cpu_clock
{

// Sets the CPU clock through ESP-IDF power management; true when accepted, a failure is logged (also an SDK package
// without CONFIG_PM_ENABLE: nothing changes, false, one warning per call). Any task, never an ISR
// (esp_pm_configure logs and takes a critical section); safe on a PSRAM stack (no flash access). Calls are not
// serialized here: the last one wins, the caller owns its state.
bool set(Mode mode);

}  // namespace cpu_clock
