// Fault catalogue type of the fault notifier (notify_catalog.h).

#include "notify_catalog.h"

namespace notify
{

// See notify_catalog.h.
const char *severity_name(Severity severity)
{
  switch (severity)
  {
    case Severity::Critical:
      return "critical";
    case Severity::Error:
      return "error";
    case Severity::Warning:
      return "warning";
    case Severity::Never:
      break;
  }
  return "never";
}

// See notify_catalog.h.
bool parse_severity(std::string_view name, Severity &out)
{
  for (const Severity severity : kSeverities)
  {
    if (name == severity_name(severity))
    {
      out = severity;
      return true;
    }
  }
  return false;
}

// See notify_catalog.h.
const CatalogEntry *find(std::span<const CatalogEntry> catalogue, std::string_view code)
{
  for (const CatalogEntry &entry : catalogue)
  {
    if (code == entry.code)
    {
      return &entry;
    }
  }
  return nullptr;
}

// See notify_catalog.h.
bool is_selectable(std::span<const CatalogEntry> catalogue, std::string_view code)
{
  const CatalogEntry *entry = find(catalogue, code);
  return entry != nullptr && entry->selectable && entry->severity != Severity::Never;
}

} // namespace notify
