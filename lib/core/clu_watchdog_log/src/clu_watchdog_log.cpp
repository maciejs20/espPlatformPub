// a:\WATCHDOG.LOG of the CLU (F-94, D-40): time of the expiry, write decision, line format, the size check, the
// task name of the line, the pointer of a name and the catcher of the watchdog message.  Declarations in
// clu_watchdog_log.h.

#include "clu_watchdog_log.h"

#include <cstdio>
#include <cstring>

namespace clu_watchdog_log
{

// Expiry time from the last wall-clock sample; whole seconds elapsed since the sample are added.
std::int64_t expiry_epoch(std::uint32_t wall_s, std::uint32_t wall_at_ms, std::uint32_t expiry_ms)
{
  if (wall_s == 0)
  {
    return -1;
  }
  // Both times are millis() of the same run, so the unsigned difference is right across the 2^32 wrap; a sample
  // taken after the expiry (signed difference negative) adds nothing.
  const std::uint32_t diff_ms = expiry_ms - wall_at_ms;
  const std::uint32_t after_ms = static_cast<std::int32_t>(diff_ms) >= 0 ? diff_ms : 0u;
  return static_cast<std::int64_t>(wall_s) + static_cast<std::int64_t>(after_ms / 1000u);
}

// See Step.
Step decide(bool expired, bool expiry_known, bool clock_set_now)
{
  if (!expired)
  {
    return Step::Nothing;
  }
  if (!expiry_known)
  {
    return Step::WriteUptime;
  }
  return clock_set_now ? Step::WriteKnown : Step::Wait;
}

// fprintf of watchdog_monitor_task with the MQX %p.
std::size_t format_line(const std::tm &time, std::uint32_t task_ptr, const char *task_name, char *out,
                        std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return 0;
  }
  const int n = std::snprintf(out, cap, "[%d-%02d-%02d %02d:%02d:%02d] OS watchdog expired for task [%lx] %s\n",
                              time.tm_year + 1900, time.tm_mon + 1, time.tm_mday, time.tm_hour, time.tm_min,
                              time.tm_sec, static_cast<unsigned long>(task_ptr),
                              task_name != nullptr ? task_name : "");
  if (n < 0 || static_cast<std::size_t>(n) >= cap)
  {
    out[0] = '\0';
    return 0;
  }
  return static_cast<std::size_t>(n);
}

// Store and file limits after the append.
bool fits(std::size_t store_bytes, std::size_t file_bytes, std::size_t line_bytes, std::size_t store_max,
          std::size_t file_max)
{
  return store_bytes + line_bytes <= store_max && file_bytes + line_bytes <= file_max;
}

// "Lua_Task" for the Lua task, the ESP-IDF name otherwise.
const char *clu_task_name(const char *idf_name, const char *lua_task)
{
  if (idf_name == nullptr)
  {
    return "";
  }
  if (lua_task != nullptr && std::strncmp(idf_name, lua_task, kNameCap - 1) == 0)
  {
    return "Lua_Task";
  }
  return idf_name;
}

// First table entry with the same name.
std::uint32_t match_pointer(const char *name, const NamedPtr *table, std::size_t count)
{
  if (name == nullptr || name[0] == '\0' || table == nullptr)
  {
    return 0;
  }
  for (std::size_t i = 0; i < count; ++i)
  {
    if (table[i].name != nullptr && table[i].name[0] != '\0' && std::strncmp(table[i].name, name, kNameCap - 1) == 0)
    {
      return table[i].ptr;
    }
  }
  return 0;
}

// Keeps the first piece after the dash piece "\n - " or " - " (byte loop, no library call: runs in the watchdog
// interrupt).
void NameCatcher::piece(const char *msg)
{
  if (done || msg == nullptr)
  {
    return;
  }
  // The SDK sends "\n - " (Z-220); a dash piece without the line feed is taken too.
  const char *dash = msg[0] == '\n' ? msg + 1 : msg;
  if (dash[0] == ' ' && dash[1] == '-' && dash[2] == ' ' && dash[3] == '\0')
  {
    after_dash = true;
    return;
  }
  if (!after_dash)
  {
    return;
  }
  std::size_t i = 0;
  for (; i + 1 < kNameCap && msg[i] != '\0'; ++i)
  {
    name[i] = msg[i];
  }
  name[i] = '\0';
  done = true;
}

} // namespace clu_watchdog_log
