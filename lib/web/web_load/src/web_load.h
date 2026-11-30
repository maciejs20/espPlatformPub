#pragma once

// Load bounds of the panel web server (Z-726), pure logic for web/http_util.cpp and web/api_status.cpp.
//
// Idle floor pacing: back-to-back HTTP clients keep the httpd task (priority 5) and the lwIP and Ethernet tasks
// busy on core 0 without a gap, so the tasks of priority 1 there (cluplug, cluio, logcon) and the idle task of the
// core, which the task watchdog watches, get no CPU (KC868-A8 2026-10-19: 115 GETs/s of /health/live from one
// client took core 0 to 1000 per mille).  After every request the pacer measures the idle share of the httpd core
// over a window and returns the pause that lifts it back to the floor of the board spec; the httpd task sleeps that
// long, the queued requests wait in lwIP meanwhile.
//
// Reply peak: the drop of the internal free RAM during one request, for the per-route figures of /api/memory.
//
// Reply cache: the /api/status document costs about 25 ms of CPU on the classic ESP32 (mostly the JSON build of
// about 8 KB); requests within a short time and without a state-changing request between get the same reply.
//
// Reply send (Z-232): the decisions of one bounded socket send of a reply (web/reply_send.cpp).  A client or link that
// takes no data for the send limit ends the reply, and every later send of that session fails at once, so one stalled
// client costs one wait and never adds up against the request watchdog.
//
// Threads: no shared state; each object belongs to the one task that uses it (the httpd task in the firmware).

#include <cstdint>

namespace web_load
{

// Pacing settings: the idle share of the httpd core the web server leaves (per mille, 0 = never pause, below 1000 by
// board validate() rule 18), the measurement window and the longest pause after one request.
struct PaceConfig
{
  std::uint16_t idle_min_permille = 0;
  std::uint32_t window_us = 0;
  std::uint32_t max_pause_ms = 0;
};

// A window is stale (dropped without a decision) after this many window lengths without a request: the pacer then
// judges only continuous load, never a single request after a quiet time.
constexpr std::uint32_t kStaleWindows = 4;

// Pause [ms] after which `idle_us` of `wall_us` reaches the idle floor of `cfg`, assuming the core idles through the
// pause: (floor * wall - idle) / (1 - floor), rounded up to whole ms and capped at cfg.max_pause_ms.  0 when the
// floor is reached, the floor is 0 or the wall time is 0; `idle_us` above `wall_us` counts as `wall_us`.
std::uint32_t pause_for(std::uint64_t wall_us, std::uint64_t idle_us, const PaceConfig &cfg);

// Idle floor pacer of one server task.
class IdlePacer
{
public:
  // Called after every request with the time now [us, monotonic] and the run time of the idle task of the server's
  // core [us, a 32-bit counter that may wrap; deltas are taken unsigned].  The first call, and a call after a stale
  // window, starts a window and returns 0; a call inside the window returns 0; a call that ends a window returns the
  // pause_for() of that window and starts the next one at `now_us`.
  std::uint32_t step(std::uint64_t now_us, std::uint32_t idle_us, const PaceConfig &cfg);

  // Requests followed by a pause since start.
  std::uint32_t paced() const
  {
    return paced_;
  }

  // Idle share of the last finished window [per mille]; 1000 before the first one.
  std::uint16_t last_idle_permille() const
  {
    return last_idle_;
  }

private:
  bool started_ = false;
  std::uint64_t start_us_ = 0;
  std::uint32_t start_idle_ = 0;
  std::uint32_t paced_ = 0;
  std::uint16_t last_idle_ = 1000;
};

// Build stamp of a cached reply: whether one is kept, its build time [ms] and the state generation it was built in
// (the count of state-changing requests at that time).
struct CacheStamp
{
  bool valid = false;
  std::uint32_t built_ms = 0;
  std::uint32_t generation = 0;
};

// True when the cached reply of `s` may be sent again at `now_ms`: one is kept, it is younger than `ttl_ms` (the
// millisecond clock may wrap) and no state-changing request came since it was built (`generation` unchanged).
bool cache_fresh(const CacheStamp &s, std::uint32_t now_ms, std::uint32_t ttl_ms, std::uint32_t generation);

// Internal-RAM peak of one request (Z-743): the free RAM at its start and the lowest free RAM sampled while it runs
// (the reply writer samples before and after every chunk it sends and after every section it writes).
class ReplyPeak
{
public:
  // Starts a request with `free_now` bytes free.
  void begin(std::uint32_t free_now);
  // One sample; ignored outside a request.
  void note(std::uint32_t free_now);
  // Ends the request; returns its peak: the start minus the lowest sample, 0 when no sample was below the start.
  std::uint32_t end();

private:
  bool active_ = false;
  std::uint32_t start_ = 0;
  std::uint32_t low_ = 0;
};

// What one attempt to hand reply bytes to the socket did, without waiting.
enum class SendAttempt : std::uint8_t
{
  Accepted, // the socket took bytes, or the caller asked for none
  Full,     // the send buffer has no room
  Failed,   // a socket error: the connection is gone
};

// What the send does after an attempt.
enum class SendNext : std::uint8_t
{
  Return,   // hand the accepted count to the caller
  Wait,     // wait for room, at most send_wait_ms()
  TimedOut, // no room for the whole limit: the client stalled
  Failed,   // hand the error to the caller
};

// Next step after `attempt`, `stalled_ms` after this send began to wait; a stall ends at `limit_ms` exactly.
SendNext send_next(SendAttempt attempt, std::uint32_t stalled_ms, std::uint32_t limit_ms);

// Longest wait for room `stalled_ms` into the stall: what is left of `limit_ms`, 0 when nothing is left.
std::uint32_t send_wait_ms(std::uint32_t stalled_ms, std::uint32_t limit_ms);

// The one session whose client stalled during a reply.  Later sends of the reply fail at once, without another wait,
// also those of a handler that ends its reply after a failed send.  One slot is enough: the server task handles one
// request at a time and its handler's result closes that session before the next request runs.
class StalledSession
{
public:
  // Notes that the client of socket `fd` stalled.
  void mark(int fd)
  {
    fd_ = fd;
  }

  // True when `fd` is the noted socket; never for a negative fd.
  bool is(int fd) const
  {
    return fd >= 0 && fd == fd_;
  }

  // Forgets `fd` when it is the noted socket (its session closed, the number may come back).
  void forget(int fd)
  {
    if (fd == fd_)
    {
      fd_ = -1;
    }
  }

private:
  int fd_ = -1;
};

} // namespace web_load
