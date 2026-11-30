#pragma once

// a:\WATCHDOG.LOG of the CLU (F-94, D-40), pure logic for the CLU (Lua) task.
// The CLU: os_watchdog_expired posts the expired task, watchdog_monitor_task (dump:432872-432950) opens
// CFG_WATCHDOG_LOG_FILE with "a+", writes one line with the local RTC time, the task descriptor pointer
// and the task name, closes the file and resets the CPU.  The file is never trimmed by the CLU.
// The panel cannot write while its task watchdog fires (the ESP-IDF panic resets it), so the supervisor
// keeps the data in RTC memory and the CLU (Lua) task appends the line once after the restart (D-40).
// No hardware, no logging, no shared state.

#include <cstddef>
#include <cstdint>
#include <ctime>

namespace clu_watchdog_log
{

// File name on volume a: (CFG_WATCHDOG_LOG_FILE, `read WATCHDOG.LOG` on the CLU telnet).
inline constexpr const char *kFileName = "WATCHDOG.LOG";
// Room for one line: the fixed words, a date, a pointer and a task name of up to 32 characters.
inline constexpr std::size_t kLineCap = 128;

// Unix time of the expiry from the last wall-clock sample taken before it: `wall_s` (0 = the clock was not
// set) at uptime `wall_at_ms`, expiry at uptime `expiry_ms`.  -1 when the clock was not set.
std::int64_t expiry_epoch(std::uint32_t wall_s, std::uint32_t wall_at_ms, std::uint32_t expiry_ms);

// What the CLU (Lua) task does with the line now.
enum class Step : std::uint8_t
{
  Nothing,    // no task watchdog expiry with a known task in the previous run
  Wait,       // expiry time known, the local time zone not yet (clock not set in this run)
  WriteKnown, // write with the expiry time as local time
  WriteUptime // clock was never set before the expiry: write the time since start from 1970-01-01 (UTC)
};

// Decision: `expired` = the previous run ended by a task watchdog with a known task; `expiry_known` =
// expiry_epoch() >= 0; `clock_set_now` = the clock (and so its time zone) is set in this run.
Step decide(bool expired, bool expiry_known, bool clock_set_now);

// Writes "[YYYY-MM-DD HH:MM:SS] OS watchdog expired for task [<ptr>] <name>\n" as fprintf with
// "[%d-%02d-%02d %02d:%02d:%02d] OS watchdog expired for task [%p] %s\n" on the CLU: year without padding,
// MQX %p = lowercase hex without leading zeros and without "0x" (_io_doprint 0x433b2, _io_doprint_prt
// 0x4397a).  Returns the length, 0 when it does not fit in `cap`.
std::size_t format_line(const std::tm &time, std::uint32_t task_ptr, const char *task_name, char *out,
                        std::size_t cap);

// True when `line_bytes` more fit the store: the whole store and the file stay within their limits.
bool fits(std::size_t store_bytes, std::size_t file_bytes, std::size_t line_bytes, std::size_t store_max,
          std::size_t file_max);

// Room of a task or watchdog user name as the supervisor keeps it in RTC memory (FreeRTOS name length 16).
inline constexpr std::size_t kNameCap = 16;

// Task name of the line (A-11): the ESP-IDF task name of the panel, except the task that runs Lua (`lua_task`, the
// name the caller takes from the task table), which is "Lua_Task" like the CLU task of Lua_Task.  nullptr gives "".
const char *clu_task_name(const char *idf_name, const char *lua_task);

// One known name with its pointer: a task of the supervisor, an idle task or the creator of an HTTP request watchdog
// user (operator NEW-19 2026-10-14: name = the guard name, pointer = the task that created it).
struct NamedPtr
{
  const char *name = nullptr;
  std::uint32_t ptr = 0;
};

// The pointer of the first entry whose name equals `name` (at most kNameCap - 1 characters compared, like the
// stored names); 0 when none matches or `name` is empty.
std::uint32_t match_pointer(const char *name, const NamedPtr *table, std::size_t count);

// Collects the name of the first task the ESP-IDF watchdog lists, from the pieces its message handler gets: per task
// "\n - ", the name, the CPU text " (CPU 0)" / " (CPU 1)" / " (CPU 0/1)" (esp_task_wdt_print_triggered_tasks of the
// SDK, literals read from task_wdt.c.obj of libesp_system.a, Z-220); the first piece after the dash piece is kept.
// The dash piece is taken with or without its leading line feed.  IRAM-safe: no allocation, no library calls besides
// byte copies.
struct NameCatcher
{
  char name[kNameCap] = {};
  bool after_dash = false;
  bool done = false;

  // Takes one piece of the message.
  void piece(const char *msg);
};

} // namespace clu_watchdog_log
