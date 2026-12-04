#pragma once

// Nadzór pracy panelu – wszystko, czego sam watchdog zadań (TWDT) nie widzi:
//  - TWDT: długi limit na czas startu, docelowy po starcie; pilnowane są
//    wszystkie zadania aplikacji (app, ui, net), zadania bezczynności obu
//    rdzeni oraz każde zapytanie HTTP osobno (WdtRequestGuard),
//  - "okruszki" w pamięci RTC: w jakim etapie było każde zadanie i kiedy
//    ostatnio karmiło watchdoga -> po resecie wiadomo, kto i gdzie utknął,
//  - crash-loop escalation (Z-542, lib/core/crash_escalation): the task that crashed is named (task watchdog
//    name or core dump), crashes are counted per subsystem in RTC memory and each boot decides what it leaves out
//    (CLU, plugins, screen UI, web routes, stored network settings, stored settings) up to Rescue, where the
//    firmware's own restarts are refused,
//  - nowy firmware po OTA: potwierdzenie po poprawnym starcie, w przeciwnym
//    razie powrót do poprzedniej wersji,
//  - pamięć wewnętrzna długo poniżej progu -> kontrolowany restart,
//  - planowane restarty z przyczyną zapamiętaną na następny start,
//  - zrzut pamięci (core dump) w flash: informacja i kasowanie.
//
// Zasada: zadania karmią watchdoga WYŁĄCZNIE przez supervisor::feed()
// (nigdy esp_task_wdt_reset() bezpośrednio) – tylko wtedy diagnoza po
// resecie wskaże winowajcę.

#include <ArduinoJson.h>
#include <esp_system.h>
#include <esp_task_wdt.h>

#include <cstddef>
#include <cstdint>

#include "core/supervisor_lists.h"
#include "crash_escalation.h"

