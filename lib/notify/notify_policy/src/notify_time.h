#pragma once

// Local time of the fault notifications (sms-alerts.md §Policy: the zone configured for the device): a POSIX zone
// rule of the time_zones list (`std offset [dst [offset] ,Mm.w.d[/time],Mm.w.d[/time]]`) parsed once into a Zone and
// evaluated here without the C library's TZ state. Allowed-hours windows as minutes of the day. Pure: any task.

#include <cstdint>
#include <optional>
#include <span>

namespace notify
{

// One DST change of a POSIX rule `Mm.w.d/time`: day `wday` (0 = Sunday) of week `week` (5 = last) of `month`, at
// `time_s` seconds of local time in force before the change.
struct ZoneChange
{
  uint8_t month = 1;
  uint8_t week = 1;
  uint8_t wday = 0;
  int32_t time_s = 7200;
};

// A parsed POSIX zone: offsets east of UTC in seconds (the sign opposite to the rule's), DST only when `has_dst`.
struct Zone
{
  int32_t std_offset_s = 0;
  int32_t dst_offset_s = 0;
  bool has_dst = false;
  ZoneChange start;
  ZoneChange end;
};

// Parses a POSIX TZ rule (names alphabetic or in <>, offsets [+-]hh[:mm[:ss]], changes only in the M form, DST offset
// one hour east of standard when left out); false for a malformed or unsupported rule, `out` then unchanged.
bool parse_zone(const char *rule, Zone &out);
// The zone of the default rule of the time_zones list (time_zones::kDefault).
Zone default_zone();

// Local date and time of an instant.
struct LocalParts
{
  char date[11] = ""; // YYYY-MM-DD
  int minutes = 0;    // minutes of the day, 0-1439
  char hhmm[6] = "";  // HH:MM
};

// One allowed-hours window in minutes of the day; `end` 1440 = midnight; start later than end crosses midnight.
struct Window
{
  uint16_t start = 0;
  uint16_t end = 0;
};

// ISO 8601 UTC text of epoch milliseconds, `YYYY-MM-DDTHH:MM:SS.mmmZ`
// (the JavaScript toISOString form) for years 0-9999; the `since` and `ts` of a notification.
struct IsoTime
{
  char text[25] = "";
};
IsoTime utc_iso(int64_t ms);
// Local date and time of epoch milliseconds in `zone` (seconds dropped).
LocalParts local_parts(int64_t ms, const Zone &zone);
// Whether a minute of the day lies in the window.
bool in_window(const Window &window, int minutes);
// Next instant at which the window opens, `now_ms` when it is open: for the queue shown on the page; a start
// missing on the spring DST day is estimated one hour late. Local time of `zone`.
int64_t next_window_start(const Window &window, int64_t now_ms, const Zone &zone);

// Whether a minute of the day lies in any of the windows; false for no window.
bool in_any(std::span<const Window> windows, int minutes);
// Earliest next_window_start of the windows; none for no window (no allowed hours).
std::optional<int64_t> next_any_start(std::span<const Window> windows, int64_t now_ms, const Zone &zone);

} // namespace notify
