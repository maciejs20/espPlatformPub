#pragma once

// Request body decisions of the panel web API (audit 2026-10-28, Z-861): the size check before a body buffer is
// allocated (A2-04), the whole-body receive deadline (A2-05), the end of a stalled body before the request watchdog
// and the mapping of a parse error to its reply kind (A2-11).  Pure functions without state; called from the httpd
// task (src/web/http_util.cpp) and tested natively (test/native/web/test_web_body).

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace web_body
{

// Verdict on a declared Content-Length before anything is received or allocated.
enum class Check : std::uint8_t
{
  Ok,     // receive it into body_alloc_bytes() bytes
  Empty,  // no body: nothing to parse (400)
  TooBig, // at or above the limit (413)
};

// Content-Length `content_len` against the limit `max` (a body must stay below it, room for the terminator).
Check check(std::size_t content_len, std::size_t max);

// Bytes of the buffer for an admitted body of `content_len` bytes: the body and its terminating zero.
std::size_t alloc_bytes(std::size_t content_len);

// Whole-body receive deadline [ms] of a body of `content_len` bytes: `base_ms` plus the time the body takes at
// `min_bytes_per_s` (rounded up; a rate of 0 counts as 1 B/s), saturated at UINT32_MAX.
std::uint32_t deadline_ms(std::size_t content_len, std::uint32_t base_ms, std::uint32_t min_bytes_per_s);

// true when the time since `start_ms` (wrap-safe against `now_ms`) has reached `deadline`.
bool deadline_passed(std::uint32_t start_ms, std::uint32_t now_ms, std::uint32_t deadline);

// Time [ms] without a watchdog feed after `timeouts` receive timeouts since the last feed at `last_feed_ms`: the
// clock (wrap-safe against `now_ms`) or the nominal time of those waits, whichever is longer.  A timed-out wait can
// return up to a tick before its nominal time, and the clock alone would then allow one more wait.  Saturated at
// UINT32_MAX.
std::uint32_t since_feed_ms(std::uint32_t last_feed_ms, std::uint32_t now_ms, std::uint32_t timeouts,
                            std::uint32_t recv_timeout_ms);

// true when another blocking receive must not start: a wait of `recv_timeout_ms` after `since_feed` ms without a feed
// would reach the request watchdog limit `watchdog_ms`.
bool wait_must_not_start(std::uint32_t since_feed, std::uint32_t recv_timeout_ms, std::uint32_t watchdog_ms);

// Reply kind of a parse result.
enum class Parse : std::uint8_t
{
  Ok,
  BadJson,  // not valid JSON, cut short or too deep (400 „niepoprawny JSON”)
  NoMemory, // the document ran out of memory (503, counted, A2-11)
};

// Reply kind of the ArduinoJson result `err`.
Parse parse_result(DeserializationError err);

} // namespace web_body
