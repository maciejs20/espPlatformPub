// Confirmation of new firmware: an image waiting for verification is confirmed after cfg::kOtaValidateAfterMs of
// healthy run (every watched task fed, web server up) or rolled back at cfg::kOtaValidateDeadlineMs. Runs in the app
// loop; the getters from any task.  A variant without OTA (board::kVariant.ota false) skips the check: nothing is ever
// pending there.

#include "core/supervisor.h"

#include <ms_clock.h>

#include "core/supervisor/state.h"

#include <Arduino.h>
#include <esp_err.h>
#include <cstring>
#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include <esp_ota_ops.h>

#if !defined(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE)
#error "Potwierdzanie OTA wymaga bootloadera z CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE"
#endif

// Arduino-ESP32 sam potwierdza nowy firmware w initArduino(), chyba że
// aplikacja zadeklaruje, że zrobi to później. Potwierdzamy dopiero po
// sprawdzeniu, że panel działa (tick() -> ota_validate()).
extern "C" bool verifyRollbackLater()
{
  return true;
}

namespace supervisor
{

namespace internal
{

// Marks the running image invalid and boots the previous one; when that fails, restarts the current one.  The reason
// OtaRollback and the log tail with the rejection line are stored first (restart_prepare), so the previous image
// reports why it runs again.  Does not return.
[[noreturn]] void ota_rollback(const char *why)
{
  LOGE(kTag, "new firmware rejected (%s), rolling back", why);
  restart_prepare(RestartReason::OtaRollback);
  const esp_err_t err = esp_ota_mark_app_invalid_rollback_and_reboot(); // returns only on an error
  LOGE(kTag, "rollback impossible (%s), restarting current firmware", esp_err_to_name(err));
  applog::flush();
  esp_restart();
}

// At start: notes when the running image waits for verification (never on a variant without OTA).
void ota_check_on_boot()
{
  if constexpr (!board::kVariant.ota)
  {
    return;
  }
  const esp_partition_t *running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  if (running != nullptr && esp_ota_get_state_partition(running, &state) == ESP_OK &&
      state == ESP_OTA_IMG_PENDING_VERIFY)
  {
    s_ota_pending.store(true);
    LOGW(kTag, "new firmware in %s pending verification", running->label);
  }
}

// True when every watched task fed the watchdog within cfg::kTaskAliveMs before `now`.
bool all_tasks_alive(uint32_t now)
{
  for (uint8_t t = 0; t < kTaskCount; ++t)
  {
    // Różnica ze znakiem: zadanie z drugiego rdzenia (albo wywłaszczające app)
    // mogło nakarmić watchdoga już po odczycie `now` – wtedy wiek jest ujemny,
    // a bez znaku przekręciłby się do ~4e9 i żywe zadanie wyszłoby na martwe.
    const int32_t age = ms_clock::elapsed(now, s_rtc.last_feed_ms[t]);
    if ((s_rtc.subscribed_mask & (1u << t)) != 0 && age > cfg::kTaskAliveMs)
    {
      return false;
    }
  }
  return true;
}

// App loop step: confirms a pending image once it ran healthy long enough, rolls back after the deadline.
void ota_validate(uint32_t now)
{
  if (!s_ota_pending.load() || s_setup_done_ms == 0)
  {
    return;
  }
  const uint32_t up = now - s_setup_done_ms;
  const uint32_t http_seen_at = s_http_alive_ms.load();
  const bool healthy = crash_escalation::ota_image_healthy(s_expected_tasks.load(), s_rtc.subscribed_mask,
                                                           all_tasks_alive(now), s_http_started.load() == 1,
                                                           http_seen_at != 0, now - http_seen_at, cfg::kOtaWebAliveMs);
  // A failed mark (otadata write) is logged once and retried every cfg::kOtaWebProbeMs, the pace of the confirmation
  // checks, instead of on every loop pass; the deadline below still applies.  App loop only.
  static bool s_mark_failed = false;
  static uint32_t s_mark_retry_at = 0;
  const bool mark_due = !s_mark_failed || ms_clock::reached(now, s_mark_retry_at);
  if (up >= cfg::kOtaValidateAfterMs && healthy && mark_due)
  {
    const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    if (err == ESP_OK)
    {
      s_ota_pending.store(false);
      LOGI(kTag, "new firmware confirmed after %lu s", static_cast<unsigned long>(up / 1000));
      return;
    }
    if (!s_mark_failed)
    {
      LOGE(kTag, "mark app valid failed: %s, retrying", esp_err_to_name(err));
    }
    s_mark_failed = true;
    s_mark_retry_at = now + cfg::kOtaWebProbeMs;
  }
  if (up >= cfg::kOtaValidateDeadlineMs)
  {
    ota_rollback("not healthy before deadline");
  }
}

} // namespace internal

#include "core/supervisor/import.inc"

// True while the running image waits for verification (also blocks deep sleep).
bool ota_pending_verify()
{
  return s_ota_pending.load();
}

// The server task handled the local probe (see supervisor.h).  httpd task.
void note_http_alive()
{
  // 0 means "never"; a real zero is one millisecond off, which nothing measures here.
  const uint32_t now = static_cast<uint32_t>(millis());
  s_http_alive_ms.store(now != 0 ? now : 1);
}

// See supervisor.h.  Any task.
void expect_task(Task task)
{
  const uint8_t t = static_cast<uint8_t>(task);
  if (t < kTaskCount)
  {
    s_expected_tasks.fetch_or(1u << t);
  }
}

// Records whether the web server started (part of the health check).
void note_http_server_started(bool ok)
{
  s_http_started.store(ok ? 1 : 0);
}

} // namespace supervisor
