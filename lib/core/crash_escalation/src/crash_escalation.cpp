// Crash-loop escalation decisions (crash_escalation.h): task to subsystem, culprit choice, counters, the boot decision,
// the restart and web route filters, and the API names.

#include "crash_escalation.h"

#include <cstring>

namespace crash_escalation
{

namespace
{

// Task name to subsystem (docs/stack-audit.md 3.1).  loopTask and the "http_" users are handled apart.
struct TaskEntry
{
  const char *name;
  Subsystem subsystem;
};
constexpr TaskEntry kTasks[] = {
#define CRASH_PARTS_TASK_ENTRY(name, subsystem) {name, Subsystem::subsystem},
    CRASH_PARTS_TASKS(CRASH_PARTS_TASK_ENTRY)
#undef CRASH_PARTS_TASK_ENTRY
};

// Prefix of the task watchdog users of long HTTP requests (supervisor::WdtRequestGuard names, e.g. "http_ota").
constexpr const char *kHttpUserPrefix = "http_";
// Arduino task that runs setup() and loop().
constexpr const char *kLoopTask = "loopTask";

// Routes the web server keeps in WebMode::Minimal (web_route_allowed).
constexpr const char *kMinimalRoutes[] = {
#define CRASH_PARTS_MINIMAL_ROUTE_ENTRY(uri) uri,
    CRASH_PARTS_MINIMAL_ROUTES(CRASH_PARTS_MINIMAL_ROUTE_ENTRY)
#undef CRASH_PARTS_MINIMAL_ROUTE_ENTRY
};

// The shared login routes (web/auth.h, since 0.9.30) also stay in WebMode::Minimal: OTA and reboot need a session, so
// the page must read the access state, set the first password, log in and out.  /api/password stays out (no setting
// changes in that mode).
constexpr const char *kLoginRoutes[] = {"/api/auth", "/api/setup", "/api/login", "/api/logout"};

// Subsystems decide() can leave out (the rest of the panel always starts).
constexpr Subsystem kOptional[] = {
#define CRASH_PARTS_OPTIONAL_ENTRY(subsystem) Subsystem::subsystem,
    CRASH_PARTS_OPTIONAL(CRASH_PARTS_OPTIONAL_ENTRY)
#undef CRASH_PARTS_OPTIONAL_ENTRY
};

// Adds one to an 8-bit counter, stopping at 255.
void bump(std::uint8_t &v)
{
  if (v < 0xFF)
  {
    ++v;
  }
}

// True when `n` reached the threshold `t`.
bool at(std::uint32_t n, std::uint32_t t)
{
  return n >= t;
}

// Web and network part of decide() from the web and net crash counts.
void decide_network(const Counters &c, const Thresholds &t, Decision &d)
{
  const std::uint8_t web = c.crash_by[static_cast<std::uint8_t>(Subsystem::Web)];
  const std::uint8_t net = c.crash_by[static_cast<std::uint8_t>(Subsystem::Net)];
  if (at(web, t.part))
  {
    d.web = WebMode::Minimal;
  }
  if (at(web, t.web_off))
  {
    d.web = WebMode::Off;
    d.net = NetMode::ApOnly;
  }
  if (at(net, t.part))
  {
    d.net = NetMode::FactoryAp;
  }
}

} // namespace

// Subsystem of the task named `task` (table kTasks, "http_" users, loopTask by the setup flag).
Subsystem subsystem_of_task(const char *task, bool in_setup)
{
  if (task == nullptr || task[0] == '\0')
  {
    return Subsystem::Unknown;
  }
  for (const TaskEntry &e : kTasks)
  {
    if (std::strcmp(task, e.name) == 0)
    {
      return e.subsystem;
    }
  }
  if (std::strncmp(task, kHttpUserPrefix, std::strlen(kHttpUserPrefix)) == 0)
  {
    return Subsystem::Web;
  }
  if (std::strcmp(task, kLoopTask) == 0 && in_setup)
  {
    return Subsystem::Boot;
  }
  return Subsystem::Unknown;
}

// Subsystem of a fault restart; Count for a restart that is not a fault.
Subsystem subsystem_of_restart(Restart r)
{
  switch (r)
  {
  case Restart::HeapLow:
    return Subsystem::Unknown;
#define CRASH_PARTS_RESTART_CASE(id, subsystem)                                                                        \
  case Restart::id:                                                                                                    \
    return Subsystem::subsystem;
    CRASH_PARTS_FAULT_RESTARTS(CRASH_PARTS_RESTART_CASE)
#undef CRASH_PARTS_RESTART_CASE
  case Restart::User:
  case Restart::Ota:
  case Restart::Other:
    break;
  }
  return Subsystem::Count;
}

// True for a present dump whose checksum was not seen before.
bool dump_is_new(bool present, std::uint32_t crc, std::uint32_t last_crc)
{
  return present && crc != last_crc;
}

namespace
{
// True when the hex prefixes `a` and `b` (both non-empty) agree over their common length.
bool same_sha(const char *a, const char *b)
{
  std::size_t i = 0;
  for (; a[i] != '\0' && b[i] != '\0'; ++i)
  {
    if (a[i] != b[i])
    {
      return false;
    }
  }
  return i > 0;
}
} // namespace

// Count in range, used entries 1..kShaLen characters, unused ones empty.
bool seen_images_valid(const SeenImages &list)
{
  if (list.count > kSeenImages)
  {
    return false;
  }
  for (std::size_t i = 0; i < kSeenImages; ++i)
  {
    const std::size_t len = strnlen(list.sha[i], kShaLen + 1);
    const bool used = i < list.count;
    if (len > kShaLen || (used && len == 0) || (!used && len != 0))
    {
      return false;
    }
  }
  return true;
}

// Moves or inserts `sha` at the front; true when the list changed.
bool seen_images_add(SeenImages &list, const char *sha)
{
  if (sha == nullptr || sha[0] == '\0')
  {
    return false;
  }
  char cut[kShaLen + 1] = {};
  std::strncpy(cut, sha, kShaLen);
  if (list.count > 0 && std::strcmp(list.sha[0], cut) == 0)
  {
    return false;
  }
  std::size_t last = list.count < kSeenImages ? list.count : kSeenImages - 1;
  for (std::size_t i = 1; i < list.count; ++i)
  {
    if (std::strcmp(list.sha[i], cut) == 0)
    {
      last = i;
      break;
    }
  }
  if (last == list.count)
  {
    list.count = static_cast<std::uint8_t>(list.count + 1);
  }
  for (std::size_t i = last; i > 0; --i)
  {
    std::memcpy(list.sha[i], list.sha[i - 1], kShaLen + 1);
  }
  std::memcpy(list.sha[0], cut, kShaLen + 1);
  return true;
}

// Foreign = known dump SHA, readable list, and no match with the running image or a seen one.
bool dump_is_foreign(const char *dump_sha, const char *own_sha, const SeenImages *seen)
{
  if (dump_sha == nullptr || dump_sha[0] == '\0' || seen == nullptr)
  {
    return false;
  }
  if (own_sha != nullptr && same_sha(dump_sha, own_sha))
  {
    return false;
  }
  for (std::size_t i = 0; i < seen->count && i < kSeenImages; ++i)
  {
    if (same_sha(dump_sha, seen->sha[i]))
    {
      return false;
    }
  }
  return true;
}

// True when `sha` is non-empty and holds only hex digits.
bool sha_usable(const char *sha)
{
  if (sha == nullptr || sha[0] == '\0')
  {
    return false;
  }
  for (const char *c = sha; *c != '\0'; ++c)
  {
    const bool hex = (*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'f') || (*c >= 'A' && *c <= 'F');
    if (!hex)
    {
      return false;
    }
  }
  return true;
}

// The watchdog name after a task watchdog reset, the dump task after another crash with a new dump; "" otherwise.
const char *pick_culprit(bool task_watchdog, const char *wdt_name, bool dump_new, const char *dump_task)
{
  if (task_watchdog)
  {
    return wdt_name != nullptr ? wdt_name : "";
  }
  if (dump_new && dump_task != nullptr)
  {
    return dump_task;
  }
  return "";
}

// See crash_escalation.h.
bool ota_image_healthy(std::uint32_t expected_mask, std::uint32_t subscribed_mask, bool tasks_alive, bool http_started,
                       bool http_seen, std::uint32_t http_age_ms, std::uint32_t http_limit_ms)
{
  const bool expected_there = (subscribed_mask & expected_mask) == expected_mask;
  return expected_there && tasks_alive && http_started && http_seen && http_age_ms <= http_limit_ms;
}

// See crash_escalation.h.
const StarvedTask *pick_starved(const StarvedTask *tasks, std::size_t count)
{
  const StarvedTask *best = nullptr;
  for (std::size_t i = 0; tasks != nullptr && i < count; ++i)
  {
    const StarvedTask &t = tasks[i];
    if (best == nullptr || t.priority > best->priority ||
        (t.priority == best->priority && t.feed_age_ms > best->feed_age_ms))
    {
      best = &t;
    }
  }
  return best;
}

// See crash_escalation.h.
Subsystem subsystem_of_starved(const char *name, std::uint8_t priority, std::uint8_t low_priority, bool in_setup)
{
  const Subsystem s = subsystem_of_task(name, in_setup);
  return s == Subsystem::Net && priority <= low_priority ? Subsystem::Unknown : s;
}

// Caught watchdog name, else the feed-age culprit, else ""; see crash_escalation.h.
const char *watchdog_task(const char *caught, const char *feed_culprit)
{
  if (caught != nullptr && caught[0] != '\0')
  {
    return caught;
  }
  return feed_culprit != nullptr ? feed_culprit : "";
}

// Counts a crash or a fault restart against `s` (a subsystem out of range only bumps the streak).
void record(Counters &c, BootKind kind, Subsystem s)
{
  if (kind == BootKind::Clean)
  {
    return;
  }
  if (kind == BootKind::Crash)
  {
    if (c.crash_streak < kMaxCrashStreak)
    {
      ++c.crash_streak;
    }
  }
  else
  {
    bump(c.sw_restart_streak);
  }
  const std::uint8_t i = static_cast<std::uint8_t>(s);
  if (i < kSubsystems)
  {
    bump(c.crash_by[i]);
  }
}

// Sets every counter to zero.
void clear(Counters &c)
{
  c = Counters{};
}

// True when the streaks and every per-subsystem count are zero.
bool is_clear(const Counters &c)
{
  if (c.crash_streak != 0 || c.sw_restart_streak != 0)
  {
    return false;
  }
  for (const std::uint8_t n : c.crash_by)
  {
    if (n != 0)
    {
      return false;
    }
  }
  return true;
}

// Applies the thresholds (header comment) in the order of docs/stack-audit.md 3.3; Rescue last, so it wins.
Decision decide(const Counters &c, const Thresholds &t)
{
  Decision d;
  for (const Subsystem s : kOptional)
  {
    if (at(c.crash_by[static_cast<std::uint8_t>(s)], t.part))
    {
      d.disabled_mask |= static_cast<std::uint8_t>(1u << static_cast<std::uint8_t>(s));
    }
  }
  if (at(c.crash_streak, t.safe_mode))
  {
#define CRASH_PARTS_SAFE_MODE_BIT(subsystem)                                                                           \
  d.disabled_mask |= static_cast<std::uint8_t>(1u << static_cast<std::uint8_t>(Subsystem::subsystem));
    CRASH_PARTS_SAFE_MODE(CRASH_PARTS_SAFE_MODE_BIT)
#undef CRASH_PARTS_SAFE_MODE_BIT
  }
  decide_network(c, t, d);
  if (at(c.crash_by[static_cast<std::uint8_t>(Subsystem::Boot)], t.part))
  {
    d.settings = SettingsMode::Defaults;
  }
  if (at(c.crash_streak, t.rescue) || at(c.sw_restart_streak, t.rescue_restarts))
  {
    for (const Subsystem s : kOptional)
    {
      d.disabled_mask |= static_cast<std::uint8_t>(1u << static_cast<std::uint8_t>(s));
    }
    d.web = WebMode::Minimal;
    d.net = NetMode::FactoryAp;
    d.level = Level::Rescue;
    return d;
  }
  const bool limited = d.disabled_mask != 0 || d.web != WebMode::Full || d.net != NetMode::Normal ||
                       d.settings != SettingsMode::Stored;
  d.level = limited ? Level::Limited : Level::Normal;
  return d;
}

// In Rescue only the user's reboot and OTA restart the panel; at the other levels every restart does.
bool restart_allowed(Level level, Restart r)
{
  if (level != Level::Rescue)
  {
    return true;
  }
  return r == Restart::User || r == Restart::Ota;
}

// Parts left out by the escalation are retried after a stable run (op. 2026-11-10): the time left, 0 when nothing is
// left out, 1 once due so a pending retry never reads as none.
std::uint32_t retry_in_ms(const Decision &d, std::uint32_t uptime_ms, std::uint32_t delay_ms)
{
  if (d.level == Level::Normal)
  {
    return 0;
  }
  return uptime_ms < delay_ms ? delay_ms - uptime_ms : 1;
}

// Due once the uptime reaches the delay, only for a decision that left something out.
bool retry_due(const Decision &d, std::uint32_t uptime_ms, std::uint32_t delay_ms)
{
  return d.level != Level::Normal && uptime_ms >= delay_ms;
}

// A planned restart (User, Other) waits for the OTA confirmation; every other class or a confirmed image goes on.
bool restart_waits_for_ota(Restart r, bool ota_pending)
{
  return ota_pending && (r == Restart::User || r == Restart::Other);
}

// Full: all; Off: none; Minimal: the exact routes of kLoginRoutes and kMinimalRoutes.
bool web_route_allowed(WebMode mode, const char *uri)
{
  if (mode == WebMode::Full)
  {
    return true;
  }
  if (mode == WebMode::Off || uri == nullptr)
  {
    return false;
  }
  for (const char *r : kLoginRoutes)
  {
    if (std::strcmp(uri, r) == 0)
    {
      return true;
    }
  }
  for (const char *r : kMinimalRoutes)
  {
    if (std::strcmp(uri, r) == 0)
    {
      return true;
    }
  }
  return false;
}

// API name of a subsystem.
const char *subsystem_name(Subsystem s)
{
  switch (s)
  {
#define CRASH_PARTS_NAME_CASE(id, name)                                                                                \
  case Subsystem::id:                                                                                                  \
    return name;
    CRASH_PARTS_SUBSYSTEMS(CRASH_PARTS_NAME_CASE)
#undef CRASH_PARTS_NAME_CASE
  case Subsystem::Count:
    break;
  }
  return "?";
}

// API name of a web mode.
const char *web_mode_name(WebMode m)
{
  switch (m)
  {
  case WebMode::Full:
    return "full";
  case WebMode::Minimal:
    return "minimal";
  case WebMode::Off:
    return "off";
  }
  return "?";
}

// API name of a network mode.
const char *net_mode_name(NetMode m)
{
  switch (m)
  {
  case NetMode::Normal:
    return "normal";
  case NetMode::FactoryAp:
    return "factory_ap";
  case NetMode::ApOnly:
    return "ap_only";
  }
  return "?";
}

// API name of a settings source.
const char *settings_mode_name(SettingsMode m)
{
  return m == SettingsMode::Defaults ? "defaults" : "stored";
}

// API name of a level.
const char *level_name(Level l)
{
  switch (l)
  {
  case Level::Normal:
    return "normal";
  case Level::Limited:
    return "limited";
  case Level::Rescue:
    return "rescue";
  }
  return "?";
}

// Range check of the breadcrumb byte.
RestartPhase restart_phase_of(std::uint8_t raw)
{
  return raw <= static_cast<std::uint8_t>(RestartPhase::AfterHandlersDisplayStopped) ? static_cast<RestartPhase>(raw)
                                                                                     : RestartPhase::None;
}

// The display stop counts only while the shutdown handlers run.
RestartPhase phase_after_display_stop(RestartPhase p)
{
  return p == RestartPhase::Handlers ? RestartPhase::DisplayStopped : p;
}

// The end of the handlers keeps the "display stopped" mark.
RestartPhase phase_after_handlers(RestartPhase p)
{
  return p == RestartPhase::DisplayStopped ? RestartPhase::AfterHandlersDisplayStopped : RestartPhase::AfterHandlers;
}

// A crash during the restart path; a clean restart or a crash outside it is not one.
bool reset_during_restart(bool crash, RestartPhase phase)
{
  return crash && phase != RestartPhase::None;
}

// Names of the restart phases for the reset text.
const char *restart_phase_name(RestartPhase p)
{
  switch (p)
  {
  case RestartPhase::Handlers:
    return "in_handlers";
  case RestartPhase::AfterHandlers:
    return "after_handlers";
  case RestartPhase::DisplayStopped:
    return "in_handlers/display_stopped";
  case RestartPhase::AfterHandlersDisplayStopped:
    return "after_handlers/display_stopped";
  case RestartPhase::None:
    break;
  }
  return "none";
}

} // namespace crash_escalation
