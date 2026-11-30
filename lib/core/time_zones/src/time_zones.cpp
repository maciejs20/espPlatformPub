// Time zones of the panel: the list of the CLU TimeZone feature (D-23) with POSIX rules (see time_zones.h). Constant
// data, any thread, tested natively.

#include "time_zones.h"

#include <cstring>

namespace time_zones
{

namespace
{

struct Zone
{
  const char *name;
  const char *rule;
};

// Nazwy jak w OM; reguły bez nazw w <>, bo nie każda wersja newlib je obsługuje.
constexpr Zone kZones[kCount] = {
    {"Europe/Warsaw", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/London", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Europe/Moscow", "MSK-3"},
    {"Europe/Istanbul", "TRT-3"},
    {"Europe/Athens", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Asia/Dubai", "GST-4"},
    {"Asia/Jakarta", "WIB-7"},
    {"Asia/HongKong", "HKT-8"},
    {"Australia/Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Australia/Perth", "AWST-8"},
    {"Australia/Brisbane", "AEST-10"},
    {"NewZeland/Auckland", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"USA/Hawaii", "HST10"},
    {"USA/Alaska", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"USA/CentralTime", "CST6CDT,M3.2.0,M11.1.0"},
    {"USA/EasternTime", "EST5EDT,M3.2.0,M11.1.0"},
    {"USA/AtlanticTime", "AST4ADT,M3.2.0,M11.1.0"},
    {"America/Brazil", "BRT3"},
    {"America/Colombia", "COT5"},
    {"America/Argentina", "ART3"},
    {"America/CentralAmerica", "CST6"},
    {"Pacific Time", "PST8PDT,M3.2.0,M11.1.0"},
    {"UTC", "UTC0"},
    {"Asia/Kolkata", "IST-5:30"},
    {"Asia/Tehran", "IRST-3:30"},
    {"Asia/Riyadh", "AST-3"},
    {"Africa/Lagos", "WAT-1"},
    {"Africa/Johannesburg", "SAST-2"},
};

} // namespace

// Name of zone `index`; null past the list.
const char *name(std::uint32_t index)
{
  return index < kCount ? kZones[index].name : nullptr;
}

// POSIX TZ rule of zone `index`; null past the list.
const char *rule(std::uint32_t index)
{
  return index < kCount ? kZones[index].rule : nullptr;
}

// True when `index` is a zone of the list.
bool valid(std::int64_t index)
{
  return index >= 0 && index < static_cast<std::int64_t>(kCount);
}

// Index of the zone with exactly `posix_rule`; the default zone for null or an unknown rule.
std::uint32_t from_rule(const char *posix_rule)
{
  if (posix_rule == nullptr)
  {
    return kDefault;
  }
  for (std::uint32_t i = 0; i < kCount; ++i)
  {
    if (std::strcmp(kZones[i].rule, posix_rule) == 0)
    {
      return i;
    }
  }
  return kDefault;
}

} // namespace time_zones
