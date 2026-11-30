// Load bounds of the panel web server (web_load.h): the idle floor pause of the httpd task, the freshness rule of
// the /api/status reply cache, the reply peak of one request and the decisions of a bounded reply send.  Pure logic.

#include "web_load.h"

namespace web_load
{

namespace
{

constexpr std::uint64_t kPermille = 1000;
constexpr std::uint64_t kUsPerMs = 1000;

} // namespace

// Pause that lifts the idle share of the window to the floor; see web_load.h.
std::uint32_t pause_for(std::uint64_t wall_us, std::uint64_t idle_us, const PaceConfig &cfg)
{
  const std::uint64_t floor = cfg.idle_min_permille;
  if (floor == 0 || wall_us == 0)
  {
    return 0;
  }
  if (floor >= kPermille)
  {
    // validate() rule 18 keeps the floor below 1000; a floor of the whole core is never reached by pausing.
    return cfg.max_pause_ms;
  }
  const std::uint64_t idle = idle_us < wall_us ? idle_us : wall_us;
  const std::uint64_t want = floor * wall_us;
  const std::uint64_t have = kPermille * idle;
  if (have >= want)
  {
    return 0;
  }
  // During the pause the core idles: (idle + p) / (wall + p) = floor  =>  p = (floor * wall - idle) / (1 - floor).
  const std::uint64_t pause_us = (want - have + (kPermille - floor) - 1) / (kPermille - floor);
  const std::uint64_t pause_ms = (pause_us + kUsPerMs - 1) / kUsPerMs;
  return pause_ms < cfg.max_pause_ms ? static_cast<std::uint32_t>(pause_ms) : cfg.max_pause_ms;
}

// One request end: starts, keeps or closes the measurement window; see web_load.h.
std::uint32_t IdlePacer::step(std::uint64_t now_us, std::uint32_t idle_us, const PaceConfig &cfg)
{
  const std::uint64_t stale_us = static_cast<std::uint64_t>(cfg.window_us) * kStaleWindows;
  if (!started_ || now_us < start_us_ || now_us - start_us_ > stale_us)
  {
    started_ = true;
    start_us_ = now_us;
    start_idle_ = idle_us;
    return 0;
  }
  const std::uint64_t wall = now_us - start_us_;
  if (wall < cfg.window_us || wall == 0)
  {
    return 0;
  }
  // Unsigned difference: correct across one wrap of the 32-bit idle counter (a window is far shorter than a wrap).
  const std::uint64_t idle = static_cast<std::uint32_t>(idle_us - start_idle_);
  const std::uint64_t share = (idle < wall ? idle : wall) * kPermille / wall;
  last_idle_ = static_cast<std::uint16_t>(share);
  start_us_ = now_us;
  start_idle_ = idle_us;
  const std::uint32_t pause = pause_for(wall, idle, cfg);
  if (pause > 0)
  {
    ++paced_;
  }
  return pause;
}

// Freshness of a cached reply; see web_load.h.
bool cache_fresh(const CacheStamp &s, std::uint32_t now_ms, std::uint32_t ttl_ms, std::uint32_t generation)
{
  return s.valid && s.generation == generation && static_cast<std::uint32_t>(now_ms - s.built_ms) < ttl_ms;
}

// A new request forgets the samples of the last one.
void ReplyPeak::begin(std::uint32_t free_now)
{
  active_ = true;
  start_ = free_now;
  low_ = free_now;
}

// Keeps the lowest sample of the running request.
void ReplyPeak::note(std::uint32_t free_now)
{
  if (active_ && free_now < low_)
  {
    low_ = free_now;
  }
}

// The peak of the request that ends; 0 after an end without a begin.
std::uint32_t ReplyPeak::end()
{
  const std::uint32_t peak = active_ ? start_ - low_ : 0;
  active_ = false;
  return peak;
}

// See web_load.h.
SendNext send_next(SendAttempt attempt, std::uint32_t stalled_ms, std::uint32_t limit_ms)
{
  switch (attempt)
  {
  case SendAttempt::Accepted:
    return SendNext::Return;
  case SendAttempt::Failed:
    return SendNext::Failed;
  case SendAttempt::Full:
    break;
  }
  return stalled_ms >= limit_ms ? SendNext::TimedOut : SendNext::Wait;
}

// See web_load.h.
std::uint32_t send_wait_ms(std::uint32_t stalled_ms, std::uint32_t limit_ms)
{
  return stalled_ms >= limit_ms ? 0 : limit_ms - stalled_ms;
}

} // namespace web_load
