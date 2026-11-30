// Supervisor work in the app loop (planned restarts, memory, OTA confirmation) and the restart entry points with the
// Rescue filter of the crash-loop escalation (Z-542).

#include "core/supervisor.h"

#include <ms_clock.h>

#include "core/supervisor/state.h"

#include <Arduino.h>
#include <esp_err.h>
#include <cstring>
#include <climits>
#include <cstdint>
#include <ctime>
#include "app/app_config.h"
#include "core/log.h"

namespace supervisor
{

namespace internal
{

// Stores the wall clock and the uptime in the RTC breadcrumbs, so the time of a later task watchdog expiry
// is known after the reset (a:\WATCHDOG.LOG, D-40).  App task; a clock that was never set stores 0.
void sample_wall_clock()
{
  const time_t now = time(nullptr);
  s_rtc.wall_s = now >= kClockSetEpoch ? static_cast<uint32_t>(now) : 0u;
  s_rtc.wall_at_ms = uptime_ms();
}

// Class of a planned restart for the escalation: the user's reboot, OTA (with its rollback), the two counted fault
// restarts, and every other reason.
crash_escalation::Restart restart_class(RestartReason r)
{
  switch (r)
  {
#define SUPERVISOR_LIST_CLASS(id, name, cls)                                                                           \
  case RestartReason::id:                                                                                              \
    return crash_escalation::Restart::cls;
    PLATFORM_RESTART_REASONS(SUPERVISOR_LIST_CLASS)
    PLATFORM_OWN_RESTART_REASONS(SUPERVISOR_LIST_CLASS)
#undef SUPERVISOR_LIST_CLASS
  default:
    return crash_escalation::Restart::Other;
  }
}

// True when the level of this boot lets the firmware restart for `why`; a refusal is counted for the dashboard and
// logged once per reason (a refused HeapLow repeats on every memory check).  Any task.
bool restart_permitted(RestartReason why)
{
  // The retry of parts left out by the escalation must also leave Rescue, or a Rescue boot would never end by itself
  // (op. 2026-11-10); its class Other is refused there otherwise.
  if (why == RestartReason::CrashRetry)
  {
    return true;
  }
  if (crash_escalation::restart_allowed(s_decision.level, restart_class(why)))
  {
    return true;
  }
  if (s_restarts_refused.load() < UINT16_MAX)
  {
    s_restarts_refused.fetch_add(1);
  }
  const uint8_t code = static_cast<uint8_t>(static_cast<uint8_t>(why) + 1);
  if (s_refused_reason.exchange(code) != code)
  {
    LOGW(kTag, "rescue mode: restart (%s) refused", restart_reason_name(why));
  }
  return false;
}

// Everything of a planned restart but the restart itself: logs the reason, keeps the log tail (Z-881), stores the
// reason in the RTC header, flushes the log and sets the restart phase.  Only the first caller goes on: a second one
// (app loop and web server at the same time) is parked until the restart, so the shutdown handlers never run twice.
// Any task.
void restart_prepare(RestartReason why)
{
  // SRAM atomic (static .bss); exchange is safe there.
  static std::atomic<bool> s_restarting{false};
  if (s_restarting.exchange(true))
  {
    for (;;)
    {
      vTaskDelay(pdMS_TO_TICKS(cfg::kRestartLogDrainMs));
    }
  }
  LOGW(kTag, "restart: %s", restart_reason_name(why));
  // The last log lines survive the restart in RTC memory and are replayed at the next boot (Z-881).
  applog::save_tail(static_cast<uint8_t>(why));
  portENTER_CRITICAL(&s_header_mux);
  s_rtc.planned_restart = static_cast<uint8_t>(why);
  header_commit();
  portEXIT_CRITICAL(&s_header_mux);
  applog::flush();
  vTaskDelay(pdMS_TO_TICKS(cfg::kRestartLogDrainMs));
  // Restart phase breadcrumb (Z-581): the shutdown handlers run now; the supervisor's own one, run last, moves it on.
  s_rtc.restart_phase = static_cast<uint8_t>(crash_escalation::RestartPhase::Handlers);
}

// restart_prepare() and the restart, without the Rescue filter (OTA rollback, and restart_now() after it).  Any task;
// does not return.
void restart_unchecked(RestartReason why)
{
  restart_prepare(why);
  esp_restart();
}

} // namespace internal

#include "core/supervisor/import.inc"

// App loop step: performs a due planned restart (a restart deferred during the OTA confirmation is retried on every
// tick and runs on the first one after ota_validate() confirms the image), samples the wall clock, then the memory,
// crash-streak and OTA checks, and restarts to retry the parts the escalation left out once they are due.
void tick()
{
  const uint32_t now = millis();
  const uint8_t pending = s_pending_restart.load();
  if (pending != 0 && ms_clock::reached(now, s_pending_restart_at.load()))
  {
    restart_now(static_cast<RestartReason>(pending));
  }
  if (crash_escalation::retry_due(s_decision, now, internal::kCrashRetryDelayMs))
  {
    restart_now(RestartReason::CrashRetry);
  }
  sample_wall_clock();
  heap_watchdog(now);
  crash_streak_decay(now);
  ota_validate(now);
}

// Restarts at once for `why` unless Rescue refuses it, or a new firmware image is still being confirmed and `why` is a
// planned restart (then it is kept pending for tick(), logged once per reason).  Any task; may return.
void restart_now(RestartReason why)
{
  if (!restart_permitted(why))
  {
    return;
  }
  // A restart before ota_validate() confirms the image would roll the update back.
  if (crash_escalation::restart_waits_for_ota(internal::restart_class(why), s_ota_pending.load()))
  {
    const uint8_t code = static_cast<uint8_t>(why);
    s_pending_restart_at.store(millis());
    if (s_pending_restart.exchange(code) != code)
    {
      LOGW(kTag, "restart (%s) deferred: firmware being confirmed", restart_reason_name(why));
    }
    return;
  }
  restart_unchecked(why);
}

// Plans a restart with `why` after `delay_ms` (performed by tick() through restart_now(), which may defer it further
// while a new firmware image is confirmed); nothing is planned when Rescue refuses it.  Any task; returns at once.
void restart_later(RestartReason why, uint32_t delay_ms)
{
  if (!restart_permitted(why))
  {
    return;
  }
  s_pending_restart_at.store(millis() + delay_ms);
  s_pending_restart.store(static_cast<uint8_t>(why));
}

} // namespace supervisor
