// Task watchdog of the supervisor: configuration (both idle tasks watched, panic on timeout), task registration,
// feeding with the breadcrumb of the last feed and stage in RTC memory, the request guard for long HTTP handlers, and
// the names of every watchdog user kept in RTC memory with the one the watchdog interrupt names (WATCHDOG.LOG, P-16).
// The only place that calls esp_task_wdt_reset().

#include "core/supervisor.h"

#include "core/supervisor/state.h"

#include <Arduino.h>
#include <esp_err.h>
#include <cstring>
#include "app/app_config.h"
#include "clu_watchdog_log.h"
#include "core/log.h"
#include <esp_task_wdt.h>

namespace supervisor
{

namespace
{
// Guards the read-modify-write of s_rtc.subscribed_mask: tasks on both cores register and unregister.  A critical
// section, not an atomic: the field lives in RTC memory, where the CPU compare-and-set is not safe (project rules).
portMUX_TYPE s_mask_mux = portMUX_INITIALIZER_UNLOCKED;
} // namespace

namespace internal
{

// Applies the watchdog configuration with `timeout_ms` (reconfigure, or init when the framework did not start it);
// returns the ESP-IDF result.
esp_err_t apply_wdt(uint32_t timeout_ms)
{
  esp_task_wdt_config_t cfg_wdt = {};
  cfg_wdt.timeout_ms = timeout_ms;
  cfg_wdt.idle_core_mask = (1u << 0) | (1u << 1); // zagłodzenie rdzenia też jest awarią
  cfg_wdt.trigger_panic = true;                   // panic = zrzut pamięci + reset
  // Framework uruchamia TWDT przy starcie (CONFIG_ESP_TASK_WDT_INIT), więc zwykle
  // wystarcza zmiana konfiguracji; init najpierw logowałby błąd "already initialized".
  esp_err_t err = esp_task_wdt_reconfigure(&cfg_wdt);
  if (err == ESP_ERR_INVALID_STATE)
  {
    err = esp_task_wdt_init(&cfg_wdt); // TWDT nieuruchomiony przez system
  }
  return err;
}

} // namespace internal

#include "core/supervisor/import.inc"

namespace
{

using internal::kRtcGuards;
using internal::kRtcIdleTasks;
using internal::kRtcNameCap;

// Catcher of the first listed name; used only inside the watchdog interrupt, which then panics.
clu_watchdog_log::NameCatcher s_catcher;

// Message handler of esp_task_wdt_print_triggered_tasks (in the watchdog interrupt): passes every piece to the
// catcher.  No log, no lock.
void IRAM_ATTR catch_piece(void *, const char *msg)
{
  s_catcher.piece(msg);
}

// Copies `name` (at most kRtcNameCap - 1 characters) into the RTC field `dst`.
void store_name(char *dst, const char *name)
{
  std::strncpy(dst, name != nullptr ? name : "", kRtcNameCap - 1);
  dst[kRtcNameCap - 1] = '\0';
}

} // namespace

// Watchdog interrupt hook (ISR, IRAM): stores the time of the timeout for the culprit analysis after the reset and
// the name of the first task or user the watchdog lists (the IDF message pieces " - ", name, CPU: hypothesis of the
// order and of the call from this hook, Z-entry of 0.2.26).  No log, no lock.
extern "C" void IRAM_ATTR esp_task_wdt_isr_user_handler(void)
{
  s_rtc.wdt_isr_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
  s_catcher = clu_watchdog_log::NameCatcher{};
  esp_task_wdt_print_triggered_tasks(&catch_piece, nullptr, nullptr);
  for (size_t i = 0; i < kRtcNameCap; ++i)
  {
    s_rtc.wdt_name[i] = s_catcher.name[i];
  }
}

// Feeds the app task during a long setup().
void setup_checkpoint()
{
  feed(Task::App);
}

// End of setup(): the normal watchdog limit, feed and stage Idle of the app task.
void setup_done()
{
  const esp_err_t err = apply_wdt(cfg::kWdtTimeoutMs);
  if (err != ESP_OK)
  {
    LOGE(kTag, "TWDT reconfigure error: %s", esp_err_to_name(err));
  }
  feed(Task::App);
  s_setup_done_ms = millis();
  // From here a loopTask crash no longer counts against Boot (crash-loop escalation).
  portENTER_CRITICAL(&s_header_mux);
  s_rtc.in_setup = 0;
  header_commit();
  portEXIT_CRITICAL(&s_header_mux);
  mark(Task::App, Stage::Idle);
  // The idle tasks are watched too (idle_core_mask): their names and handles for WATCHDOG.LOG.
  for (uint8_t core = 0; core < kRtcIdleTasks; ++core)
  {
    TaskHandle_t idle = xTaskGetIdleTaskHandleForCore(core);
    s_rtc.idle_ptr[core] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(idle));
    store_name(s_rtc.idle_name[core], idle != nullptr ? pcTaskGetName(idle) : "");
  }
}

