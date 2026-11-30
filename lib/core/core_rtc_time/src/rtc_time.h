#pragma once

// Shared part of the board RTC codecs (PCF85063: core_rtc_pcf85063, DS3231: core_rtc_ds3231), hardware-free (Z-776,
// docs/odstepstwa.md A-110): the civil time fields of a chip time block, BCD bytes and the conversion of the fields to
// and from UTC epoch seconds (proleptic Gregorian calendar, years 2000-2099).  Each chip codec is its own library, so
// a board links only the codec of its RtcChip (scripts/build/features.py, op. 2026-10-23).
//
// Pure functions: any thread.  Invariant: fields_to_epoch() accepts only a time the panel may set as the system time
// (every field in range, epoch >= kMinValidEpoch, the one clock bound core_clock::kMinValidEpoch).

#include <cstdint>

#include "core_clock.h"

namespace rtc_time
{

// Lowest epoch taken as a set clock (2023-11-14 22:13:20 UTC): the panel clock bound (Z-784).
constexpr int64_t kMinValidEpoch = core_clock::kMinValidEpoch;

// Civil time fields of a board RTC (UTC, 24 h): year 2000-2099, month 1-12, day 1-31, hour 0-23, minute and second
// 0-59, weekday 0-6 (0 = Sunday).  Shared by the PCF85063 and DS3231 codecs (ds3231_time.h).
struct Fields
{
  int year, month, day, hour, minute, second, weekday;
};

// Value of BCD byte `b` masked by `mask`, or -1 when a nibble is above 9.
int bcd_value(uint8_t b, uint8_t mask);
// BCD byte of 0..99.
uint8_t bcd_byte(int v);

// UTC epoch of `f` (weekday not read); false (epoch unchanged) when a field is out of range (-1 from bcd_value()
// included, a day beyond the month, February 29 outside a leap year, a year outside 2000-2099) or the result is below
// kMinValidEpoch.
bool fields_to_epoch(const Fields &f, int64_t &epoch);
// Fields of UTC `epoch`, clamped to 2000-01-01 00:00:00 .. 2099-12-31 23:59:59.
Fields epoch_to_fields(int64_t epoch);

} // namespace rtc_time
