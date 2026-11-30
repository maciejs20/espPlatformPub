// Local time of the fault notifications (notify_time.h).

#include "notify_time.h"

#include <algorithm>
#include <limits>

#include "time_zones.h"

namespace notify
{

namespace
{

constexpr int64_t kMinuteMs = 60000;
constexpr int64_t kHourMs = 60 * kMinuteMs;
constexpr int64_t kDayMs = 24 * kHourMs;
constexpr int kMinutesPerDay = 1440;
// POSIX TZ facts (IEEE Std 1003.1, 8.3 TZ): a name has at least 3 characters; an offset or a change time has hours
// 0-24 (offsets) or up to 167 (change times, the extended form of the C library); the DST offset defaults to one
// hour east of standard and a change time to 02:00:00.
constexpr int kMinNameChars = 3;
constexpr int kMaxOffsetHours = 24;
constexpr int kMaxChangeHours = 167;
constexpr int32_t kSecondsPerHour = 3600;
constexpr int32_t kDefaultChangeS = 2 * kSecondsPerHour;

// Floor division for negative times.
int64_t floor_div(int64_t a, int64_t b)
{
  const int64_t q = a / b;
  return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}

// Days since 1970-01-01 of a civil date (proleptic Gregorian, H. Hinnant's days_from_civil).
int64_t days_from_civil(int64_t y, int m, int d)
{
  y -= m <= 2 ? 1 : 0;
  const int64_t era = floor_div(y, 400);
  const int64_t yoe = y - era * 400;
  const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

// Civil date of days since 1970-01-01 (H. Hinnant's civil_from_days).
void civil_from_days(int64_t z, int64_t &y, int &m, int &d)
{
  z += 719468;
  const int64_t era = floor_div(z, 146097);
  const int64_t doe = z - era * 146097;
  const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int64_t mp = (5 * doy + 2) / 153;
  d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  y = yoe + era * 400 + (m <= 2 ? 1 : 0);
}

// Days since 1970-01-01 of the day of change `change` in `year` (M form: week 5 = the last such weekday).
int64_t change_day(int64_t year, const ZoneChange &change)
{
  const int64_t first = days_from_civil(year, change.month, 1);
  const int64_t first_wday = ((first + 4) % 7 + 7) % 7; // 1970-01-01 was a Thursday; 0 = Sunday
  int64_t day = first + (change.wday - first_wday + 7) % 7 + (change.week - 1) * 7;
  const int next_month = change.month == 12 ? 1 : change.month + 1;
  const int64_t month_end = days_from_civil(change.month == 12 ? year + 1 : year, next_month, 1);
  while (day >= month_end)
  {
    day -= 7;
  }
  return day;
}

// UTC epoch ms of change `change` in `year`, its time read in the local time of offset `before_s`.
int64_t change_utc_ms(int64_t year, const ZoneChange &change, int32_t before_s)
{
  return change_day(year, change) * kDayMs + static_cast<int64_t>(change.time_s - before_s) * 1000;
}

// Offset of the local time of `zone` from UTC at an instant, in ms; the year is that of the standard local time.
int64_t offset_ms(int64_t ms, const Zone &zone)
{
  const int64_t std_ms = static_cast<int64_t>(zone.std_offset_s) * 1000;
  if (!zone.has_dst)
  {
    return std_ms;
  }
  int64_t year = 0;
  int month = 0;
  int day = 0;
  civil_from_days(floor_div(ms + std_ms, kDayMs), year, month, day);
  const int64_t start = change_utc_ms(year, zone.start, zone.std_offset_s);
  const int64_t end = change_utc_ms(year, zone.end, zone.dst_offset_s);
  // Northern rules start before they end in the year; southern ones (start in spring of the south) the other way.
  const bool dst = start < end ? ms >= start && ms < end : ms >= start || ms < end;
  return dst ? static_cast<int64_t>(zone.dst_offset_s) * 1000 : std_ms;
}

// Reads an unsigned decimal number of 1 to `max_digits` digits at `p`; false without a digit.
bool read_number(const char *&p, int max_digits, int &out)
{
  int value = 0;
  int digits = 0;
  while (*p >= '0' && *p <= '9' && digits < max_digits)
  {
    value = value * 10 + (*p - '0');
    ++p;
    ++digits;
  }
  out = value;
  return digits > 0;
}

// Reads `[+-]hh[:mm[:ss]]` at `p` as seconds (positive for `+` or no sign); hours at most `max_hours`.
bool read_hms(const char *&p, int max_hours, int32_t &out)
{
  int sign = 1;
  if (*p == '+' || *p == '-')
  {
    sign = *p == '-' ? -1 : 1;
    ++p;
  }
  int hours = 0;
  int minutes = 0;
  int seconds = 0;
  if (!read_number(p, 3, hours) || hours > max_hours)
  {
    return false;
  }
  if (*p == ':' && (++p, !read_number(p, 2, minutes) || minutes > 59))
  {
    return false;
  }
  if (*p == ':' && (++p, !read_number(p, 2, seconds) || seconds > 59))
  {
    return false;
  }
  out = sign * (hours * kSecondsPerHour + minutes * 60 + seconds);
  return true;
}

// Skips a zone name at `p`: at least 3 letters, or any characters but `>` inside `<>`.
bool skip_name(const char *&p)
{
  const char *begin = p;
  if (*p == '<')
  {
    ++p;
    begin = p;
    while (*p != '\0' && *p != '>')
    {
      ++p;
    }
    if (*p != '>' || p - begin < kMinNameChars)
    {
      return false;
    }
    ++p;
    return true;
  }
  while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z'))
  {
    ++p;
  }
  return p - begin >= kMinNameChars;
}

// Reads `,Mm.w.d[/time]` at `p`.
bool read_change(const char *&p, ZoneChange &out)
{
  int month = 0;
  int week = 0;
  int wday = 0;
  if (*p++ != ',' || *p++ != 'M' || !read_number(p, 2, month) || month < 1 || month > 12 || *p++ != '.' ||
      !read_number(p, 1, week) || week < 1 || week > 5 || *p++ != '.' || !read_number(p, 1, wday) || wday > 6)
  {
    return false;
  }
  int32_t time_s = kDefaultChangeS;
  if (*p == '/' && (++p, !read_hms(p, kMaxChangeHours, time_s)))
  {
    return false;
  }
  out = { static_cast<uint8_t>(month), static_cast<uint8_t>(week), static_cast<uint8_t>(wday), time_s };
  return true;
}

// Reads the DST part after the standard offset: name, optional offset, both changes.
bool read_dst(const char *&p, Zone &zone)
{
  if (!skip_name(p))
  {
    return false;
  }
  zone.has_dst = true;
  zone.dst_offset_s = zone.std_offset_s + kSecondsPerHour;
  if (*p != ',' && *p != '\0')
  {
    int32_t west_s = 0;
    if (!read_hms(p, kMaxOffsetHours, west_s))
    {
      return false;
    }
    zone.dst_offset_s = -west_s;
  }
  return read_change(p, zone.start) && read_change(p, zone.end);
}

// Writes `value` as exactly `width` decimal digits (the low ones), zero-padded.
void put_digits(char *out, int value, int width)
{
  for (int i = width - 1; i >= 0; --i)
  {
    out[i] = static_cast<char>('0' + value % 10);
    value /= 10;
  }
}

} // namespace

// See notify_time.h.
bool parse_zone(const char *rule, Zone &out)
{
  if (rule == nullptr)
  {
    return false;
  }
  const char *p = rule;
  Zone zone;
  int32_t west_s = 0;
  if (!skip_name(p) || !read_hms(p, kMaxOffsetHours, west_s))
  {
    return false;
  }
  zone.std_offset_s = -west_s;
  if (*p != '\0' && !read_dst(p, zone))
  {
    return false;
  }
  if (*p != '\0')
  {
    return false;
  }
  out = zone;
  return true;
}

// See notify_time.h.
Zone default_zone()
{
  Zone zone;
  parse_zone(time_zones::rule(time_zones::kDefault), zone);
  return zone;
}

// See notify_time.h.
LocalParts local_parts(int64_t ms, const Zone &zone)
{
  const int64_t local = ms + offset_ms(ms, zone);
  const int64_t days = floor_div(local, kDayMs);
  const int minutes = static_cast<int>((local - days * kDayMs) / kMinuteMs);
  int64_t year = 0;
  int month = 0;
  int day = 0;
  civil_from_days(days, year, month, day);
  LocalParts parts;
  parts.minutes = minutes;
  put_digits(parts.date, static_cast<int>(year), 4);
  parts.date[4] = '-';
  put_digits(parts.date + 5, month, 2);
  parts.date[7] = '-';
  put_digits(parts.date + 8, day, 2);
  parts.date[10] = '\0';
  put_digits(parts.hhmm, minutes / 60, 2);
  parts.hhmm[2] = ':';
  put_digits(parts.hhmm + 3, minutes % 60, 2);
  parts.hhmm[5] = '\0';
  return parts;
}

// See notify_time.h.
bool in_window(const Window &window, int minutes)
{
  return window.start < window.end ? minutes >= window.start && minutes < window.end
                                   : minutes >= window.start || minutes < window.end;
}

// See notify_time.h.
int64_t next_window_start(const Window &window, int64_t now_ms, const Zone &zone)
{
  const LocalParts now = local_parts(now_ms, zone);
  if (in_window(window, now.minutes))
  {
    return now_ms;
  }
  const int64_t minute_start = now_ms - now_ms % kMinuteMs;
  const int ahead = (window.start - now.minutes + kMinutesPerDay) % kMinutesPerDay;
  const int64_t candidate = minute_start + ahead * kMinuteMs;
  // A DST change between now and the start moves the local clock by an hour: correct by the difference.
  int shift = window.start - local_parts(candidate, zone).minutes;
  if (shift > kMinutesPerDay / 2)
  {
    shift -= kMinutesPerDay;
  }
  if (shift < -kMinutesPerDay / 2)
  {
    shift += kMinutesPerDay;
  }
  const int64_t corrected = candidate + shift * kMinuteMs;
  return corrected > now_ms && in_window(window, local_parts(corrected, zone).minutes) ? corrected : candidate;
}

// See notify_time.h.
IsoTime utc_iso(int64_t ms)
{
  IsoTime out;
  int64_t year = 0;
  int month = 0;
  int day = 0;
  const int64_t days = floor_div(ms, kDayMs);
  civil_from_days(days, year, month, day);
  const int64_t of_day = ms - days * kDayMs;
  char *p = out.text;
  put_digits(p, static_cast<int>(year), 4);
  p[4] = '-';
  put_digits(p + 5, month, 2);
  p[7] = '-';
  put_digits(p + 8, day, 2);
  p[10] = 'T';
  put_digits(p + 11, static_cast<int>(of_day / kHourMs), 2);
  p[13] = ':';
  put_digits(p + 14, static_cast<int>(of_day % kHourMs / kMinuteMs), 2);
  p[16] = ':';
  put_digits(p + 17, static_cast<int>(of_day % kMinuteMs / 1000), 2);
  p[19] = '.';
  put_digits(p + 20, static_cast<int>(of_day % 1000), 3);
  p[23] = 'Z';
  p[24] = '\0';
  return out;
}

// See notify_time.h.
bool in_any(std::span<const Window> windows, int minutes)
{
  return std::any_of(windows.begin(), windows.end(),
                     [minutes](const Window &window) { return in_window(window, minutes); });
}

// See notify_time.h.
std::optional<int64_t> next_any_start(std::span<const Window> windows, int64_t now_ms, const Zone &zone)
{
  std::optional<int64_t> earliest;
  for (const Window &window : windows)
  {
    const int64_t start = next_window_start(window, now_ms, zone);
    earliest = earliest.has_value() ? std::min(*earliest, start) : start;
  }
  return earliest;
}

} // namespace notify
