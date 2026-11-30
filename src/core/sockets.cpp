// lwIP socket accounting (see sockets.h): per-service atomics in internal RAM, the snapshot for /api/status, the
// TFTP hand-over flag that sets the web client limit and the early lwIP semaphore of a task (Z-742).

#include "core/sockets.h"

#include <lwip/sys.h>

#include <atomic>

#include "app/app_config.h"
#include "core/build_switch.h"

namespace sockets
{
namespace
{

constexpr std::uint8_t kCount = static_cast<std::uint8_t>(Service::Count);

// Atomics with read-modify-write: static storage in internal RAM (CAS does not work on PSRAM).
std::atomic<std::uint8_t> s_used[kCount] = {};
std::atomic<std::uint16_t> s_failures[kCount] = {};
std::atomic<bool> s_tftp_wanted{false};

// Index of `s` in the tables.
constexpr std::uint8_t idx(Service s)
{
  return static_cast<std::uint8_t>(s);
}

// Only a build with the startupPortal registration (build_switch::kStartupPortal) needs the portal client's socket.
static_assert(!build_switch::kStartupPortal || socket_budget::portal_socket_planned(cfg::kSocketPlan),
              "kSocketPlan: the portal client needs its own socket or a reserve to borrow from");

// Current use of `s`; 0 for a service absent from the product's list (Service::Count).
std::uint8_t used_if_listed(Service s)
{
  return s == Service::Count ? static_cast<std::uint8_t>(0) : used(s);
}

// Planned maximum of `s` (cfg::kSocketPlan); the web server's maximum follows the TFTP hand-over.
std::uint8_t max_of(Service s)
{
  switch (s)
  {
#define SOCKETS_LIST_MAX(id, api_id, max)                                                                              \
  case Service::id:                                                                                                    \
    return max;
    PLATFORM_SOCKET_SERVICES(SOCKETS_LIST_MAX)
#undef SOCKETS_LIST_MAX
  case Service::Count:
    break;
  }
  return 0;
}

} // namespace

// Stores the use of `s`.
void set_used(Service s, std::uint8_t used)
{
  s_used[idx(s)].store(used, std::memory_order_relaxed);
}

// One socket more for `s`.
void opened(Service s)
{
  s_used[idx(s)].fetch_add(1, std::memory_order_relaxed);
}

// One socket less for `s`; never below 0.
void closed(Service s)
{
  std::uint8_t cur = s_used[idx(s)].load(std::memory_order_relaxed);
  while (cur > 0 && !s_used[idx(s)].compare_exchange_weak(cur, static_cast<std::uint8_t>(cur - 1)))
  {
  }
}

// One failed attempt more for `s` (saturates).
void failed(Service s)
{
  std::uint16_t cur = s_failures[idx(s)].load(std::memory_order_relaxed);
  while (cur < 0xFFFFu && !s_failures[idx(s)].compare_exchange_weak(cur, static_cast<std::uint16_t>(cur + 1)))
  {
  }
}

// Current use of `s`.
std::uint8_t used(Service s)
{
  return s_used[idx(s)].load(std::memory_order_relaxed);
}

// API id of `s`.
bool portal_socket_free()
{
  return socket_budget::portal_socket_allowed(cfg::kSocketPlan, used_if_listed(kReserveService),
                                              used_if_listed(kShellService));
}

// Short id of `s` (the product's list); "?" for Count.
const char *name(Service s)
{
  switch (s)
  {
#define SOCKETS_LIST_NAME(id, api_id, max)                                                                             \
  case Service::id:                                                                                                    \
    return api_id;
    PLATFORM_SOCKET_SERVICES(SOCKETS_LIST_NAME)
#undef SOCKETS_LIST_NAME
  case Service::Count:
    break;
  }
  return "?";
}

// Copies every entry and sums the use; the total maximum is the lwIP limit.
Snapshot snapshot()
{
  Snapshot snap;
  unsigned total = 0;
  for (std::uint8_t i = 0; i < kCount; ++i)
  {
    const Service s = static_cast<Service>(i);
    snap.service[i].used = used(s);
    snap.service[i].max = max_of(s);
    snap.service[i].failures = s_failures[i].load(std::memory_order_relaxed);
    total += snap.service[i].used;
  }
  snap.used = static_cast<std::uint8_t>(total);
  snap.max = static_cast<std::uint8_t>(cfg::kLwipMaxSockets);
  return snap;
}

// Sets the TFTP hand-over flag (its owning task).
void want_tftp(bool on)
{
  s_tftp_wanted.store(on, std::memory_order_release);
}

// True while the owning task wants the TFTP window.
bool tftp_wanted()
{
  return s_tftp_wanted.load(std::memory_order_acquire);
}

// Web client limit for the current TFTP state.
std::uint8_t http_client_limit()
{
  return socket_budget::http_client_limit(cfg::kSocketPlan, tftp_wanted());
}

// Web client sockets: the web server's use without its listener and control socket.
std::uint8_t http_clients()
{
  const std::uint8_t u = used(Service::Http);
  const std::uint8_t fixed = cfg::kSocketPlan.http_fixed;
  return u > fixed ? static_cast<std::uint8_t>(u - fixed) : static_cast<std::uint8_t>(0);
}

// sys_thread_sem_get() creates the semaphore of the calling task on its first call and returns the same one after.
void prepare_task()
{
  (void)sys_thread_sem_get();
}

} // namespace sockets
