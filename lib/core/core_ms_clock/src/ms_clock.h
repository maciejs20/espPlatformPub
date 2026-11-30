#pragma once

// Deadlines and ages on a wrapping 32-bit millisecond clock (Arduino millis(), wraps after 49.7 days). Header only, no
// state: any thread.
//
// Both functions take the signed difference of two clock readings, so they stay right across the wrap as long as the
// two times lie less than 2^31 - 1 ms (24.8 days) apart; beyond that the sign turns and a due deadline reads as not
// yet due (and an age as negative).

#include <cstdint>

namespace ms_clock
{

// Longest distance in ms between two readings that the functions judge right.
inline constexpr std::uint32_t kMaxSpanMs = 0x7FFFFFFFu;

// True when the clock reading `now` has reached the deadline `at` (now == at counts as reached).
constexpr bool reached(std::uint32_t now, std::uint32_t at)
{
  return static_cast<std::int32_t>(now - at) >= 0;
}

// Milliseconds from `since` to `now`, negative when `since` lies after `now` (e.g. written by another task after
// `now` was read).
constexpr std::int32_t elapsed(std::uint32_t now, std::uint32_t since)
{
  return static_cast<std::int32_t>(now - since);
}

} // namespace ms_clock
