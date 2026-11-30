#pragma once

// Load of the cores and tasks from the FreeRTOS run-time counters (run-time stats), shared by the products
// (docs/contract.md section 18).
//
// init() once at start (before the web server) creates a periodic esp_timer: every cfg::kCpuLoadPeriodMs the
// esp_timer task (core 0, CONFIG_ESP_TIMER_TASK_AFFINITY_CPU0) takes a sample with uxTaskGetSystemState().
// That call walks all task lists inside a kernel critical section (xPortEnterCriticalTimeout in the firmware
// image): interrupts of the calling core are masked meanwhile.  On core 1 it held off an RGB display's bounce-buffer
// interrupt every 2 s (Z-200, hypothesis: screen artefacts); on core 0 it does not touch that interrupt.
// The longest walk is logged at debug level on every new maximum (op. 2026-11-01, routine maxima cluttered the log).
// The work buffers (task states, samples, loads of one window) are allocated, PSRAM first, when the sampling starts
// and freed when it pauses; only the published result is static.
// The walk still holds the kernel lock about 2 ms (0.2.5 board log), which a display interrupt on core 1 may need
// (Z-200): the sample runs only while the load was requested (note_viewed(), the status reply) within
// cfg::kCpuLoadViewWindowMs; otherwise there is no walk and the result is empty, so the first request after a
// pause sees an empty "cpu" and the next one (after two periods) the load.
// Load averages (0.11.0): a second timer runs always, every second, and reads only the idle run-time counter of each
// core (ulTaskGetIdleRunTimeCounterForCore(), no task walk, no kernel lock beyond the read); the 1 min / 15 min / 1 h
// means of each core go into the rows of "cores" whenever the load is shown (lib/core/cpu_stats cpu_avg.h).
// Time per CPU clock (0.17.0): fill_cpu() also reads the power management mode statistics (esp_pm_dump_locks(),
// CONFIG_PM_PROFILING) into "clock"; absent where the image lacks the option (esp32) or the text does not parse.
// snapshot() returns a copy of the last window's result - safe from any task.
//
// Core load = 1000 - the share of its idle task.  FreeRTOS adds interrupt time to the interrupted task, so an
// interrupt that lands mostly in the idle time of a core (an RGB display's frame copy) understates that core's load.
//
// The result type and its JSON are pure logic in lib/core/core_cpu_load, the per-window arithmetic in
// lib/core/cpu_stats.

#include <ArduinoJson.h>

#include "cpu_load_json.h"

namespace cpu_load
{

using cpuload::kCores;
using cpuload::kNameMax;
using cpuload::kTopTasks;
using TaskLoad = cpuload::TaskLoad;
using Snapshot = cpuload::Snapshot;
using CoreLabel = cpuload::CoreLabel;

// Creates the result lock and starts the periodic sampling timer.  Setup, once, before the first snapshot().
void init();

// Copy of the last window's result; when the lock stays busy an empty result with read_ok false.  Any task.
Snapshot snapshot();

// Marks that someone looks at the load now (the status reply): keeps the sampling running for
// cfg::kCpuLoadViewWindowMs.  Any task; lock-free.
void note_viewed();

// Fills the product's "cpu" object of its status reply (docs/contract.md section 18): marks the load as viewed, then
// writes the snapshot with cpuload::fill_json() (`label` = the product's core label hook, nullptr = none) and, with
// CONFIG_PM_PROFILING, the "clock" object (time per CPU clock, lib/core/core_cpu_load pm_stats.h).  Any task
// (the web server task in practice); waits for the result lock at most cfg::kCpuLoadSnapshotWaitMs.
void fill_cpu(JsonObject o, CoreLabel label = nullptr);

} // namespace cpu_load
