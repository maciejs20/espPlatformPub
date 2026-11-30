// Supervisor checks of the app loop: internal memory shortage (thresholds of the board spec, logged on a state change,
// restart after it lasts cfg::kHeapLowRestartMs), task stacks below cfg::kStackMinFreeBytes (logged on a state
// change) and the
// decay of the crash streak after a stable run.  The largest free internal block (a heap walk under the heap lock)
// is measured by an esp_timer on core 0, never in the app loop on core 1, where it held off the RGB screen
// interrupt (Z-200); the app loop reads the last result.  The web routes read the same block figure and the free
// stacks of the last check instead of walking per request (Z-726).

#include "core/supervisor.h"

#include "core/supervisor/state.h"

#include <Arduino.h>
#include <esp_err.h>
#include <cstring>
#include "app/app_config.h"
#include "core/heap_timing.h"
#include "core/log.h"
#include <esp_heap_caps.h>
#include <esp_timer.h>

#include <atomic>

#include "cpu_stats.h"
#include "mem_health.h"

namespace supervisor
{

namespace
{

constexpr uint32_t kInternalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;

// Largest free internal block from the last timer measurement; written by the esp_timer task, read by the app
// loop and httpd (load/store only, internal RAM).  mem_health::kBlockNotMeasured (UINT32_MAX) until the first
// measurement: no shortage is assumed.
std::atomic<uint32_t> s_largest_block{mem_health::kBlockNotMeasured};
// Live walk of internal_largest_block() before the first timer measurement (httpd).
heap_timing::Site s_live_walk_site{"api internal largest"};
// Timed block walk (esp_timer task only; heap_timing.h logs a new maximum with the core, Z-200/Z-507) and the
// longest free-size read so far [us] (app loop only); both log a new maximum at debug level (op. 2026-11-01, routine
// maxima cluttered the log).
heap_timing::Site s_block_walk_site{"supervisor largest"};
uint32_t s_free_read_us_max = 0;
esp_timer_handle_t s_block_timer = nullptr;
bool s_block_timer_failed = false; // app loop only: a failed start is logged once and not retried

// esp_timer callback (esp_timer task, core 0): measures the largest free internal block (timed walk).
void on_block_timer(void *)
{
  s_largest_block.store(static_cast<uint32_t>(heap_timing::largest_free_block(kInternalCaps, s_block_walk_site)));
}

// Starts the periodic block measurement once (app loop, first heap check); a failure is logged once and the
// check works on the free size alone.
void start_block_timer()
{
  if (s_block_timer != nullptr || s_block_timer_failed)
  {
    return;
  }
  esp_timer_create_args_t args = {};
  args.callback = on_block_timer;
  args.dispatch_method = ESP_TIMER_TASK;
  args.name = "heap_block";
  args.skip_unhandled_events = true;
  esp_err_t err = esp_timer_create(&args, &s_block_timer);
  if (err == ESP_OK)
  {
    err = esp_timer_start_periodic(s_block_timer, static_cast<uint64_t>(cfg::kHeapBlockCheckPeriodMs) * 1000u);
  }
  if (err != ESP_OK)
  {
    s_block_timer_failed = true;
    LOGE(internal::kTag, "largest-block timer not started: %s", esp_err_to_name(err));
  }
}

// Stack state of each supervised task (index = Task) and of httpd (last index) at the last check.  App loop only.
bool s_stack_was_low[internal::kMaxTasks + 1] = {};

// Stores the free stack of task `h` in slot `slot` for the web routes and logs a task whose free stack crossed
// cfg::kStackMinFreeBytes, once per state change (LOGW low, LOGI recovered; a high-water mark only falls, so a recovery
// means a new task with the same slot).  App loop.
void note_stack(uint8_t slot, const char *name, TaskHandle_t h)
{
  if (h == nullptr)
  {
    internal::s_stack_free[slot].store(mem_health::kStackNotMeasured);
    return;
  }
  const uint32_t free_b = internal::stack_free_bytes(h);
  // The figure the web routes show until the next check (Z-726); a full stack (0) is never stored as measured.
  internal::s_stack_free[slot].store(free_b);
  const bool low = mem_health::stack_low(free_b, cfg::kMemThresholds);
  const mem_health::Edge e = mem_health::edge(s_stack_was_low[slot], low);
  s_stack_was_low[slot] = low;
  if (e == mem_health::Edge::Low)
  {
    LOGW(internal::kTag, "task %s stack low: %u B free (limit %u B)", name, static_cast<unsigned>(free_b),
         static_cast<unsigned>(cfg::kStackMinFreeBytes));
  }
  else if (e == mem_health::Edge::Recovered)
  {
    LOGI(internal::kTag, "task %s stack back above the limit: %u B free", name, static_cast<unsigned>(free_b));
  }
}

// Checks the stacks of every supervised task and of httpd (heap check period).  App loop.
void stack_watch()
{
  for (uint8_t t = 0; t < internal::kTaskCount; ++t)
  {
    note_stack(t, internal::task_name(t), internal::s_task_handles[t]);
  }
  note_stack(internal::kTaskCount, "httpd", xTaskGetHandle("httpd"));
}

} // namespace

namespace internal
{

std::atomic<uint32_t> s_stack_free[kMaxTasks + 1] = {};

// Every cfg::kHeapCheckPeriodMs checks free internal memory (O(1) read) and the last measured largest block; logs
// the start and end of a shortage and restarts when it lasts too long.  App loop.
void heap_watchdog(uint32_t now)
{
  if (now - s_last_heap_check_ms < cfg::kHeapCheckPeriodMs)
  {
    return;
  }
  s_last_heap_check_ms = now;
  start_block_timer();
  const int64_t start = esp_timer_get_time();
  const size_t free_b = heap_caps_get_free_size(kInternalCaps);
  const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - start);
  if (cpustats::note_max(s_free_read_us_max, us))
  {
    LOGD(kTag, "free-size read: new max %lu us", static_cast<unsigned long>(us));
  }
  const size_t largest = s_largest_block.load();
  stack_watch();
  const bool low =
      mem_health::heap_low(static_cast<uint32_t>(free_b), static_cast<uint32_t>(largest), cfg::kMemThresholds);
  const uint32_t low_since = s_heap_low_since_ms.load();
  if (!low)
  {
    if (low_since != 0)
    {
      LOGI(kTag, "internal memory back to normal: free=%u largest=%u", static_cast<unsigned>(free_b),
           static_cast<unsigned>(largest));
      s_heap_low_since_ms.store(0);
    }
    return;
  }
  if (low_since == 0)
  {
    // 0 means "no shortage": a millis() of 0 is moved by 1 ms.
    s_heap_low_since_ms.store(now != 0 ? now : 1);
    LOGW(kTag, "internal memory low: free=%u largest=%u", static_cast<unsigned>(free_b),
         static_cast<unsigned>(largest));
    return;
  }
  if (now - low_since > cfg::kHeapLowRestartMs)
  {
    restart_now(RestartReason::HeapLow);
  }
}

// Clears the crash-loop escalation counters (crash streak, per-subsystem counts, fault restart streak) after
// cfg::kCrashStreakResetAfterMs of stable run since setup; the decision of the running boot stays.  App loop.
void crash_streak_decay(uint32_t now)
{
  if (s_setup_done_ms == 0 || (now - s_setup_done_ms) <= cfg::kCrashStreakResetAfterMs ||
      crash_escalation::is_clear(counters_from_rtc()))
  {
    return;
  }
  LOGI(kTag, "stable for %lu min, crash counters cleared",
       static_cast<unsigned long>(cfg::kCrashStreakResetAfterMs / 60000));
  crash_escalation::Counters c = counters_from_rtc();
  crash_escalation::clear(c);
  portENTER_CRITICAL(&s_header_mux);
  counters_to_rtc(c);
  s_rtc.level = static_cast<uint8_t>(crash_escalation::Level::Normal);
  header_commit();
  portEXIT_CRITICAL(&s_header_mux);
}

} // namespace internal

#include "core/supervisor/import.inc"

// True during an internal memory shortage.  Any task.
bool heap_low()
{
  return s_heap_low_since_ms.load() != 0;
}

// Largest free internal block of the last timer measurement; a timed live walk before the first one.  httpd (the
// live walk's site belongs to it).
uint32_t internal_largest_block()
{
  const uint32_t v = s_largest_block.load();
  return mem_health::block_measured(v) ? v
                                       : static_cast<uint32_t>(heap_timing::largest_free_block(kInternalCaps,
                                                                                               s_live_walk_site));
}

} // namespace supervisor
