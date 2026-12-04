#pragma once

// Crash-loop escalation of the supervisor (docs/stack-audit.md section 3, Z-542): pure logic, no hardware, tested
// in test/native/core/test_crash_escalation.
//
// At boot the supervisor names the task that crashed (the task watchdog name, or the task of a new core dump), maps it
// to a subsystem, counts the crash in RTC counters and asks decide() what this boot leaves out:
//  - a subsystem (CLU, plugins, screen UI) that crashed Thresholds::part times is not started,
//  - the web server answers only the rescue routes (Minimal) or does not start (Off),
//  - the network ignores the stored settings (factory AP) or runs only the access point,
//  - the settings start from the defaults (a crash at boot, e.g. a corrupt settings blob),
//  - Rescue: everything optional off and the firmware's own restarts refused (only OTA and the user's reboot).
// The counters are cleared by the supervisor (new firmware, reset button, power on, stable run).
//
// Threads: plain functions without state; the supervisor calls them at boot (setup) and from any task for the route
// and restart checks.

#include <cstddef>
#include <cstdint>

#include "crash_parts.h"

namespace crash_escalation
{

// Part of the product a crash is attributed to (the product's crash_parts.h; API names: subsystem_name()).
enum class Subsystem : std::uint8_t
{
#define CRASH_PARTS_ENUMERATOR(id, ...) id,
  CRASH_PARTS_SUBSYSTEMS(CRASH_PARTS_ENUMERATOR)
#undef CRASH_PARTS_ENUMERATOR
      Count
};
constexpr std::uint8_t kSubsystems = static_cast<std::uint8_t>(Subsystem::Count);
static_assert(kSubsystems <= 8, "crash_parts.h: Decision::disabled_mask has 8 bits");

// Room for `parts` per-subsystem counters placed right after a `head` byte field, rounded up so head and counters
// together end on an 8-byte boundary: products with different part counts keep the fields after them in place.
constexpr std::size_t padded_slots(std::size_t head, std::size_t parts)
{
  return (head + parts + 7) / 8 * 8 - head;
}

// What the web server serves: everything, only the rescue routes (web_route_allowed), or nothing.
enum class WebMode : std::uint8_t
{
  Full = 0,
  Minimal,
  Off,
};

// How the network starts: stored settings, factory network settings with the access point at once, or only the
// access point (no Ethernet, no station).
enum class NetMode : std::uint8_t
{
  Normal = 0,
  FactoryAp,
  ApOnly,
};

// Where the settings come from at boot: the stored ones (NVS) or the firmware defaults (NVS left as it is).
enum class SettingsMode : std::uint8_t
{
  Stored = 0,
  Defaults,
};

// Escalation level of one boot: nothing off, some parts off, or Rescue (see the header comment).
enum class Level : std::uint8_t
{
  Normal = 0,
  Limited,
  Rescue,
};

// Planned restart, in the classes the escalation tells apart: the user's reboot, OTA (also its rollback), the fault
// restarts it counts (internal memory shortage, then the product's: crash_parts.h) and any other (settings, shell...).
enum class Restart : std::uint8_t
{
  User = 0,
  Ota,
  HeapLow,
#define CRASH_PARTS_RESTART_ENUMERATOR(id, subsystem) id,
  CRASH_PARTS_FAULT_RESTARTS(CRASH_PARTS_RESTART_ENUMERATOR)
#undef CRASH_PARTS_RESTART_ENUMERATOR
      Other,
};

// What ended the previous run: nothing counted, a crash (panic or a watchdog), or a fault restart (HeapLow, LuaPanic).
enum class BootKind : std::uint8_t
{
  Clean = 0,
  Crash,
  FaultRestart,
};

// Thresholds of decide(); the firmware fills them from cfg::kCrash* (operator-adjustable), so no defaults here.
struct Thresholds
{
  std::uint8_t part;            // crashes of one subsystem: it is switched off (web Minimal, net factory AP...)
  std::uint8_t web_off;         // crashes of the web server: web Off and access point only
  std::uint32_t safe_mode;      // crashes in a row of any kind: no screen UI (the safe mode of 0.1.x)
  std::uint32_t rescue;         // crashes in a row of any kind: Rescue
  std::uint8_t rescue_restarts; // fault restarts in a row: Rescue
};

// Counters kept in RTC memory between boots.
struct Counters
{
  std::uint32_t crash_streak = 0;               // crashes in a row (at most kMaxCrashStreak)
  std::uint8_t crash_by[kSubsystems] = {};      // crashes and fault restarts per subsystem (at most 255)
  std::uint8_t sw_restart_streak = 0;           // fault restarts in a row (at most 255)
};

// Upper bound of Counters::crash_streak (the supervisor counted to 1000 before the escalation).
constexpr std::uint32_t kMaxCrashStreak = 1000;

// Result of decide() for one boot.
struct Decision
{
  std::uint8_t disabled_mask = 0; // bit (1 << Subsystem) for every subsystem not started
  WebMode web = WebMode::Full;
  NetMode net = NetMode::Normal;
  SettingsMode settings = SettingsMode::Stored;
  Level level = Level::Normal;

