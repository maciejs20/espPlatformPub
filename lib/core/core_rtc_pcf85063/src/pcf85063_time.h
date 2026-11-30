#pragma once

// Time block of the PCF85063 board RTC (registers 0x04-0x0A) <-> UTC epoch seconds and the start check of Control_1
// (0x00, Z-779), hardware-free (Z-776, docs/odstepstwa.md A-110).  Register order: seconds (bit 7 = OS, oscillator
// stopped), minutes, hours (24 h mode), days, weekday (0 = Sunday), months, years 00-99 (= 2000-2099); every field BCD.
// Linked only on a board whose RtcChip is Pcf85063 (scripts/build/features.py entry rtc_pcf85063).
//
// Pure functions: any thread.  Invariant: decode() accepts only a time the panel may set as the system time (OS
// clear, every field BCD and in range, epoch >= kMinValidEpoch of rtc_time.h).

#include <cstdint>

#include "rtc_time.h"

namespace rtc_time
{

// Registers of one time block.
constexpr uint8_t kRegCount = 7;
// First time register of the PCF85063 (seconds).
constexpr uint8_t kFirstReg = 0x04;
// Time block written when the start check finds the time untrusted (Z-780): 2000-01-01 00:00:00, a Saturday, OS
// clear.  decode() refuses it (below kMinValidEpoch), so a stale or 12 h time left behind a Control_1 fix never
// becomes the system time on a later boot; the next SNTP sync or SetDateTime writes a real time.
constexpr uint8_t kRefusedBlock[kRegCount] = { 0x00, 0x00, 0x00, 0x01, 6, 0x01, 0x00 };

// Control_1 register of the PCF85063 (Z-779).
constexpr uint8_t kControl1Reg = 0x00;
// Control_1 bits: EXT_TEST (test mode), STOP (time counter halted), 12_24 (1 = 12 h mode), CAP_SEL (1 = 12.5 pF).
constexpr uint8_t kCtrl1ExtTest = 0x80;
constexpr uint8_t kCtrl1Stop = 0x20;
constexpr uint8_t kCtrl1Mode12h = 0x02;
constexpr uint8_t kCtrl1CapSel = 0x01;

// Result of check_control1(): the byte the panel wants in Control_1, whether it has to be written and whether the
// time block may be taken as the system time.
struct Control1Check
{
  uint8_t value;     // wanted Control_1: EXT_TEST, STOP, 12_24 clear, CAP_SEL per crystal, every other bit 0
  bool write;        // the chip holds EXT_TEST, STOP or 12 h mode, or a CAP_SEL other than the crystal's
  bool time_trusted; // false when EXT_TEST or STOP was set (the counter was not clocked from the crystal) or 12 h
                    // mode was on (decode() assumes 24 h)
};

// Decides on the Control_1 byte `ctrl1` read at start; `cap_12p5pf` is the crystal load of the board (true: 12.5 pF,
// false: 7 pF).
Control1Check check_control1(uint8_t ctrl1, bool cap_12p5pf);

// Writes of the RUN byte (STOP clear) after a time set (Z-866, A1-08): the first and one immediate retry, so a single
// busy or NACKed transfer does not leave the counter stopped until the next sync.
constexpr uint8_t kRunWriteAttempts = 2;

// True when the RUN write is tried again: the last attempt failed (`last_ok` false) and only `attempts_done` (counted
// from 1) of kRunWriteAttempts were made.
bool run_write_retry(uint8_t attempts_done, bool last_ok);

// Converts the time block to UTC epoch seconds; false (epoch unchanged) when OS is set, a nibble is not BCD, a field
// is out of range (day beyond the month, February 29 outside a leap year) or the result is below kMinValidEpoch.
bool decode(const uint8_t (&reg)[kRegCount], int64_t &epoch);

// Writes UTC epoch seconds (2000-01-01 .. 2099-12-31 23:59:59; outside it the year is clamped to that range) as a
// time block with OS clear.
void encode(int64_t epoch, uint8_t (&reg)[kRegCount]);

} // namespace rtc_time
