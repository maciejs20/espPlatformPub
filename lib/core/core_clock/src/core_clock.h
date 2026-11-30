#pragma once

// Clock facts and decisions shared by every board (Z-781, Z-782, Z-783, Z-784): the bound below which the system
// time counts as never set, the last source that set the clock (`/api/status` time.source) with its API and Polish
// names, and the decisions of the board RTC (feature `rtc`, docs/odstepstwa.md A-110): whether a time may be written,
// when a write result is logged and the order of the start restore.  Hardware-free: the RTC chip and the system clock
// are reached through the function pointers of RestoreIo, injected by src/bsp.
//
// Pure functions and constants: any thread.  Built on every board (core_rtc_time, the register conversion, only on
// boards with `rtc`).

#include <cstdint>

namespace core_clock
{

// Lowest Unix time taken as a set clock (2023-11-14 22:13:20 UTC): the one bound of net, the CLU (Lua) task, the
// supervisor breadcrumbs and the board RTC.
constexpr int64_t kMinValidEpoch = 1700000000;

// Last source that set the system clock: none yet, the board RTC at start, an SNTP sync, the CLU SetDateTime method,
// a valid clock kept across a software restart (ESP-IDF keeps the system time over esp_restart(); the setter before
// the restart is not known).
enum class TimeSource : uint8_t
{
  None,
  Rtc,
  Ntp,
  Set,
  Kept,
};

// API name of `s` ("none", "rtc", "ntp", "set", "kept"); "none" for a value outside the enum.
const char *time_source_name(TimeSource s);

// Polish name of `s` for the self-test ("brak", "zegar RTC", "NTP", "SetDateTime", "zachowany po restarcie"); "brak"
// for a value outside the enum.
const char *time_source_label(TimeSource s);

// Time source at net start: Rtc when the board RTC set the clock at boot, Kept when the system time `now` is already
// valid without it (a software restart kept it), None otherwise.
TimeSource start_source(bool rtc_restored, int64_t now);

// True when the system time `now` may be written to the board RTC (at or above kMinValidEpoch).
bool storable(int64_t now);

// Wall-clock seconds an API reply reports for the system time `now`: `now` when the clock is set (at or above
// kMinValidEpoch, below 2^32), 0 otherwise ("not synchronised").
uint32_t api_epoch(int64_t now);

// Clock pair of the log reply (GET /api/logs `epoch`, `uptime_ms`, since espPlatform 0.12.0).
struct LogClock
{
  uint32_t epoch;     // api_epoch() of the system time, 0 = the clock is not set
  uint32_t uptime_ms; // millis() when second `epoch` began; the reply's own millis() while `epoch` is 0
};

// Pairs the system time `sec` + `usec` (gettimeofday(), usec 0-999999) with the log time base `now_ms` (millis(),
// wrapping): with a set clock `uptime_ms` is now_ms less the part of the current second already gone, so an entry
// stamped `t` (millis()) happened at epoch * 1000 + (t - uptime_ms) ms Unix time, exact to the millisecond.
LogClock log_clock(int64_t sec, int32_t usec, uint32_t now_ms);

// What the net task does with a "sync now" request (POST /api/time/sync, net::request_time_sync()).
enum class SyncStep : uint8_t
{
  Start,   // SNTP was never started (no uplink since boot): start it with the settings now
  Restart, // SNTP runs: restart it, which sends a new request at once
};

// Step of a "sync now" request: Restart when SNTP was started (`sntp_started`), else Start.
SyncStep sync_step(bool sntp_started);

// Result of one write of the system time to the board RTC.
enum class StoreResult : uint8_t
{
  None,       // no store yet since boot (the start value of the caller, so the first result is logged)
  Written,
  Failed,     // the chip did not take the write (bus result in the log)
  BelowBound, // the system time is below kMinValidEpoch, nothing written (Z-782)
};

// True when a store with result `now` is logged: only when it differs from the previous result `last`, so a repeated
// failure or skip is logged once; the caller starts with None, so the first result of any kind is logged too.
bool store_log_needed(StoreResult last, StoreResult now);

// Outcome of the start restore of the system time from the board RTC.
enum class RestoreOutcome : uint8_t
{
  Restored,       // the system time was set from the chip
  BusDown,        // the board I2C bus did not come up; nothing read
  Control1Failed, // the control register start check (Control_1, Control_2, Offset) failed on the bus
  Untrusted,      // the counter was stopped, in external clock test mode or in 12 h mode (Z-779, Z-780)
  ReadFailed,     // the time block read failed on the bus
  Invalid,        // the chip holds no valid time (oscillator stopped, a field out of range, below the bound)
  SetFailed,      // the system clock refused the time
};

// Board access of the start restore.  Every pointer must be set; the bus results are uint8_t, 0 = success.
struct RestoreIo
{
  bool bus_up;                                  // the board I2C bus is up
  uint8_t (*control1)(bool &trusted);           // Control_1 start check; trusted = the time block may be used
  uint8_t (*read)(int64_t &epoch, bool &valid); // time block read; valid = the chip holds a usable time
  bool (*set_time)(int64_t epoch);              // sets the system clock; true on success
};

// Result of restore().
struct RestoreResult
{
  RestoreOutcome outcome;
  uint8_t bus;   // bus result of the failed transfer (Control1Failed, ReadFailed), 0 otherwise
  int64_t epoch; // time read from the chip (Restored, SetFailed), 0 otherwise
};

// Board RTC state shown by the panel (operator 2026-10-23, F4): `chip_ok` = the chip answered at the last access (a
// hardware fault when false), `time_valid` = it holds a valid time (a warning only when false: first boot, no backup
// cell, untrusted or refused time; cleared by the next SNTP or SetDateTime write).
struct RtcState
{
  bool chip_ok;
  bool time_valid;
};

// State after the start restore outcome `o`: a bus failure (BusDown, Control1Failed, ReadFailed) is a chip fault;
// Untrusted and Invalid are a working chip without a valid time; Restored and SetFailed (the chip held a valid time
// the system clock refused) are both true.
RtcState state_after_restore(RestoreOutcome o);

// State after a store with result `r` from state `prev`: Written sets both, Failed clears `chip_ok` and keeps
// `time_valid`, None and BelowBound (nothing written) keep `prev`.
RtcState state_after_store(RtcState prev, StoreResult r);

// Runs the start restore in order: bus up, Control_1 check, trusted, time block read, valid, set the system clock;
// stops at the first step that fails and calls none of the later ones.
RestoreResult restore(const RestoreIo &io);

} // namespace core_clock