  // True when `s` is not started on this boot.
  bool disabled(Subsystem s) const
  {
    return (disabled_mask & (1u << static_cast<std::uint8_t>(s))) != 0;
  }
};

// Subsystem of the task named `task` (ESP-IDF task name or task watchdog user): the CLU (Lua) task and
// tfbus; cluplug, cluio,
// mqtt_task (plugins); ui; httpd and the request users "http_*" (web); net, tiT, sys_evt, wifi, arduino_events (net);
// loopTask during setup() (boot); anything else, loopTask after setup(), nullptr or "" (unknown).
Subsystem subsystem_of_task(const char *task, bool in_setup);

// Subsystem a fault restart is counted against (HeapLow: Unknown, LuaPanic: CLU); Count for the other classes,
// which are not faults.
Subsystem subsystem_of_restart(Restart r);

// True when a core dump is present and its checksum differs from the one read at an earlier boot (a dump that was not
// downloaded keeps its checksum, so it does not name the task of a later crash).
bool dump_is_new(bool present, std::uint32_t crc, std::uint32_t last_crc);

// Images seen on this device under this product: the app ELF SHA-256 prefixes (hex, kShaLen
// characters as ESP-IDF keeps them, CONFIG_APP_RETRIEVE_LEN_ELF_SHA = 9) of the last kSeenImages images that booted,
// newest first.  Stored as one NVS blob by the supervisor; trivially copyable.
inline constexpr std::size_t kShaLen = 9;
inline constexpr std::size_t kSeenImages = 4;
struct SeenImages
{
  char sha[kSeenImages][kShaLen + 1];
  std::uint8_t count;
};

// True when `list` is usable as read from storage: count at most kSeenImages, every used entry 1..kShaLen characters
// and terminated, the unused ones empty.
bool seen_images_valid(const SeenImages &list);

// Puts `sha` (cut to kShaLen characters) first in `list`, removes an older copy of it and drops the oldest entry
// beyond kSeenImages.  Returns true when `list` changed (the caller writes it only then); an empty or nullptr `sha`
// changes nothing.
bool seen_images_add(SeenImages &list, const char *sha);

// A core dump written by an image that never ran on this device under this product: `dump_sha` is neither the
// running image's `own_sha` nor in `seen` (both compared over their common length).  False when `dump_sha` is
// unknown (nullptr or empty) or `seen` is nullptr (list unreadable): unknown is not foreign.  The same product's
// previous version after an OTA update and an image rolled back after its crash are in `seen`, so not foreign.
bool dump_is_foreign(const char *dump_sha, const char *own_sha, const SeenImages *seen);

// True when `sha` is a usable app SHA: not nullptr, not empty, every character a hex digit.  An all-zero summary
// field (the IDF summary of an older-format dump) reads as an empty string, so it is not usable.
bool sha_usable(const char *sha);

// Name of the task that crashed: after a task watchdog reset the name its interrupt caught (`wdt_name`), after any
// other crash the task of a new core dump; "" when unknown.  Never nullptr.
const char *pick_culprit(bool task_watchdog, const char *wdt_name, bool dump_new, const char *dump_task);

// The decision of the OTA confirmation (Z-896): every task in `expected_mask` subscribed to the watchdog and all fed in
// time (`tasks_alive`), the web server started and its task handled a local probe within `http_limit_ms`
// (`http_age_ms`; `http_seen` false: never).  No network reachability in it: a LAN outage must not roll an image back.
bool ota_image_healthy(std::uint32_t expected_mask, std::uint32_t subscribed_mask, bool tasks_alive, bool http_started,
                       bool http_seen, std::uint32_t http_age_ms, std::uint32_t http_limit_ms);

// A supervised task that did not feed before a task watchdog reset (Z-897).
struct StarvedTask
{
  const char *name = nullptr;
  std::uint8_t priority = 0;
  std::uint32_t feed_age_ms = 0;
};

// The task to blame among `tasks` (`count`), or nullptr without any: the one with the highest priority, as a task
// that hogs the CPU starves only those below it; on equal priority the one that did not feed for longer.  The watchdog
// text cannot tell: it lists the starved tasks newest registration first (SLIST_INSERT_HEAD in ESP-IDF task_wdt.c).
const StarvedTask *pick_starved(const StarvedTask *tasks, std::size_t count);

// Subsystem charged for starved task `name`: subsystem_of_task(), but a network task at `low_priority` or below does
// not count against the network (Unknown): it only waited for the CPU, and Net crashes take the panel off the LAN.
Subsystem subsystem_of_starved(const char *name, std::uint8_t priority, std::uint8_t low_priority, bool in_setup);

// Task named by a task watchdog reset: the name the watchdog interrupt caught (`caught`), else the supervised task that
// went longest without feeding (`feed_culprit`, the culprit of the reset text), else ""; never nullptr (Z-726: an
// empty caught name counted the crash as unknown).
const char *watchdog_task(const char *caught, const char *feed_culprit);

// Counts what ended the previous run: a crash adds one to crash_streak and to the culprit subsystem, a fault restart
// one to sw_restart_streak and to the subsystem of the restart; Clean changes nothing.  Counters saturate.
void record(Counters &c, BootKind kind, Subsystem s);

// Clears every counter (new firmware, reset button, power on, stable run).
void clear(Counters &c);
// True when every counter is zero (nothing for a stable run to clear).
bool is_clear(const Counters &c);

// Decision of one boot from the counters (docs/stack-audit.md 3.3):
//  - CLU, Plugins, Ui each off at crash_by >= t.part; Ui also off at crash_streak >= t.safe_mode,
//  - Web: Minimal at crash_by[Web] >= t.part, Off with net ApOnly at >= t.web_off,
//  - Net: FactoryAp at crash_by[Net] >= t.part (also over ApOnly),
//  - Boot: settings Defaults at crash_by[Boot] >= t.part,
//  - Rescue at crash_streak >= t.rescue or sw_restart_streak >= t.rescue_restarts: CLU, Plugins and Ui off,
//    web
//    Minimal, net FactoryAp (the settings choice stays).
// Level Limited when anything differs from a normal boot, Normal otherwise.
Decision decide(const Counters &c, const Thresholds &t);

// True when the firmware may restart for `r` at `level`: in Rescue only the user's reboot and OTA.
bool restart_allowed(Level level, Restart r);

// Milliseconds until a boot that left parts out (level not Normal) restarts to retry them after `delay_ms` of uptime:
// 0 for a Normal decision (no retry pending), else delay_ms - uptime_ms, at least 1 (due now).
std::uint32_t retry_in_ms(const Decision &d, std::uint32_t uptime_ms, std::uint32_t delay_ms);

// True when the retry restart of a decision that left parts out is due (uptime_ms >= delay_ms); false when Normal.
bool retry_due(const Decision &d, std::uint32_t uptime_ms, std::uint32_t delay_ms);

// True when a restart for `r` must wait until a new firmware image is confirmed (`ota_pending`): only the user's
// reboot and Other.  Ota (also a rollback) goes at once; HeapLow and LuaPanic are faults, so a rollback is right.
bool restart_waits_for_ota(Restart r, bool ota_pending);

// True when the route `uri` (as registered, e.g. "/api/status", "/*") is served in `mode`: every route in Full, none
// in Off; in Minimal the shared login routes (/api/auth, /api/setup, /api/login, /api/logout: OTA and reboot need a
// session) and the product's list (crash_parts.h CRASH_PARTS_MINIMAL_ROUTES: status, log, core dump, OTA, reboot,
// page files "/*").
bool web_route_allowed(WebMode mode, const char *uri);

// Phase of a planned restart kept in the RTC breadcrumbs (Z-581): the supervisor stores Handlers right before
// esp_restart() and its own shutdown handler, which esp_restart() runs last, stores AfterHandlers; esp_restart() then
// enters esp_restart_noos(), which arms the RTC watchdog for 1 s before it resets the chip.  The ui shutdown handler
// (boards with a display, 0.5.1) moves Handlers to DisplayStopped once the RGB panel and its DMA are stopped, so the
// next run tells a reset with the display stopped from one without.
enum class RestartPhase : std::uint8_t
{
  None = 0,
  Handlers = 1,                    // esp_restart() called, the shutdown handlers (Wi-Fi stop and others) run
  AfterHandlers = 2,               // every shutdown handler returned, the display was not stopped
  DisplayStopped = 3,              // the display was stopped, other shutdown handlers may still run
  AfterHandlersDisplayStopped = 4, // every shutdown handler returned and the display was stopped
};

// Phase read from the breadcrumbs: values out of range (power-on garbage) read as None.
RestartPhase restart_phase_of(std::uint8_t raw);

// Phase after the display stop confirmed during the shutdown handlers: Handlers -> DisplayStopped; any other phase is
// kept (a stop outside a restart, e.g. before deep sleep, leaves None).
RestartPhase phase_after_display_stop(RestartPhase p);

// Phase stored by the supervisor's last shutdown handler: DisplayStopped -> AfterHandlersDisplayStopped, anything
// else -> AfterHandlers.
RestartPhase phase_after_handlers(RestartPhase p);

// True when a crash reset (`crash`) ended a run that had already begun a planned restart (`phase` not None): the
// reset text then names the restart and the phase instead of an unexplained watchdog.
bool reset_during_restart(bool crash, RestartPhase phase);

// "in_handlers", "after_handlers", "in_handlers/display_stopped", "after_handlers/display_stopped", "none".
const char *restart_phase_name(RestartPhase p);

// API names from the product's crash_parts.h (e.g. "plugins", "ui", "web", "net", "boot"), "unknown" ("?" out of
// range).
const char *subsystem_name(Subsystem s);
// "full", "minimal", "off".
const char *web_mode_name(WebMode m);
// "normal", "factory_ap", "ap_only".
const char *net_mode_name(NetMode m);
// "stored", "defaults".
const char *settings_mode_name(SettingsMode m);
// "normal", "limited", "rescue".
const char *level_name(Level l);

} // namespace crash_escalation
