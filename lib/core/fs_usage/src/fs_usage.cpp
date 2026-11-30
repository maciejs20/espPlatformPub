// Refresh decision of the cached LittleFS usage figure (fs_usage.h, Z-752).

#include "fs_usage.h"

namespace fs_usage
{
namespace
{
// Milliseconds per second of the age in the reply.
constexpr std::uint32_t kMsPerS = 1000;
} // namespace

// No figure: walk at once; otherwise only for a reader and only once the figure is old enough.  The unsigned
// difference stays right across the 32-bit clock wrap.
bool refresh_due(const CacheState &s, std::uint32_t now_ms, std::uint32_t max_age_ms)
{
  if (!s.have)
  {
    return true;
  }
  return s.requested && now_ms - s.walked_ms >= max_age_ms;
}

// Whole seconds since the walk, 0 without a figure.
std::uint32_t age_s(const CacheState &s, std::uint32_t now_ms)
{
  return s.have ? (now_ms - s.walked_ms) / kMsPerS : 0;
}

} // namespace fs_usage
