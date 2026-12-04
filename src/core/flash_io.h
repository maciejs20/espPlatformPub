#pragma once

// Flash I/O task (op. 2026-12-04, Z-1014): lets a task with its stack in PSRAM use LittleFS and NVS on a plain ESP32.
// There every flash operation, reads included, disables the cache and ESP-IDF asserts when the calling stack is in
// PSRAM (spi_flash/cache_utils.c:127).  LittleFS and NVS reach flash only through five esp_partition functions; the
// shared build flags (platformio_common.ini, build_flags) wrap them with -Wl,--wrap= and every call asks
// lib/core/core_flash_route for its route: a caller on a PSRAM stack of such a board posts the call to this task
// (internal stack) and waits for its result; every other caller runs the ESP-IDF function itself.  On a board that
// needs no proxy (board_model::flash_proxy false: an ESP32-S3, or no PSRAM stack) every call goes straight on and
// start() creates no task.
//
// The caller's buffer passes without a copy: ESP-IDF copies a buffer outside internal RAM through its own bounce
// buffer (esp_flash_api.c:946-994 reads, :1117-1145 writes).  A caller waits at most cfg::kFlashIoTimeoutMs; past it
// the device restarts with the reason given to start(), because the task may still hold pointers into the caller's
// stack.
//
// Threads: start() once from setup(), before the first task with a PSRAM stack; the wrapped functions from any task.

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/supervisor.h"

namespace flash_io
{

// True when this board routes the flash calls of PSRAM stacks through the task (board_model::flash_proxy of the
// board's chip and cfg::kPsramStacks); the product expects the task only then.
inline constexpr bool kNeeded = board_model::flash_proxy(board::kSpec.chip, cfg::kPsramStacks);

// Starts the flash I/O task (cfg::kTaskFlashIo) when the board needs it, registered with the supervisor as `task`;
// a caller whose request times out restarts with `reason`.  Returns false (logged) when the task could not start: a
// call from a PSRAM stack is then refused with ESP_ERR_INVALID_STATE.  True without a task on a board without the
// proxy (kNeeded false).  setup() only.
bool start(supervisor::Task task, supervisor::RestartReason reason);

} // namespace flash_io
