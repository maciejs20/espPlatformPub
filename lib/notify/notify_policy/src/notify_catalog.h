#pragma once

// Fault catalogue type of the fault notifier (sms-alerts.md §Faults and severities): the severities and the one entry
// type a product's catalogue constant uses (code, default severity, short text, source kind, selectable). The product
// owns the catalogue array and hands it to the policy through its Config. Pure: any task.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace notify
{

// Notification severity; the value is the rank (0 = highest). `Never` marks codes that are never sent (info events).
enum class Severity : uint8_t
{
  Critical,
  Error,
  Warning,
  Never,
};

// The three severities that are sent, in descending order (sms-alerts.md: exactly three).
inline constexpr std::array<Severity, 3> kSeverities = { Severity::Critical, Severity::Error, Severity::Warning };

// Rank of a severity, the index into per-severity arrays for the three sent ones.
constexpr std::size_t rank(Severity severity)
{
  return static_cast<std::size_t>(severity);
}

// One catalogue entry.
struct CatalogEntry
{
  const char *code;   // stable code of the fault type
  Severity severity;  // default severity
  const char *text;   // short text of the message, at most 40 characters; folded to ASCII when composed
  const char *source; // kind of the source (a product word, e.g. "sensor")
  bool selectable;    // the admin may choose the code in the fault selection
  bool default_enabled; // default selection: false = switched off until the admin enables the code
};

// Name of a severity in JSON: critical, error, warning, never.
const char *severity_name(Severity severity);
// One of the three sent severities by name; false, `out` unchanged, for anything else (also "never").
bool parse_severity(std::string_view name, Severity &out);
// The entry of a code, nullptr when the code is not in the catalogue.
const CatalogEntry *find(std::span<const CatalogEntry> catalogue, std::string_view code);
// Whether the admin can choose the code: in the catalogue, selectable and not Never.
bool is_selectable(std::span<const CatalogEntry> catalogue, std::string_view code);

} // namespace notify