// Subscribes the calling task to the watchdog and records its handle and first feed; a failure is logged.
void register_task(Task task)
{
  const uint8_t t = static_cast<uint8_t>(task);
  if (t >= kTaskCount)
  {
    return;
  }
  s_task_handles[t] = xTaskGetCurrentTaskHandle();
  // The handle survives the reset in RTC memory: it is the task pointer of a:\WATCHDOG.LOG (D-40).
  s_rtc.task_ptr[t] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(s_task_handles[t]));
  store_name(s_rtc.task_name[t], pcTaskGetName(nullptr));
  // watch_early_setup() may have subscribed this task already; a second add makes IDF log an error line, so the
  // status is asked first and ESP_OK there means already subscribed.
  esp_err_t err = esp_task_wdt_status(nullptr);
  if (err == ESP_ERR_NOT_FOUND)
  {
    err = esp_task_wdt_add(nullptr);
  }
  if (err != ESP_OK)
  {
    LOGE(kTag, "TWDT add %s failed: %s", task_name(t), esp_err_to_name(err));
    return;
  }
  s_rtc.last_feed_ms[t] = uptime_ms();
  portENTER_CRITICAL(&s_mask_mux);
  s_rtc.subscribed_mask |= (1u << t);
  portEXIT_CRITICAL(&s_mask_mux);
}

// Resets the watchdog for the calling task and records the time of the feed.
void feed(Task task)
{
  esp_task_wdt_reset();
  const uint8_t t = static_cast<uint8_t>(task);
  if (t < kTaskCount)
  {
    s_rtc.last_feed_ms[t] = uptime_ms();
  }
}

// Records that `task` entered `stage` and when.
void mark(Task task, Stage stage)
{
  const uint8_t t = static_cast<uint8_t>(task);
  if (t >= kTaskCount)
  {
    return;
  }
  s_rtc.stage[t] = static_cast<uint8_t>(stage);
  s_rtc.stage_since_ms[t] = uptime_ms();
}

namespace
{
// The innermost live guard of the request (web server task only: the only creator of guards).
WdtRequestGuard *s_current_guard = nullptr;
// A refused guard is logged once until one succeeds again (Z-903; web server task only).
bool s_guard_fail_logged = false;
} // namespace

// See supervisor.h.
void watch_early_setup()
{
  // Failures are not reported here: register_task() in early_init() tries the subscription again and logs them.
  if (internal::apply_wdt(cfg::kWdtSetupTimeoutMs) == ESP_OK)
  {
    esp_task_wdt_add(nullptr);
  }
}

// Adds a watchdog user `name` for the duration of a long HTTP request; without a slot the guard does nothing.
WdtRequestGuard::WdtRequestGuard(const char *name)
{
  outer_ = s_current_guard;
  s_current_guard = this;
  const esp_err_t err = esp_task_wdt_add_user(name, &handle_);
  if (err != ESP_OK)
  {
    handle_ = nullptr;
    if (!s_guard_fail_logged)
    {
      LOGW(kTag, "request guard %s not added: %s", name, esp_err_to_name(err));
    }
    s_guard_fail_logged = true;
    return;
  }
  s_guard_fail_logged = false;
  // WATCHDOG.LOG of an expired request (NEW-19): its name with the task that created the user.  Guards are created
  // by the web server task only, so the table has one writer.
  for (uint8_t i = 0; i < kRtcGuards; ++i)
  {
    if (s_rtc.guard_name[i][0] == '\0')
    {
      store_name(s_rtc.guard_name[i], name);
      s_rtc.guard_ptr[i] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(xTaskGetCurrentTaskHandle()));
      rtc_slot_ = static_cast<int8_t>(i);
      break;
    }
  }
}

// Removes the watchdog user of the request and its WATCHDOG.LOG entry.
WdtRequestGuard::~WdtRequestGuard()
{
  s_current_guard = outer_;
  if (handle_ != nullptr)
  {
    esp_task_wdt_delete_user(handle_);
  }
  if (rtc_slot_ >= 0)
  {
    s_rtc.guard_name[rtc_slot_][0] = '\0';
    s_rtc.guard_ptr[rtc_slot_] = 0;
  }
}

// Feeds the watchdog user of the request.
void WdtRequestGuard::feed()
{
  if (handle_ != nullptr)
  {
    esp_task_wdt_reset_user(handle_);
  }
  if (outer_ != nullptr)
  {
    outer_->feed();
  }
}

// See supervisor.h.
void feed_request()
{
  if (s_current_guard != nullptr)
  {
    s_current_guard->feed();
  }
}

} // namespace supervisor
