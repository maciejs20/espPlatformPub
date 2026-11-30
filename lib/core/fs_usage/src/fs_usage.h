#pragma once

// Refresh decision of the cached LittleFS usage figure (Z-752).  Walking the file system for its used bytes reads
// every metadata block from flash (about 60 ms on the KC868-A8, 0.5.9), so the web reply that shows the figure no
// longer walks it: it reads a cache, and the app loop walks again only when this decision says so.  The figure is
// walked when there is none yet, or when a reader asked for it since the last walk and the last walk is at least
// the maximum age old; nobody asking means no walk at all.
// Pure logic, no hardware; the caller keeps the state (core_fs, one writer task) and passes the clock.

#include <cstdint>

namespace fs_usage
{

// What the refresher knows about the cache.
struct CacheState
{
  bool have = false;           // a walk has filled the figure
  bool requested = false;      // a reader asked for the figure since the last walk
  std::uint32_t walked_ms = 0; // clock of the last walk (valid only with `have`)
};

// True when the figure must be walked now at clock `now_ms`: no figure yet, or asked for and `now_ms - walked_ms`
// (wrap-safe, unsigned) at least `max_age_ms`.
bool refresh_due(const CacheState &s, std::uint32_t now_ms, std::uint32_t max_age_ms);

// Age of the figure in whole seconds at clock `now_ms` (0 without a figure), for the reply.
std::uint32_t age_s(const CacheState &s, std::uint32_t now_ms);

} // namespace fs_usage
