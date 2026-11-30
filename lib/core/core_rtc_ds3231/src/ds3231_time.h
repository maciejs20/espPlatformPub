#pragma once

// Time block of the DS3231 board RTC (registers 0x00-0x06) <-> UTC epoch seconds and the start check of its Control
// (0x0E) and Status (0x0F) registers, hardware-free (operator 2026-10-23, Z-791, docs/odstepstwa.md A-110).  Register
// order (Maxim DS3231 datasheet, figure 1 "Timekeeping registers"): seconds, minutes, hours (bit 6 = 12 h mode),
// day 1-7 (the panel counts 1 = Sunday), date, month (bit 7 = century), year 00-99 (= 2000-2099); every field BCD.
//
// Pure functions: any thread.  Invariant: decode() accepts only a time the panel may set as the system time (24 h
// mode, century bit clear, every field BCD and in range, epoch >= rtc_time::kMinValidEpoch).

#include <cstdint>

#include "rtc_time.h"

namespace rtc_time::ds3231
{

// Registers of one time block and the first one (seconds).
constexpr uint8_t kRegCount = 7;
constexpr uint8_t kFirstReg = 0x00;
// Control (EOSC bit 7: 1 = the oscillator stops on the backup cell) and Status (OSF bit 7: the oscillator stopped
// since the flag was last cleared).
constexpr uint8_t kControlReg = 0x0E;
constexpr uint8_t kStatusReg = 0x0F;
constexpr uint8_t kControlEosc = 0x80;
constexpr uint8_t kStatusOsf = 0x80;
// Hours bit 6 (12 h mode) and month bit 7 (century).
constexpr uint8_t kHours12h = 0x40;
constexpr uint8_t kMonthCentury = 0x80;
// Time block written when the start check finds the time untrusted (Z-780 rule, DS3231 layout): 2000-01-01
// 00:00:00, a Saturday (day 7 with 1 = Sunday), 24 h mode.  decode() refuses it (below kMinValidEpoch).
constexpr uint8_t kRefusedBlock[kRegCount] = { 0x00, 0x00, 0x00, 7, 0x01, 0x01, 0x00 };

// Result of check_status(): the byte the panel wants in Control, whether it has to be written and whether the time
// block may be taken as the system time.
struct StatusCheck
{
  uint8_t control;   // Control read at start with EOSC cleared (every other bit kept)
  bool write;        // EOSC was set
  bool time_trusted; // false when OSF or EOSC was set (the time may have stopped) or the hours are in 12 h mode
};

// Decides on Control `control`, Status `status` and the hours register `hours` read at start.
StatusCheck check_status(uint8_t control, uint8_t status, uint8_t hours);

// Converts the time block to UTC epoch seconds; false (epoch unchanged) in 12 h mode, with the century bit, a nibble
// that is not BCD, a field out of range (day 1-7, a date beyond the month) or a result below kMinValidEpoch.
bool decode(const uint8_t (&reg)[kRegCount], int64_t &epoch);

// Writes UTC epoch seconds (clamped to 2000-01-01 .. 2099-12-31 23:59:59) as a time block in 24 h mode, century 0.
void encode(int64_t epoch, uint8_t (&reg)[kRegCount]);

} // namespace rtc_time::ds3231
