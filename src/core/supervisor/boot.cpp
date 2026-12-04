// Supervisor start-up: the previous run from the RTC breadcrumbs (reset reason, stage of every task, the task that
// starved the watchdog), the crash-loop escalation (culprit task, crash counters, the decision of this boot: Z-542),
// then the watchdog for setup(). early_init() from setup() first; the getters from any task.

#include "core/supervisor.h"

#include "core/supervisor/state.h"

#include <Arduino.h>
#include <esp_err.h>
#include <cstring>
#include "app/app_config.h"
#include "core/log.h"
#include "clu_watchdog_log.h"
#include <esp_app_desc.h>
#include <esp_rom_crc.h>
#include <cstddef>
#include <cstdio>

namespace supervisor
{

namespace internal
{

portMUX_TYPE s_header_mux = portMUX_INITIALIZER_UNLOCKED;

// CRC of the RTC diagnostic header up to its crc field.
uint32_t header_crc()
{
  return esp_rom_crc32_le(0, reinterpret_cast<const uint8_t *>(&s_rtc), offsetof(RtcDiag, crc));
}

// Stores the CRC of the RTC header after a change; called inside the s_header_mux critical section.
void header_commit()
{
  s_rtc.crc = header_crc();
}

// True when the RTC header has our magic, version, size and a valid CRC.
bool header_valid()
{
  return s_rtc.magic == kMagic && s_rtc.version == kVersion && s_rtc.size == sizeof(RtcDiag) &&
         s_rtc.crc == header_crc();
}

// Name of supervisor task `t` ("?" when out of range).
const char *task_name(uint8_t t)
{
  return t < kTaskCount ? kTaskNames[t] : "?";
}

// Name of stage `s` ("?" when out of range).
const char *stage_name(uint8_t s)
{
  return s < static_cast<uint8_t>(Stage::Count) ? kStageNames[s] : "?";
}

// True for a reset caused by a crash (panic or a watchdog).
bool is_crash(esp_reset_reason_t r)
{
  return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT;
}

// Text of an ESP-IDF reset reason for the log and the dashboard.
const char *reset_reason_str(esp_reset_reason_t r)
{
  switch (r)
  {
  case ESP_RST_POWERON:
    return "power-on";
  case ESP_RST_EXT:
    return "external reset";
  case ESP_RST_SW:
    return "software restart";
  case ESP_RST_PANIC:
    return "panic/exception";
  case ESP_RST_INT_WDT:
    return "interrupt watchdog";
  case ESP_RST_TASK_WDT:
    return "task watchdog";
  case ESP_RST_WDT:
    return "other watchdog";
  case ESP_RST_DEEPSLEEP:
    return "deep sleep wake";
  case ESP_RST_BROWNOUT:
    return "brownout";
  case ESP_RST_USB:
    return "usb reset";
  case ESP_RST_JTAG:
    return "jtag reset";
  default:
    return "unknown";
  }
}

// Name and pointer of the WATCHDOG.LOG line (P-16): the name the watchdog interrupt caught, matched against the
// registered tasks, the idle tasks and the open request watchdog users (clu_watchdog_log::match_pointer); a name
// without a match keeps pointer 0.  Before early_init() clears the breadcrumbs.
void resolve_watchdog_name()
{
  if (s_reset_reason != ESP_RST_TASK_WDT)
  {
    return;
  }
  std::memcpy(s_prev.wdt_name, s_rtc.wdt_name, sizeof s_prev.wdt_name);
  s_prev.wdt_name[kRtcNameCap - 1] = '\0';
  clu_watchdog_log::NamedPtr table[kMaxTasks + kRtcIdleTasks + kRtcGuards];
  std::size_t n = 0;
  for (uint8_t t = 0; t < kMaxTasks; ++t)
  {
    s_rtc.task_name[t][kRtcNameCap - 1] = '\0';
    table[n++] = {s_rtc.task_name[t], s_rtc.task_ptr[t]};
  }
  for (uint8_t i = 0; i < kRtcIdleTasks; ++i)
  {
    s_rtc.idle_name[i][kRtcNameCap - 1] = '\0';
    table[n++] = {s_rtc.idle_name[i], s_rtc.idle_ptr[i]};
  }
  for (uint8_t i = 0; i < kRtcGuards; ++i)
  {
    s_rtc.guard_name[i][kRtcNameCap - 1] = '\0';
    table[n++] = {s_rtc.guard_name[i], s_rtc.guard_ptr[i]};
  }
  s_prev.wdt_ptr = clu_watchdog_log::match_pointer(s_prev.wdt_name, table, n);
}

// After a warm reset with a valid header: copies the stages and, for a task watchdog reset, finds the watched task that
// went longest without feeding (only when over half the limit).
void analyse_previous_run(bool header_ok, bool cold_boot)
{
  if (!header_ok || cold_boot)
  {
    return;
  }
  s_prev.valid = true;
  // A planned restart that had begun (Z-581): its reason and how far esp_restart() got.
  s_prev.restart_phase = crash_escalation::restart_phase_of(s_rtc.restart_phase);
  if (s_rtc.planned_restart < static_cast<uint8_t>(RestartReason::Count))
  {
    s_prev.planned = static_cast<RestartReason>(s_rtc.planned_restart);
  }
  s_prev.have_isr_time = (s_reset_reason == ESP_RST_TASK_WDT && s_rtc.wdt_isr_ms != 0);
  s_prev.subscribed_mask = s_rtc.subscribed_mask;
  uint32_t worst = 0;
  for (uint8_t t = 0; t < kTaskCount; ++t)
  {
    const uint8_t st = s_rtc.stage[t];
    s_prev.stage[t] = st < static_cast<uint8_t>(Stage::Count) ? st : 0;
    if (!s_prev.have_isr_time || (s_rtc.subscribed_mask & (1u << t)) == 0 ||
        s_rtc.wdt_isr_ms < s_rtc.last_feed_ms[t])
    {
      continue;
    }
    // Winowajca = zadanie pod nadzorem, które NAJDŁUŻEJ nie karmiło watchdoga.
    s_prev.feed_age_ms[t] = s_rtc.wdt_isr_ms - s_rtc.last_feed_ms[t];
    if (s_prev.feed_age_ms[t] > worst)
    {
      worst = s_prev.feed_age_ms[t];
      s_prev.culprit = static_cast<int8_t>(t);
    }
  }
  if (worst < cfg::kWdtTimeoutMs / 2)
  {
    s_prev.culprit = -1; // żadne zadanie nie stało wystarczająco długo – nie zgadujemy
  }
  // Data of the a:\WATCHDOG.LOG line (D-40), read before early_init() clears the breadcrumbs.
  s_prev.isr_ms = s_rtc.wdt_isr_ms;
  s_prev.wall_s = s_rtc.wall_s;
  s_prev.wall_at_ms = s_rtc.wall_at_ms;
  if (s_prev.culprit >= 0)
  {
    s_prev.culprit_ptr = s_rtc.task_ptr[static_cast<uint8_t>(s_prev.culprit)];
  }
  resolve_watchdog_name();
}

// Builds the reset text: the planned restart reason, a crash reset during a planned restart with its reason and
// phase (Z-581), the starving task and stage of a task watchdog reset, or the reset reason.
void build_reset_text()
{
  if (s_reset_reason == ESP_RST_SW && s_prev_restart != RestartReason::None)
  {
    snprintf(s_reset_text, sizeof(s_reset_text), "restart: %s", restart_reason_name(s_prev_restart));
  }
  else if (crash_escalation::reset_during_restart(is_crash(s_reset_reason), s_prev.restart_phase))
  {
    snprintf(s_reset_text, sizeof(s_reset_text), "%s (restart %s/%s)", reset_reason_str(s_reset_reason),
             restart_reason_name(s_prev.planned), crash_escalation::restart_phase_name(s_prev.restart_phase));
  }
  else if (s_reset_reason == ESP_RST_TASK_WDT && s_prev.culprit >= 0)
  {
    snprintf(s_reset_text, sizeof(s_reset_text), "%s (%s/%s)", reset_reason_str(s_reset_reason),
             task_name(static_cast<uint8_t>(s_prev.culprit)),
             stage_name(s_prev.stage[static_cast<uint8_t>(s_prev.culprit)]));
  }
  else
  {
    snprintf(s_reset_text, sizeof(s_reset_text), "%s", reset_reason_str(s_reset_reason));
  }
}

// Priority of supervised task `t` from the task table.
uint8_t task_priority(uint8_t t)
{
  switch (static_cast<Task>(t))
  {
#define SUPERVISOR_LIST_PRIORITY(id, name, priority)                                                                   \
  case Task::id:                                                                                                       \
    return priority;
    PLATFORM_TASKS(SUPERVISOR_LIST_PRIORITY)
#undef SUPERVISOR_LIST_PRIORITY
  default:
    return cfg::kTaskLowPriority;
  }
}

// Fills `out` (kTaskCount entries) with the supervised tasks that starved at the last task watchdog reset (over half
// the limit, like the culprit of analyse_previous_run); returns their number.
std::size_t fill_starved(crash_escalation::StarvedTask *out)
{
  std::size_t n = 0;
  for (uint8_t t = 0; t < kTaskCount; ++t)
  {
    if ((s_prev.subscribed_mask & (1u << t)) != 0 && s_prev.feed_age_ms[t] >= cfg::kWdtTimeoutMs / 2)
    {
      out[n++] = {task_name(t), task_priority(t), s_prev.feed_age_ms[t]};
    }
  }
  return n;
}

// The escalation counters of the RTC header as the library type.
crash_escalation::Counters counters_from_rtc()
{
  crash_escalation::Counters c;
  c.crash_streak = s_rtc.crash_streak;
  c.sw_restart_streak = s_rtc.sw_restart_streak;
  std::memcpy(c.crash_by, s_rtc.crash_by, sizeof c.crash_by);
  return c;
}

// Stores the escalation counters in the RTC header (the caller commits the CRC).
void counters_to_rtc(const crash_escalation::Counters &c)
{
  s_rtc.crash_streak = c.crash_streak;
  s_rtc.sw_restart_streak = c.sw_restart_streak;
  std::memcpy(s_rtc.crash_by, c.crash_by, sizeof c.crash_by);
}

namespace
{

// esp_restart() shutdown handler, run after every other one (registered first in early_init()): marks the restart
// phase AfterHandlers (AfterHandlersDisplayStopped when the ui handler stopped the display before), so a watchdog
// reset after it is known to have hit esp_restart_noos() or the chip reset (Z-581).
void mark_handlers_done()
{
  const auto now = crash_escalation::restart_phase_of(s_rtc.restart_phase);
  s_rtc.restart_phase = static_cast<uint8_t>(crash_escalation::phase_after_handlers(now));
}

} // namespace

namespace
{

// Thresholds of the escalation from app_config.h (operator-adjustable).
constexpr crash_escalation::Thresholds kThresholds{cfg::kCrashPartThreshold, cfg::kCrashWebOffThreshold,
                                                   cfg::kSafeModeCrashThreshold, cfg::kCrashRescueThreshold,
                                                   cfg::kSwRestartRescueThreshold};

// Clears the escalation counters on new firmware (a fix after a crash series starts clean) and after the reset
// button (a deliberate decision of the user).  Before the previous run is counted.
void clear_counters_on_boot()
{
  char sha[17] = {};
  esp_app_get_elf_sha256(sha, sizeof(sha));
  const bool new_firmware = std::strncmp(sha, s_rtc.app_sha, 16) != 0;
  if (new_firmware)
  {
    std::memcpy(s_rtc.app_sha, sha, sizeof(s_rtc.app_sha));
  }
  if (new_firmware || s_reset_reason == ESP_RST_EXT)
  {
    crash_escalation::Counters c = counters_from_rtc();
    crash_escalation::clear(c);
    counters_to_rtc(c);
  }
}

// Names the crashed task (watchdog name, or the task of a new core dump), counts the crash or fault restart of the
// previous run and stores the checksum of a present core dump.  `was_in_setup`: the previous run had not reached
// setup_done().
void count_previous_run(bool was_in_setup)
{
  char dump_task[kRtcNameCap] = {};
  uint32_t dump_crc = 0;
  const bool dump = read_coredump_culprit(dump_task, sizeof dump_task, dump_crc);
  note_seen_images();
  // A dump of an image that never ran here names no task of this run.
  const bool dump_new = crash_escalation::dump_is_new(dump, dump_crc, s_rtc.last_dump_crc) && !s_core.foreign;
  if (dump)
  {
    s_rtc.last_dump_crc = dump_crc;
  }
  crash_escalation::Counters c = counters_from_rtc();
  crash_escalation::BootKind kind = crash_escalation::BootKind::Clean;
  if (is_crash(s_reset_reason))
  {
    kind = crash_escalation::BootKind::Crash;
    // A watchdog reset names the task its interrupt caught, else the supervised task that starved longest (the one
    // of the reset text), never the task a core dump caught running (Z-726: tiT in lwIP counted as unknown).
    crash_escalation::StarvedTask starved_list[kTaskCount];
    const crash_escalation::StarvedTask *starved =
        crash_escalation::pick_starved(starved_list, fill_starved(starved_list));
    // The first listed name is the newest starved task (Z-897): blame the highest-priority starved one first, the
    // caught name when it is an HTTP request (its own user expired) or no supervised task starved.
    const bool request =
        crash_escalation::subsystem_of_task(s_prev.wdt_name, false) == crash_escalation::Subsystem::Web;
    const char *top = request || starved == nullptr ? s_prev.wdt_name : starved->name;
    const char *wdt_task = crash_escalation::watchdog_task(top, s_prev.wdt_name);
    const char *task = crash_escalation::pick_culprit(s_reset_reason == ESP_RST_TASK_WDT, wdt_task, dump_new,
                                                      dump_task);
    snprintf(s_culprit, sizeof s_culprit, "%s", task);
    s_culprit_subsystem = crash_escalation::subsystem_of_task(s_culprit, was_in_setup);
    if (starved != nullptr && std::strcmp(s_culprit, starved->name) == 0)
    {
      s_culprit_subsystem = crash_escalation::subsystem_of_starved(s_culprit, starved->priority, cfg::kTaskLowPriority,
                                                                   was_in_setup);
    }
  }
  else if (s_reset_reason == ESP_RST_SW)
  {
    const crash_escalation::Subsystem s = crash_escalation::subsystem_of_restart(restart_class(s_prev_restart));
    if (s != crash_escalation::Subsystem::Count)
    {
      kind = crash_escalation::BootKind::FaultRestart;
      s_culprit_subsystem = s;
    }
  }
  crash_escalation::record(c, kind, s_culprit_subsystem);
  counters_to_rtc(c);
}

// Logs the escalation decision when it leaves anything out (one line per boot).
void log_decision()
{
  if (s_decision.level == crash_escalation::Level::Normal)
  {
    return;
  }
  LOGW(kTag, "crash escalation: level %s, off mask 0x%02x, web %s, net %s, settings %s",
       crash_escalation::level_name(s_decision.level), static_cast<unsigned>(s_decision.disabled_mask),
       crash_escalation::web_mode_name(s_decision.web), crash_escalation::net_mode_name(s_decision.net),
       crash_escalation::settings_mode_name(s_decision.settings));
}

} // namespace

// Logs the reset, the crash streak and the escalation level, and after a crash the stage (and feed age) of every task
// and a stored core dump.
void log_previous_run()
{
  LOGI(kTag, "reset: %s, crash streak %lu, culprit '%s' (%s)", s_reset_text,
       static_cast<unsigned long>(s_rtc.crash_streak), s_culprit,
       crash_escalation::subsystem_name(s_culprit_subsystem));
  log_decision();
  if (s_prev.valid && is_crash(s_reset_reason))
  {
    for (uint8_t t = 0; t < kTaskCount; ++t)
    {
      if (s_prev.have_isr_time)
      {
        LOGW(kTag, "  %s: stage %s, last feed %lu ms before WDT%s", task_name(t), stage_name(s_prev.stage[t]),
             static_cast<unsigned long>(s_prev.feed_age_ms[t]),
             (s_prev.subscribed_mask & (1u << t)) ? "" : " (not watched)");
      }
      else
      {
        LOGW(kTag, "  %s: stage %s", task_name(t), stage_name(s_prev.stage[t]));
      }
    }
  }
  if (s_core.present.load())
  {
    LOGW(kTag, "core dump in flash: %u B (GET /api/coredump)", static_cast<unsigned>(s_core.size));
  }
}

} // namespace internal

// ESP_ERR_INVALID_STATE means the handler is already registered (esp_system.h): the repeat call of the contract.
esp_err_t register_phase_handler()
{
  const esp_err_t err = esp_register_shutdown_handler(&internal::mark_handlers_done);
  return err == ESP_ERR_INVALID_STATE ? ESP_OK : err;
}

#include "core/supervisor/import.inc"

// First call of setup(): reads the reset reason and the RTC breadcrumbs, counts the crash or fault restart of the
// previous run (counters cleared by new firmware or the reset button), takes the escalation decision of this boot,
// resets the breadcrumbs, arms the watchdog with the setup limit and checks a pending OTA image.
void early_init()
{
  s_task_handles[static_cast<uint8_t>(Task::App)] = xTaskGetCurrentTaskHandle();
  s_reset_reason = esp_reset_reason();
  // Power-on and brownout clear the RTC RAM; a deep-sleep wake keeps it, but the breadcrumbs of that session mean
  // nothing then.
  const bool cold_boot = s_reset_reason == ESP_RST_POWERON || s_reset_reason == ESP_RST_BROWNOUT ||
                         s_reset_reason == ESP_RST_UNKNOWN || s_reset_reason == ESP_RST_DEEPSLEEP;
  const bool header_ok = header_valid();

  analyse_previous_run(header_ok, cold_boot);
  if (header_ok && s_reset_reason == ESP_RST_SW &&
      s_rtc.planned_restart < static_cast<uint8_t>(RestartReason::Count))
  {
    s_prev_restart = static_cast<RestartReason>(s_rtc.planned_restart);
  }

  // Power on clears every counter (the whole header) like a fresh panel.
  if (!header_ok || s_reset_reason == ESP_RST_POWERON || s_reset_reason == ESP_RST_BROWNOUT ||
      s_reset_reason == ESP_RST_UNKNOWN)
  {
    std::memset(&s_rtc, 0, sizeof(s_rtc));
    s_rtc.magic = kMagic;
    s_rtc.version = kVersion;
    s_rtc.size = sizeof(RtcDiag);
  }
  const bool was_in_setup = s_rtc.in_setup != 0;
  s_rtc.planned_restart = static_cast<uint8_t>(RestartReason::None);
  internal::clear_counters_on_boot();
  // The core dump is read before the decision: its task names the crashed subsystem.
  load_coredump_info();
  internal::count_previous_run(was_in_setup);
  s_decision = crash_escalation::decide(counters_from_rtc(), internal::kThresholds);
  s_rtc.level = static_cast<uint8_t>(s_decision.level);
  s_rtc.in_setup = 1;

  const uint32_t now = uptime_ms();
  for (uint8_t t = 0; t < kMaxTasks; ++t)
  {
    s_rtc.stage[t] = static_cast<uint8_t>(Stage::Idle);
    s_rtc.stage_since_ms[t] = now;
    s_rtc.last_feed_ms[t] = now;
    s_rtc.task_ptr[t] = 0;
  }
  std::memset(s_rtc.task_name, 0, sizeof s_rtc.task_name);
  std::memset(s_rtc.idle_name, 0, sizeof s_rtc.idle_name);
  std::memset(s_rtc.idle_ptr, 0, sizeof s_rtc.idle_ptr);
  std::memset(s_rtc.guard_name, 0, sizeof s_rtc.guard_name);
  std::memset(s_rtc.guard_ptr, 0, sizeof s_rtc.guard_ptr);
  std::memset(s_rtc.wdt_name, 0, sizeof s_rtc.wdt_name);
  s_rtc.wall_s = 0;
  s_rtc.wall_at_ms = 0;
  s_rtc.subscribed_mask = 0;
  s_rtc.wdt_isr_ms = 0;
  s_rtc.restart_phase = static_cast<uint8_t>(crash_escalation::RestartPhase::None);
  portENTER_CRITICAL(&s_header_mux);
  header_commit();
  portEXIT_CRITICAL(&s_header_mux);
  // Registered before any other module (Wi-Fi registers its stop at esp_wifi_init()), so esp_restart(), which runs
  // the handlers newest first, runs this one last.
  const esp_err_t shut = register_phase_handler();
  if (shut != ESP_OK)
  {
    LOGE(kTag, "shutdown handler not registered: %s", esp_err_to_name(shut));
  }

  build_reset_text();

  // TWDT pilnuje także setup() – z długim limitem na czas startu
  const esp_err_t err = apply_wdt(cfg::kWdtSetupTimeoutMs);
  if (err != ESP_OK)
  {
    LOGE(kTag, "TWDT setup error: %s", esp_err_to_name(err));
  }
  register_task(Task::App);
  mark(Task::App, Stage::Setup);

  log_previous_run();
  ota_check_on_boot();
}

// True when the escalation left anything out of this boot.
bool safe_mode()
{
  return s_decision.level != crash_escalation::Level::Normal;
}

// True when subsystem `s` is not started on this boot.
bool disabled(Subsystem s)
{
  return s_decision.disabled(s);
}

// Web server mode of this boot.
WebMode web_mode()
{
  return s_decision.web;
}

// Network mode of this boot.
NetMode net_mode()
{
  return s_decision.net;
}

// True when the settings start from the firmware defaults on this boot.
bool settings_defaults()
{
  return s_decision.settings == crash_escalation::SettingsMode::Defaults;
}

// Escalation level of this boot.
crash_escalation::Level level()
{
  return s_decision.level;
}

// ESP-IDF reset reason of this start.
esp_reset_reason_t reset_reason()
{
  return s_reset_reason;
}

// Ui shutdown handler after the RGB panel stopped (Z-581): Handlers -> DisplayStopped in the RTC breadcrumb.  Runs on
// the restarting task inside esp_restart(); no log, the log is already flushed.
void note_display_stopped()
{
  const auto now = crash_escalation::restart_phase_of(s_rtc.restart_phase);
  s_rtc.restart_phase = static_cast<uint8_t>(crash_escalation::phase_after_display_stop(now));
}

// Reset text built at start.
const char *reset_reason_text()
{
  return s_reset_text;
}

// Planned restart reason of the previous run (None when it was not one).
RestartReason previous_restart_reason()
{
  return s_prev_restart;
}

// Task watchdog expiry of the previous run for a:\WATCHDOG.LOG (D-40, P-16): set after every task watchdog reset
// whose interrupt named a watched task or user, with its ESP-IDF name and pointer (0 when not known).  The supervisor
// culprit analysis only feeds the dashboard text.  Any task (s_prev is written once in early_init()).
WatchdogExpiry previous_watchdog_expiry()
{
  WatchdogExpiry out;
  if (s_reset_reason != ESP_RST_TASK_WDT || !s_prev.valid || s_prev.wdt_name[0] == '\0')
  {
    return out;
  }
  out.expired = true;
  out.task = s_prev.wdt_name;
  out.task_ptr = s_prev.wdt_ptr;
  out.isr_ms = s_prev.isr_ms;
  out.wall_s = s_prev.wall_s;
  out.wall_at_ms = s_prev.wall_at_ms;
  return out;
}

} // namespace supervisor
