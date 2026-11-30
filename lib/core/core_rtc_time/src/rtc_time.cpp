// Shared part of the board RTC codecs (rtc_time.h): BCD bytes and the civil-date arithmetic of the proleptic
// Gregorian calendar (days since 1970-01-01) used by the PCF85063 and DS3231 codecs.

#include "rtc_time.h"

namespace rtc_time
{

namespace
{

constexpr int64_t kSecondsPerDay = 86400;
constexpr int kFirstYear = 2000;
constexpr int kLastYear = 2099;

// True for a Gregorian leap year.
bool leap(int y)
{
  return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

// Days of month `m` (1..12) in year `y`.
int month_days(int y, int m)
{
  constexpr int kDays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  return m == 2 && leap(y) ? 29 : kDays[m - 1];
}

// Days since 1970-01-01 of a civil date (H. Hinnant's days_from_civil).
int64_t days_from_civil(int y, int m, int d)
{
  y -= m <= 2 ? 1 : 0;
  const int era = y / 400; // y >= 1999 here: no negative era
  const int yoe = y - era * 400;
  const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + doe - 719468;
}

// Civil date of days since 1970-01-01 (H. Hinnant's civil_from_days), for days >= 0.
void civil_from_days(int64_t z, int &y, int &m, int &d)
{
  z += 719468;
  const int64_t era = z / 146097;
  const int doe = static_cast<int>(z - era * 146097);
  const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = static_cast<int>(yoe + era * 400) + (m <= 2 ? 1 : 0);
}

} // namespace

// See rtc_time.h.
int bcd_value(uint8_t b, uint8_t mask)
{
  const uint8_t v = static_cast<uint8_t>(b & mask);
  const int hi = v >> 4;
  const int lo = v & 0x0F;
  return hi > 9 || lo > 9 ? -1 : hi * 10 + lo;
}

// See rtc_time.h.
uint8_t bcd_byte(int v)
{
  return static_cast<uint8_t>(((v / 10) << 4) | (v % 10));
}

// See rtc_time.h.
bool fields_to_epoch(const Fields &f, int64_t &epoch)
{
  const bool time_ok = f.second >= 0 && f.second <= 59 && f.minute >= 0 && f.minute <= 59 && f.hour >= 0 &&
                       f.hour <= 23;
  const bool year_ok = f.year >= kFirstYear && f.year <= kLastYear;
  if (!time_ok || !year_ok || f.month < 1 || f.month > 12 || f.day < 1 || f.day > month_days(f.year, f.month))
  {
    return false;
  }
  const int64_t t =
      days_from_civil(f.year, f.month, f.day) * kSecondsPerDay + f.hour * 3600 + f.minute * 60 + f.second;
  if (t < kMinValidEpoch)
  {
    return false;
  }
  epoch = t;
  return true;
}

// See rtc_time.h.
Fields epoch_to_fields(int64_t epoch)
{
  const int64_t lo = days_from_civil(kFirstYear, 1, 1) * kSecondsPerDay;
  const int64_t hi = days_from_civil(kLastYear + 1, 1, 1) * kSecondsPerDay - 1;
  const int64_t t = epoch < lo ? lo : (epoch > hi ? hi : epoch);
  const int64_t days = t / kSecondsPerDay;
  const int secs = static_cast<int>(t % kSecondsPerDay);
  Fields f{};
  civil_from_days(days, f.year, f.month, f.day);
  f.hour = secs / 3600;
  f.minute = secs / 60 % 60;
  f.second = secs % 60;
  f.weekday = static_cast<int>((days + 4) % 7); // 1970-01-01 was a Thursday (4)
  return f;
}

} // namespace rtc_time
