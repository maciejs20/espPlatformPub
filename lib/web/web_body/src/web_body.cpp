// Request body decisions of the panel web API (Z-861); see web_body.h.

#include "web_body.h"

namespace web_body
{

// Size check of a declared body.
Check check(std::size_t content_len, std::size_t max)
{
  if (content_len == 0)
  {
    return Check::Empty;
  }
  return content_len >= max ? Check::TooBig : Check::Ok;
}

// Body plus terminator.
std::size_t alloc_bytes(std::size_t content_len)
{
  return content_len + 1;
}

// Base time plus the transfer time at the minimum rate, in 64 bits, saturated.
std::uint32_t deadline_ms(std::size_t content_len, std::uint32_t base_ms, std::uint32_t min_bytes_per_s)
{
  const std::uint64_t rate = min_bytes_per_s == 0 ? 1U : min_bytes_per_s;
  const std::uint64_t transfer = (static_cast<std::uint64_t>(content_len) * 1000U + rate - 1U) / rate;
  const std::uint64_t total = transfer + base_ms;
  return total > UINT32_MAX ? UINT32_MAX : static_cast<std::uint32_t>(total);
}

// Wrap-safe elapsed time against the deadline.
bool deadline_passed(std::uint32_t start_ms, std::uint32_t now_ms, std::uint32_t deadline)
{
  return now_ms - start_ms >= deadline;
}

// The longer of the clock and the nominal waits, the product in 64 bits, saturated.
std::uint32_t since_feed_ms(std::uint32_t last_feed_ms, std::uint32_t now_ms, std::uint32_t timeouts,
                            std::uint32_t recv_timeout_ms)
{
  const std::uint32_t measured = now_ms - last_feed_ms;
  const std::uint64_t nominal = static_cast<std::uint64_t>(timeouts) * recv_timeout_ms;
  if (nominal > UINT32_MAX)
  {
    return UINT32_MAX;
  }
  return nominal > measured ? static_cast<std::uint32_t>(nominal) : measured;
}

// The sum in 64 bits: neither input can wrap it.
bool wait_must_not_start(std::uint32_t since_feed, std::uint32_t recv_timeout_ms, std::uint32_t watchdog_ms)
{
  return static_cast<std::uint64_t>(since_feed) + recv_timeout_ms >= watchdog_ms;
}

// NoMemory alone is a memory shortage; every other error is the client's body.
Parse parse_result(DeserializationError err)
{
  if (err == DeserializationError::Ok)
  {
    return Parse::Ok;
  }
  return err == DeserializationError::NoMemory ? Parse::NoMemory : Parse::BadJson;
}

} // namespace web_body
