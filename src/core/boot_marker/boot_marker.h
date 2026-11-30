#pragma once

// Boot markers (Z-870, op. 2026-10-28): detects an NVS erased under existing files (the Arduino core erases the whole
// NVS partition when nvs_flash_init() fails, the settings and the Secret Key are gone) by a marker key in its own NVS
// namespace plus a marker file on LittleFS (lib/core/core_boot_mark).
//
// check() once in setup() after config_store::init() and core_fs::init(); mark_started() once at the end of setup();
// state() from any task (written once by check()).

#include "boot_mark.h"

namespace boot_marker
{

// Reads both markers and classifies this start; logs an erased NVS.  loopTask (setup) only.
void check();

// Writes both markers after a successful start (only the missing ones).  loopTask (setup) only.
void mark_started();

// Result of check(); FirstStart before it ran.  Any task.
boot_mark::State state();

} // namespace boot_marker
