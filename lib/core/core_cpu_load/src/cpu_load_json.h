#pragma once

// Result of the CPU load sampler (src/core/cpu_load) and the JSON object a product puts into its status reply
// (docs/contract.md section 18).  Pure logic: no SDK, no log, no RTOS; a call reads only its arguments, so any thread.
// Native tests: test/native/core/test_core_cpu_load.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "cpu_avg.h"

namespace cpuload
{

constexpr size_t kCores = 2;     // cores of the supported chips (ESP32, ESP32-S3); the sampler checks it
constexpr size_t kTopTasks = 12; // tasks in the result, by load descending
constexpr size_t kNameMax = 16;  // configMAX_TASK_NAME_LEN in ESP-IDF; the sampler checks it
static_assert(kCores == cpustats::kAvgCores, "cpuload: the averages keep another number of cores");
// JSON keys of the averages, in the window order of cpustats::kAvgWindowMs (1 min, 15 min, 1 h).
constexpr const char *kAvgKeys[cpustats::kAvgWindows] = {"m1", "m15", "h1"};

// Load of one task in the last window.
struct TaskLoad
{
  char name[kNameMax] = {};
  int8_t core = -1;      // pinned core; -1 = any
  uint8_t prio = 0;      // FreeRTOS priority at the sample (uxCurrentPriority, incl. priority inheritance)
  uint16_t permille = 0; // 1000 = one whole core
};

// Result of the last window.
struct Snapshot
{
  bool valid = false; // false until the first window ends
  uint32_t window_ms = 0;
  uint16_t core_permille[kCores] = {};
  TaskLoad tasks[kTopTasks];
  size_t task_count = 0; // by load, descending
  bool read_ok = true;   // false = the result lock stayed busy: the fields are empty, not a zero load
  // Load averages (0.11.0, the always-running sampler): per core and window (kAvgKeys order) in per mille, the
  // seconds the longest window covers; avg_valid false until the averages sampler took its first interval.
  bool avg_valid = false;
  uint16_t avg_permille[kCores][cpustats::kAvgWindows] = {};
  uint32_t avg_covered_s = 0;
};

// Product hook: the label of core `core` (text that lives for the whole run, e.g. a literal).  nullptr = no labels.
using CoreLabel = const char *(*)(uint8_t core);

// Writes `s` into `o`: {"busy": true} alone when the lock stayed busy, nothing while not valid, else "window_ms",
// "cores_permille" (one number per core), "cores" (per core {"core", "label", "permille"}; without `label` when
// `label` is nullptr; with `avg_valid` also "avg_permille" {"m1", "m15", "h1"} and "avg_covered_s") and "tasks"
// ({"name", "core", "prio", "permille"} by load descending).
void fill_json(JsonObject o, const Snapshot &s, CoreLabel label);

} // namespace cpuload
