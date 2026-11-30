// Boot memory report (mem_report.h): heap figures of the internal RAM and PSRAM (internal only on a board without
// PSRAM), and the per-region tally of a walk of the internal heaps (lib/core/mem_registry HeapRegions).  The walk
// runs in the esp_timer task (core 0, CR-4): on core 1 it would delay the RGB bounce interrupt (Z-200 pattern); the
// caller waits for it.

#include "core/mem_report.h"

#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "app/app_config.h"
#include "core/heap_timing.h"
#include "core/log.h"
#include "core/psram.h"
#include "heap_regions.h"

namespace mem_report
{
namespace
{

constexpr const char *kTag = "mem";
// Internal RAM as the heap API sees it (byte-addressable internal memory).
constexpr std::uint32_t kInternalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
// Timed heap walks of the boot report (heap_timing.h).
heap_timing::Site s_largest_site{"mem_report largest"};
heap_timing::Site s_walk_site{"mem_report walk"};
// One-shot timer of the report, its done semaphore (static, internal RAM) and the stage it reports.  Created by the
// first log_stage (boot, one caller at a time); a failure is logged once and the later stages log the totals only.
esp_timer_handle_t s_timer = nullptr;
SemaphoreHandle_t s_done = nullptr;
StaticSemaphore_t s_done_buf;
bool s_setup_failed = false;
const char *s_stage = "";

// Walker callback: adds one block to the tally passed as `user`.  Runs under the heap lock: no logging, no
// allocation.
bool add_block(walker_heap_into_t heap, walker_block_info_t block, void *user)
{
  static_cast<mem_registry::HeapRegions *>(user)->add(static_cast<std::uintptr_t>(heap.start),
                                                        static_cast<std::uintptr_t>(heap.end), block.size,
                                                        block.used);
  return true;
}

// The full report of `stage`: totals first (cheap), then the region walk; the tally lives on the stack of the
// running task (about 170 B).
void report(const char *stage)
{
  const auto free = static_cast<unsigned>(heap_caps_get_free_size(kInternalCaps));
  const auto largest = static_cast<unsigned>(heap_timing::largest_free_block(kInternalCaps, s_largest_site));
  const auto min = static_cast<unsigned>(heap_caps_get_minimum_free_size(kInternalCaps));
  // A board without PSRAM has no PSRAM figure in the line (not a 0).
  if constexpr (psram::kEnabled)
  {
    LOGI(kTag, "%s: internal free %u B, largest %u B, min %u B; PSRAM free %u B", stage, free, largest, min,
         static_cast<unsigned>(psram::sizes().free));
  }
  else
  {
    LOGI(kTag, "%s: internal free %u B, largest %u B, min %u B", stage, free, largest, min);
  }
  mem_registry::HeapRegions regions;
  heap_timing::walk(kInternalCaps, add_block, &regions, s_walk_site);
  // One line per region: a log entry holds at most cfg::kLogTextMax characters.
  for (std::size_t i = 0; i < regions.count(); ++i)
  {
    const mem_registry::HeapRegion &r = regions.at(i);
    LOGI(kTag, "%s: region %08x+%u B free %u B, largest %u B", stage, static_cast<unsigned>(r.start),
         static_cast<unsigned>(r.end - r.start), static_cast<unsigned>(r.free), static_cast<unsigned>(r.largest));
  }
}

// The O(1) totals only (no walk on the caller's core), when the timer cannot run the report.
void report_totals(const char *stage)
{
  const auto free = static_cast<unsigned>(heap_caps_get_free_size(kInternalCaps));
  const auto min = static_cast<unsigned>(heap_caps_get_minimum_free_size(kInternalCaps));
  if constexpr (psram::kEnabled)
  {
    LOGI(kTag, "%s: internal free %u B, min %u B; PSRAM free %u B (no walk)", stage, free, min,
         static_cast<unsigned>(psram::sizes().free));
  }
  else
  {
    LOGI(kTag, "%s: internal free %u B, min %u B (no walk)", stage, free, min);
  }
}

// esp_timer callback (esp_timer task, core 0): the report of s_stage, then the caller is released.
void on_timer(void *)
{
  report(s_stage);
  xSemaphoreGive(s_done);
}

// Creates the semaphore and the timer once; false (logged once) when either fails.
bool ensure_timer()
{
  if (s_timer != nullptr)
  {
    return true;
  }
  if (s_setup_failed)
  {
    return false;
  }
  s_done = xSemaphoreCreateBinaryStatic(&s_done_buf);
  esp_timer_create_args_t args = {};
  args.callback = on_timer;
  args.dispatch_method = ESP_TIMER_TASK;
  args.name = "mem_report";
  const esp_err_t err = s_done != nullptr ? esp_timer_create(&args, &s_timer) : ESP_ERR_NO_MEM;
  if (err != ESP_OK)
  {
    s_setup_failed = true;
    s_timer = nullptr;
    LOGE(kTag, "report timer not created: %s; totals only", esp_err_to_name(err));
    return false;
  }
  return true;
}

} // namespace

// Runs the report in the esp_timer task and waits for it (cfg::kMemReportWaitMs), so each figure belongs to its
// stage; without the timer, on a start failure or a timeout only the totals are logged here.
void log_stage(const char *stage)
{
  if (!ensure_timer())
  {
    report_totals(stage);
    return;
  }
  // A give left by a report that ended after its caller's timeout must not release this one: drain it without
  // waiting; the result (taken or nothing there) does not matter.
  (void)xSemaphoreTake(s_done, 0);
  s_stage = stage;
  const esp_err_t err = esp_timer_start_once(s_timer, 0);
  if (err != ESP_OK)
  {
    LOGW(kTag, "%s: report timer not started: %s", stage, esp_err_to_name(err));
    report_totals(stage);
    return;
  }
  if (xSemaphoreTake(s_done, pdMS_TO_TICKS(cfg::kMemReportWaitMs)) != pdTRUE)
  {
    LOGW(kTag, "%s: report not done in %u ms", stage, static_cast<unsigned>(cfg::kMemReportWaitMs));
    report_totals(stage);
  }
}

} // namespace mem_report
