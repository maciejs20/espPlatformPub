#pragma once

// Channel choice of the configuration AP (since 0.29.0, op. 2026-11-20): before the AP starts, a short scan of every
// channel scores the candidates 1, 6 and 11 by the networks heard on and next to them, and the AP starts on the
// quietest.  Pure logic without hardware; src/net/link/wifi_ap.cpp runs the scan, feeds the records and logs the lines
// (contract section 25).
//
// Threads: every function is pure or works on its own object; Survey has one owner, the net task (not thread-safe).

#include <cstddef>
#include <cstdint>

namespace ap_channel
{

// Candidate channels: the three non-overlapping 2.4 GHz channels; 12 and 13 unused (no regulatory region setting,
// phones of some regions do not use them).
constexpr uint8_t kCandidates[3] = {1, 6, 11};
constexpr size_t kCandidateCount = sizeof kCandidates / sizeof kCandidates[0];
// Highest 2.4 GHz channel number (Japan 14); records above it are ignored.
constexpr uint8_t kMaxChannel = 14;
// Weight cap in dB above the -100 dBm floor: one AP next to the device counts like ~2 at -70 dBm.
constexpr uint32_t kWeightMax = 70;
// Channels are 5 MHz apart; a 20/22 MHz channel overlaps neighbours up to 4 steps away (DSSS mask skirt, IEEE
// 802.11-2020, DSSS transmit spectrum mask).
constexpr uint8_t kOverlapSpan = 4;
// Channels a full scan visits at most (1..14).
constexpr uint32_t kScanChannelsMax = 14;
// Margin of the survey deadline over the scan time (driver start and the done event).
constexpr uint32_t kSurveyMarginMs = 1000;

// One scan record: primary channel, secondary channel position (-1 below, 0 none, +1 above) and RSSI in dBm.
struct Seen
{
  uint8_t primary;
  int8_t second;
  int8_t rssi;
};

// Scores of kCandidates (same order) and the number of accepted records.
struct Survey
{
  uint32_t score[kCandidateCount] = {};
  uint16_t networks = 0;
};

// Why a survey gave no choice; the AP then starts on the product's default channel.
enum class Fail : uint8_t
{
  RadioBusy,
  StartRefused,
  DriverFailed,
  Timeout,
  Aborted,
};

// Returns the weight of a network heard at `rssi` dBm: clamp(rssi + 100, 1, kWeightMax).
uint32_t weight(int rssi);
// Adds record `seen` to `s` (its primary and, for HT40, its secondary channel); a record with primary 0 or above
// kMaxChannel is ignored and not counted.
void add(Survey &s, const Seen &seen);
// Returns the candidate with the lowest score; ties go to `previous`, then `fallback`, then the lower channel.
uint8_t pick(const Survey &s, uint8_t previous, uint8_t fallback);
// Returns the deadline of a survey whose scan dwells at most `ms_per_channel` per channel.
constexpr uint32_t survey_deadline_ms(uint32_t ms_per_channel)
{
  return kScanChannelsMax * ms_per_channel + kSurveyMarginMs;
}
// Returns the log text of `f` (static string).
const char *fail_text(Fail f);
// Writes "AP channel <ch> chosen (score 1:<a> 6:<b> 11:<c>, <n> networks seen)" into `out` (truncated, always
// terminated when cap > 0); returns the length written (without NUL).
size_t format_chosen(const Survey &s, uint8_t ch, char *out, size_t cap);
// Writes "AP channel <ch> (default): scan failed: <reason>" into `out` (truncated, always terminated when cap > 0);
// returns the length written (without NUL).
size_t format_failed(uint8_t ch, Fail f, char *out, size_t cap);

} // namespace ap_channel
