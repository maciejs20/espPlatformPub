#pragma once

// Stan nadzoru współdzielony przez pliki src/core/supervisor/.
// Nie jest API reszty firmware – na zewnątrz zostaje supervisor.h.

#include <esp_attr.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <ctime>

#include "app/app_config.h"
#include "core/supervisor.h"
#include "core_clock.h"

namespace supervisor::internal
{

constexpr const char *kTag = "sup";
// op. 2026-11-10: parts switched off by crash escalation retry after a stable run of 30 min since boot.  A platform
// value, not a product one (no product has to supply it).  Longer than the counter decay, so the retry boot finds the
// counters cleared and starts every part.
constexpr uint32_t kCrashRetryDelayMs = 30u * 60u * 1000u;
static_assert(kCrashRetryDelayMs > cfg::kCrashStreakResetAfterMs,
              "the crash retry must come after the crash counters were cleared");
constexpr uint32_t kMagic = cfg::kRtcDiagMagic;
// Layout version of RtcDiag (the arrays keep kMaxTasks slots, so seven tasks since 0.5.6, without dinsamp, keep the
// layout): 11 = twelve task slots (0.25.0, the direct MQTT sender mqtt_send; the stored crash report of the old layout
// is dropped once at the update); 10 = ten task slots (0.5.20, the tfbus task, spec Q2; the stored crash report of the old layout is dropped
// once at the update); 9 = restart phase breadcrumb (0.5.0, Z-581); 8 = crash-loop escalation counters in the
// header (0.3.16, Z-542); 7 = names and pointers of every watchdog user for WATCHDOG.LOG (0.2.26); 6 = eight tasks
// (0.2.22, dinsamp); 5 = task pointers and wall clock for WATCHDOG.LOG (0.1.259); 4 = seven tasks (0.1.250, cluio); 3 =
// six tasks (0.1.91).
constexpr uint16_t kVersion = 11;
// Name room of a task or watchdog user (FreeRTOS configMAX_TASK_NAME_LEN 16).
constexpr size_t kRtcNameCap = 16;
// HTTP request watchdog users kept with the task that created them (WdtRequestGuard, NEW-19).
constexpr uint8_t kRtcGuards = 4;
// Idle tasks of the two cores (watched by the task watchdog, idle_core_mask).
constexpr uint8_t kRtcIdleTasks = 2;
constexpr uint8_t kTaskCount = static_cast<uint8_t>(Task::Count);
// Nine task entries in every firmware (the tfbus one registered only in the tfbus image, the portal one from the first
// startupPortal exchange, 0.5.26); the TF-Bus sniff test env adds tfsniff in the ninth slot and moves portal to the
// tenth (app/platform_lists.h).  The portal slot was free before, so the layout and kVersion stay.  Twelve since 0.25.0:
// a product with the direct MQTT sender (contract section 23) lists one task more.  A layout change bumps kVersion.
constexpr uint8_t kMaxTasks = 12;
static_assert(kTaskCount <= kMaxTasks, "PLATFORM_TASKS (app/platform_lists.h) exceeds the RtcDiag slots");

// Unix time below which the clock counts as never set (the panel clock bound of net and the CLU (Lua) task, Z-784).
// Firmware hash room in the RTC header (16 hex digits and the terminator).
constexpr size_t kRtcAppShaCap = 17;
// Slots of RtcDiag::crash_by: the product's part count, padded so a product with up to seven parts has the same layout
// as this one; only the first crash_escalation::kSubsystems slots are used.
constexpr size_t kRtcCrashSlots = crash_escalation::padded_slots(kRtcAppShaCap, crash_escalation::kSubsystems);

constexpr time_t kClockSetEpoch = static_cast<time_t>(core_clock::kMinValidEpoch);

extern const char *const kTaskNames[kTaskCount];
extern const char *const kStageNames[static_cast<uint8_t>(Stage::Count)];
extern const char *const kRestartNames[static_cast<uint8_t>(RestartReason::Count)];

// Przetrwa reset programowy, watchdog i panic; po włączeniu zasilania zawiera
// śmieci -> walidacja magic/wersja/rozmiar/CRC nagłówka.
struct RtcDiag
{
  // --- nagłówek chroniony CRC ---
  uint32_t magic;
  uint16_t version;
  uint16_t size;
  uint32_t crash_streak;
  uint8_t planned_restart;
  // Crash-loop escalation (lib/core/crash_escalation): level of this boot, fault restarts in a row (HeapLow,
  // LuaPanic), 1 from early_init() to setup_done() (a loopTask crash then counts against Boot).
  uint8_t level;
  uint8_t sw_restart_streak;
  uint8_t in_setup;
  char app_sha[kRtcAppShaCap];
  // Crashes and fault restarts per crash_escalation::Subsystem.
  uint8_t crash_by[kRtcCrashSlots];
  // Checksum (last word) of the core dump read at an earlier boot: the same one again is a stale dump.
  uint32_t last_dump_crc;
  uint32_t crc;
  // --- okruszki (zapisywane bardzo często, walidowane zakresem, bez CRC) ---
  uint8_t stage[kMaxTasks];
  uint32_t stage_since_ms[kMaxTasks];
  uint32_t last_feed_ms[kMaxTasks];
  uint32_t subscribed_mask;
  uint32_t wdt_isr_ms; // czas przerwania TWDT; 0 = brak
  // Task handles of the registered tasks (the "[%p]" of a:\WATCHDOG.LOG, F-94); 0 = not registered.
  uint32_t task_ptr[kMaxTasks];
  // Last wall-clock sample of tick(): Unix seconds (0 = clock not set) and the uptime it was taken at.
  uint32_t wall_s;
  uint32_t wall_at_ms;
  // ESP-IDF names of the registered tasks (pcTaskGetName), of the idle tasks with their handles, and of the open
  // HTTP request watchdog users with the handle of the task that created them (P-16, NEW-19).
  char task_name[kMaxTasks][kRtcNameCap];
  char idle_name[kRtcIdleTasks][kRtcNameCap];
  uint32_t idle_ptr[kRtcIdleTasks];
  char guard_name[kRtcGuards][kRtcNameCap];
  uint32_t guard_ptr[kRtcGuards];
  // Name of the first task or user the watchdog interrupt listed (esp_task_wdt_print_triggered_tasks); "" = none.
  char wdt_name[kRtcNameCap];
  // Phase of a planned restart in progress (crash_escalation::RestartPhase): set by restart_unchecked() and the
  // supervisor's shutdown handler; 0 = no restart begun.
  uint8_t restart_phase;
};

static_assert((sizeof(RtcDiag::app_sha) + sizeof(RtcDiag::crash_by)) % 8 == 0, "RTC header: crash_by fills the gap");

extern RtcDiag s_rtc;

struct PrevRun
{
  bool valid = false;
  bool have_isr_time = false;
  int8_t culprit = -1;
  uint8_t stage[kMaxTasks] = {};
  uint32_t feed_age_ms[kMaxTasks] = {};
  uint32_t subscribed_mask = 0;
  // For a:\WATCHDOG.LOG (D-40): handle of the culprit, time of the TWDT interrupt and the last wall-clock
  // sample of the previous run.
  uint32_t culprit_ptr = 0;
  // The watched task or user the watchdog interrupt named and its pointer (0 = unknown), P-16.
  char wdt_name[kRtcNameCap] = {};
  uint32_t wdt_ptr = 0;
  uint32_t isr_ms = 0;
  uint32_t wall_s = 0;
  uint32_t wall_at_ms = 0;
  // Planned restart the previous run had begun (its reason, None when none) and how far it got (Z-581).
  RestartReason planned = RestartReason::None;
  crash_escalation::RestartPhase restart_phase = crash_escalation::RestartPhase::None;
};

// addr/size zapisywane tylko w early_init() (przed startem innych zadań),
// potem niezmienne; `present` kasuje coredump_erase() z zadania httpd.
struct CoreDumpInfo
{
  std::atomic<bool> present{false};
  size_t addr = 0;
  size_t size = 0;
  // The dump's app SHA (crash_escalation::kShaLen hex, "" unknown) and whether no image seen under this product wrote
  // it; both written in early_init() only.
  char sha[crash_escalation::kShaLen + 1] = {};
  bool foreign = false;
};

extern esp_reset_reason_t s_reset_reason;
extern RestartReason s_prev_restart;
// Crash-loop escalation of this boot: the decision, the task named as the culprit ("" = none or unknown) and its
// subsystem (Count = no counted crash).  Written once in early_init() before other tasks start, then read only.
extern crash_escalation::Decision s_decision;
extern char s_culprit[kRtcNameCap];
extern crash_escalation::Subsystem s_culprit_subsystem;
// Restarts refused in Rescue (count, last reason + 1, 0 = none); any task writes them (SRAM atomics).
extern std::atomic<uint16_t> s_restarts_refused;
extern std::atomic<uint8_t> s_refused_reason;
extern PrevRun s_prev;
extern CoreDumpInfo s_core;
// Reset text of this start; the longest form, "interrupt watchdog (restart net_uplink/after_handlers/display_stopped)"
// (Z-581), is 70 characters.
constexpr size_t kResetTextCap = 80;
extern char s_reset_text[kResetTextCap];

extern TaskHandle_t s_task_handles[kMaxTasks];
extern uint32_t s_setup_done_ms;

extern std::atomic<uint8_t> s_pending_restart;
extern std::atomic<uint32_t> s_pending_restart_at;

// Bootloader ma włączony rollback: nowy obraz startuje jako PENDING_VERIFY,
// a reset przed potwierdzeniem przywraca poprzednią wersję.
extern std::atomic<bool> s_ota_pending;
extern std::atomic<int8_t> s_http_started; // -1 = jeszcze nie wiadomo
// OTA confirmation (Z-896): millis() of the last local probe the server task handled (0: none); the tasks the start
// order started, which must be subscribed to the watchdog.
extern std::atomic<uint32_t> s_http_alive_ms;
extern std::atomic<uint32_t> s_expected_tasks;

extern uint32_t s_last_heap_check_ms;
extern std::atomic<uint32_t> s_heap_low_since_ms; // 0 = pamięci wystarcza; czyta też httpd

// Milliseconds since boot from the ESP timer (usable before the Arduino clock and in RTC breadcrumbs).
inline uint32_t uptime_ms()
{
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

// Guards the RTC header fields before `crc` together with their CRC (Z-866, A1-14): restarts come from any task
// while the app loop clears counters, so every write of such a field and its header_commit() run inside one
// portENTER_CRITICAL(&s_header_mux) section.  Field writes and the CRC only, nothing that blocks or logs.
extern portMUX_TYPE s_header_mux;
uint32_t header_crc();
void header_commit();
bool header_valid();
const char *task_name(uint8_t t);
const char *stage_name(uint8_t s);
bool is_crash(esp_reset_reason_t r);
const char *reset_reason_str(esp_reset_reason_t r);
esp_err_t apply_wdt(uint32_t timeout_ms);

void resolve_watchdog_name();
void analyse_previous_run(bool header_ok, bool cold_boot);
void build_reset_text();
void load_coredump_info();
void log_previous_run();

[[noreturn]] void ota_rollback(const char *why);
void ota_check_on_boot();
bool all_tasks_alive(uint32_t now);
void ota_validate(uint32_t now);

void restart_prepare(RestartReason why);
[[noreturn]] void restart_unchecked(RestartReason why);
bool restart_permitted(RestartReason why);
crash_escalation::Restart restart_class(RestartReason r);
crash_escalation::Counters counters_from_rtc();
void counters_to_rtc(const crash_escalation::Counters &c);
bool read_coredump_culprit(char *task, size_t cap, uint32_t &crc);
// Sets s_core.foreign from the images seen under this product and records the running image (NVS plat_img).
void note_seen_images();

void heap_watchdog(uint32_t now);
void sample_wall_clock();
void crash_streak_decay(uint32_t now);

uint32_t stack_free_bytes(TaskHandle_t h);
// Free stack of every supervised task (index = Task) and of httpd (index kTaskCount) at the last stack check of the
// app loop (every cfg::kHeapCheckPeriodMs); mem_health::kStackNotMeasured before the first check of the slot.  Written
// by the app loop, read by httpd (load/store only, internal RAM; Z-726: no stack walk per web request).
extern std::atomic<uint32_t> s_stack_free[kMaxTasks + 1];
// Free stack of task `h` in slot `slot` of s_stack_free: the last check, or a live high-water mark before it.
uint32_t stack_free_now(uint8_t slot, TaskHandle_t h);
void add_task_row(JsonArray out, uint8_t slot, const char *name, TaskHandle_t h);

} // namespace supervisor::internal
