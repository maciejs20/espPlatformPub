#pragma once

// Task creation with the stack placement of cfg::TaskSpec (0.2.7, operator decision 2026-10-14: radical SRAM
// reduction): a task with `psram_stack` gets its stack from PSRAM (xTaskCreatePinnedToCoreWithCaps, allowed by
// CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM of the SDK), every other one from internal RAM as before.  When PSRAM
// has no block the stack falls back to internal RAM with a warning, so the task still starts.  On a board without
// PSRAM (board::kPlacement) no task asks for a PSRAM stack and the PSRAM path is compiled out.
// Also lists the stacks of the firmware tasks (size, memory, lowest free) for the memory page.
//
// Threads: start() from setup() (or the task that owns the module start), never from an interrupt; stacks() from
// any task (reads FreeRTOS task data only).  The tasks never delete themselves, so vTaskDeleteWithCaps() is not
// needed.

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cstddef>
#include <cstdint>

#include "app/app_config.h"
#include "app/platform_lists.h"

namespace task_start
{

// Creates the task of `spec` running `fn(arg)`; `handle` (may be null) receives its handle.  Returns false
// (logged with the internal RAM figures) when neither memory had the stack.
bool start(const cfg::TaskSpec &spec, TaskFunction_t fn, void *arg, TaskHandle_t *handle);

// Tasks of the product's stack list (PLATFORM_KNOWN_STACKS): the most rows stacks() fills (since 0.25.1; the memory
// page had a fixed 12 and dropped the last row of a longer list).
#define TASK_START_COUNT_ONE(...) +1
inline constexpr std::size_t kKnownStacks = 0 PLATFORM_KNOWN_STACKS(TASK_START_COUNT_ONE);
#undef TASK_START_COUNT_ONE

// One task stack for the memory page.
struct StackInfo
{
  const char *name = "";
  std::uint32_t bytes = 0;      // configured size
  std::uint32_t min_free = 0;   // lowest free stack since the start (high water mark)
  bool running = false;         // the task exists
  bool in_psram = false;        // the stack is in PSRAM
};

// Fills up to `max` rows of `out` with the stacks of the firmware tasks of this board (ui only with a display, net,
// the CLU task, logcon, cluplug, cluio, httpd, loopTask, mqtt_task, tfsniff only in the TF-Bus sniff build, tfbus
// only in the tfbus image, portal); returns the number of rows.
std::size_t stacks(StackInfo *out, std::size_t max);

} // namespace task_start
