// Supervisor diagnostics for the web API: the task table (core, free stack of the last stack check of the app loop,
// stack below the board threshold),
// the reset, crash and OTA state with the stages of the previous run after a crash, and the crash-loop escalation
// object. Called from the httpd task; reads copies and atomics.

#include "core/supervisor.h"

#include "core/supervisor/state.h"

#include <Arduino.h>
#include <esp_err.h>
#include <cstring>
#include "app/app_config.h"
#include "core/log.h"

namespace supervisor
{

namespace internal
{

// Lowest free stack of task `h` in bytes (ESP-IDF counts bytes); 0 for no task.
uint32_t stack_free_bytes(TaskHandle_t h)
{
  // ESP-IDF: wynik w bajtach (nie w słowach jak w czystym FreeRTOS)
  return h != nullptr ? static_cast<uint32_t>(uxTaskGetStackHighWaterMark(h)) : 0;
}

// Last checked free stack of slot `slot`, or the live high-water mark of `h` before the first check of the slot.
uint32_t stack_free_now(uint8_t slot, TaskHandle_t h)
{
  const uint32_t v = s_stack_free[slot].load();
  return mem_health::stack_measured(v) ? v : stack_free_bytes(h);
}

// Adds the row of task `h` in slot `slot` (name, core or "any", free stack of the last stack check and whether it is
// below cfg::kStackMinFreeBytes) to `out`; nothing for a task that does not exist.
void add_task_row(JsonArray out, uint8_t slot, const char *name, TaskHandle_t h)
{
  if (h == nullptr)
  {
    return;
  }
  JsonObject o = out.add<JsonObject>();
  o["name"] = name;
  const BaseType_t core = xTaskGetCoreID(h);
  if (core == tskNO_AFFINITY)
  {
    o["core"] = "any";
  }
  else
  {
    o["core"] = static_cast<int>(core);
  }
  const uint32_t free_b = stack_free_now(slot, h);
  o["stack_free"] = free_b;
  o["stack_low"] = mem_health::stack_low(free_b, cfg::kMemThresholds);
}

} // namespace internal

#include "core/supervisor/import.inc"

// API name of a restart reason ("?" when out of range).
const char *restart_reason_name(RestartReason r)
{
  const uint8_t i = static_cast<uint8_t>(r);
  return i < static_cast<uint8_t>(RestartReason::Count) ? kRestartNames[i] : "?";
}

// True when any supervised task or httpd is below the stack threshold (figures of the last stack check of the app
// loop, live before it).
bool stack_low()
{
  for (uint8_t t = 0; t < kTaskCount; ++t)
  {
    if (s_task_handles[t] != nullptr &&
        mem_health::stack_low(stack_free_now(t, s_task_handles[t]), cfg::kMemThresholds))
    {
      return true;
    }
  }
  const TaskHandle_t httpd = xTaskGetHandle("httpd");
  return httpd != nullptr && mem_health::stack_low(stack_free_now(kTaskCount, httpd), cfg::kMemThresholds);
}

// Fills the task table: every supervised task and the httpd task (free stack of the last stack check).
void fill_tasks(JsonArray out)
{
  for (uint8_t t = 0; t < kTaskCount; ++t)
  {
    add_task_row(out, t, task_name(t), s_task_handles[t]);
  }
  add_task_row(out, kTaskCount, "httpd", xTaskGetHandle("httpd"));
}

// Fills the crash-loop escalation object (docs/api.md, device.safe_mode): `active` (anything left out, the old
// boolean), level, disabled parts, web/net/settings mode, the culprit task and subsystem, the counters (cleared after
// a stable run while the decision of this boot stays), the seconds until the retry restart (0 = none pending) and the
// restarts refused in Rescue.
void fill_safe_mode(JsonObject out)
{
  out["active"] = s_decision.level != crash_escalation::Level::Normal;
  out["level"] = crash_escalation::level_name(s_decision.level);
  JsonArray off = out["disabled"].to<JsonArray>();
  for (uint8_t i = 0; i < crash_escalation::kSubsystems; ++i)
  {
    const auto s = static_cast<crash_escalation::Subsystem>(i);
    if (s_decision.disabled(s))
    {
      off.add(crash_escalation::subsystem_name(s));
    }
  }
  out["web"] = crash_escalation::web_mode_name(s_decision.web);
  out["net"] = crash_escalation::net_mode_name(s_decision.net);
  out["settings"] = crash_escalation::settings_mode_name(s_decision.settings);
  out["culprit_task"] = static_cast<const char *>(s_culprit);
  out["culprit"] = s_culprit_subsystem != crash_escalation::Subsystem::Count
                       ? crash_escalation::subsystem_name(s_culprit_subsystem)
                       : "";
  out["crash_streak"] = s_rtc.crash_streak;
  out["sw_restart_streak"] = s_rtc.sw_restart_streak;
  JsonObject by = out["crash_by"].to<JsonObject>();
  for (uint8_t i = 0; i < crash_escalation::kSubsystems; ++i)
  {
    by[crash_escalation::subsystem_name(static_cast<crash_escalation::Subsystem>(i))] = s_rtc.crash_by[i];
  }
  out["retry_in_s"] = (crash_escalation::retry_in_ms(s_decision, millis(), internal::kCrashRetryDelayMs) + 999) / 1000;
  out["restarts_refused"] = s_restarts_refused.load();
  const uint8_t refused = s_refused_reason.load();
  out["restart_refused_reason"] = refused != 0 ? restart_reason_name(static_cast<RestartReason>(refused - 1)) : "";
}

// Fills the diagnostic object: reset text, crash streak, safe mode, OTA pending, memory shortage, lost log lines and,
// after a crash, the starving task and the stage of every task.
void fill_diag(JsonObject out)
{
  out["reset_reason"] = s_reset_text;
  out["crash_streak"] = s_rtc.crash_streak;
  out["safe_mode"] = s_decision.level != crash_escalation::Level::Normal;
  out["ota_pending"] = s_ota_pending.load();
  out["heap_low"] = heap_low();
  out["log_lost"] = applog::lost_count();
  out["log_uart_dropped"] = applog::uart_dropped_count();
  out["log_idf_raw"] = applog::idf_raw_count();
  if (s_prev.valid && is_crash(s_reset_reason))
  {
    JsonObject prev = out["prev"].to<JsonObject>();
    if (s_prev.culprit >= 0)
    {
      const uint8_t c = static_cast<uint8_t>(s_prev.culprit);
      prev["task"] = task_name(c);
      prev["stage"] = stage_name(s_prev.stage[c]);
      prev["feed_age_ms"] = s_prev.feed_age_ms[c];
    }
    JsonArray tasks = prev["tasks"].to<JsonArray>();
    for (uint8_t t = 0; t < kTaskCount; ++t)
    {
      JsonObject o = tasks.add<JsonObject>();
      o["task"] = task_name(t);
      o["stage"] = stage_name(s_prev.stage[t]);
      if (s_prev.have_isr_time)
      {
        o["feed_age_ms"] = s_prev.feed_age_ms[t];
      }
    }
  }
}

} // namespace supervisor