namespace supervisor
{

// Short names of the escalation types for the callers of disabled(), web_mode() and net_mode().
using Subsystem = crash_escalation::Subsystem;
using WebMode = crash_escalation::WebMode;
using NetMode = crash_escalation::NetMode;

const char *restart_reason_name(RestartReason r);

// Pierwsze wywołanie w setup() (zaraz po applog::init()): analiza poprzedniego
// resetu, licznik awarii, TWDT z długim limitem, bieżące zadanie jako Task::App.
// First call of setup() (Z-903): subscribes the calling task to the task watchdog with the long start limit, so a hang
// before early_init() resets the board instead of hanging for good.  Writes no breadcrumb (early_init reads those of
// the previous run) and logs nothing (the log starts later); register_task(Task::App) finds it subscribed.  loopTask.
void watch_early_setup();
void early_init();
// Registers the esp_restart() shutdown handler that marks the restart phase, which then runs after every handler
// registered later (Z-581).  early_init() calls it and reports a failure; a product whose own handler must run before
// it calls it earlier, from a static constructor (Z-927).  Logs nothing, as the log may not run yet.  A repeated call
// is not an error.  Returns ESP_OK, or the esp_register_shutdown_handler() error.  Any task, before esp_restart().
esp_err_t register_phase_handler();
// Karmienie TWDT w trakcie długich kroków setup().
void setup_checkpoint();
// Koniec setup(): docelowy limit TWDT, start oceny nowego firmware.
void setup_done();

// Wołane z wnętrza zadania: zapis do TWDT (esp_task_wdt_add) + oznaczenie
// w okruszkach. Od tej chwili zadanie MUSI karmić watchdoga.
void register_task(Task task);
void feed(Task task);
void mark(Task task, Stage stage);

// Wołane cyklicznie z pętli aplikacji (własne interwały wewnątrz).
void tick();

// True when this boot runs with anything left out by the crash-loop escalation (level other than Normal; the screen
// UI after cfg::kSafeModeCrashThreshold crashes is one case).  Any task.
bool safe_mode();
// Decision of the crash-loop escalation for this boot, taken in early_init() and fixed until the next restart.
// Any task.
bool disabled(Subsystem s);
WebMode web_mode();
NetMode net_mode();
// True when config_store starts from the firmware defaults without reading NVS (crashes during setup()).
bool settings_defaults();
crash_escalation::Level level();
// Fills the /api/status "device.safe_mode" object: level, disabled parts, web, net and settings mode, the task that
// crashed, the crash counts and the refused restarts.  Any task.
void fill_safe_mode(JsonObject out);
esp_reset_reason_t reset_reason();
const char *reset_reason_text(); // np. "task watchdog (ui/ui_render)"
RestartReason previous_restart_reason();

// Restart with a reason: at once or after `delay_ms` (e.g. after the HTTP answer was sent); tick() performs the
// delayed one.  In Rescue (crash_escalation::restart_allowed) every reason but the user's reboot and OTA is refused:
// logged once per reason, counted on the dashboard, and the call returns.  While a new firmware image waits for its
// confirmation, a user or other restart is deferred until it is confirmed (a restart then would roll the update back).
// Any task; may return.
void restart_now(RestartReason why);
void restart_later(RestartReason why, uint32_t delay_ms);
// Called by the ui shutdown handler once the RGB panel and its DMA are stopped during a restart (Z-581): moves the
// restart breadcrumb from in_handlers to in_handlers/display_stopped (kept as after_handlers/display_stopped by the
// supervisor's last handler).  Outside a restart (deep sleep) it changes nothing.  Restarting task, no log.
void note_display_stopped();

// Task watchdog expiry of the previous run, for the CLU file a:\WATCHDOG.LOG (D-40).  `expired` only after a
// task watchdog reset whose starving task is known; times are uptimes of the previous run.
struct WatchdogExpiry
{
  bool expired = false;
  const char *task = nullptr; // ESP-IDF name of the watched task or request user ("IDLE0", "httpd", ...)
  uint32_t task_ptr = 0;      // FreeRTOS handle of that task (of the creator for a request user), 0 = unknown
  uint32_t isr_ms = 0;        // uptime of the watchdog interrupt
  uint32_t wall_s = 0;        // last wall-clock sample (Unix s), 0 = clock not set
  uint32_t wall_at_ms = 0;    // uptime of that sample
};
WatchdogExpiry previous_watchdog_expiry();

// --- OTA ---
// true = bieżący firmware czeka na potwierdzenie poprawnego startu.
bool ota_pending_verify();
// Zgłoszenie stanu zależności oceny nowego firmware.
void note_http_server_started(bool ok);
// The web server task handled a probe queued to it by web::liveness_step(): the OTA confirmation requires a recent one
// (Z-896); a server that started and then hung no longer passes.  httpd task.
void note_http_alive();
// The start order started `task`, so a new image is confirmed only when it subscribed to the watchdog (Z-896).  Tasks
// the board or this boot leaves out are never expected.  Any task.
void expect_task(Task task);

// --- zrzut pamięci ---
bool coredump_info(size_t &flash_addr, size_t &size);
// A core dump is present and its app SHA differs from the running image's (another image wrote it).  Any task.
bool coredump_foreign();
bool coredump_erase();

// --- diagnostyka do /api/status i /health ---
bool heap_low();
// Largest free internal block [B] of the supervisor's periodic measurement (every cfg::kHeapBlockCheckPeriodMs, a
// heap walk in the esp_timer task); a live walk before the first one.  httpd task (Z-726: no walk per request).
uint32_t internal_largest_block();
// True when a supervised task or httpd has less free stack (high-water mark) than cfg::kStackMinFreeBytes, from the
// stack check of the app loop (every cfg::kHeapCheckPeriodMs; live before the first one).  Any task.
bool stack_low();
// Task rows (name, core, stack_free of the last stack check, stack_low against cfg::kStackMinFreeBytes).
void fill_tasks(JsonArray out);
void fill_diag(JsonObject out);

// Osobny "użytkownik" TWDT na czas obsługi jednego zapytania HTTP:
// zawieszony handler (np. czekanie na dane uploadu) zostanie wykryty, a
// bezczynny serwer nie wymaga karmienia. RAII – tworzyć na początku handlera.
class WdtRequestGuard
{
public:
  explicit WdtRequestGuard(const char *name);
  ~WdtRequestGuard();
  WdtRequestGuard(const WdtRequestGuard &) = delete;
  WdtRequestGuard &operator=(const WdtRequestGuard &) = delete;

  // Feeds this guard and the guards around it (the common one of the route, Z-895).
  void feed();

private:
  esp_task_wdt_user_handle_t handle_ = nullptr;
  // The guard this one was created inside, nullptr for the outermost.
  WdtRequestGuard *outer_ = nullptr;
  // Entry of this request in the RTC table of WATCHDOG.LOG names, -1 without one.
  int8_t rtc_slot_ = -1;
};

// Feeds the live guards of the running request (Z-232), for code that reaches no guard object: the bounded reply send
// (web/reply_send.cpp), on real progress only.  Without a live guard it does nothing.  Web server task only.
void feed_request();

} // namespace supervisor
