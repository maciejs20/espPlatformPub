#pragma once

// lwIP socket accounting: the services that hold sockets report their current use and every socket
// they could not get; /api/status ("net.sockets") reads a snapshot.  Also carries the TFTP hand-over of the socket
// budget (operator 2026-10-15): while a product task wants the TFTP window, the web server serves at most
// cfg::kHttpClientsDuringTftp clients, so the TFTP socket is taken from the web server's share.  The plan and the
// worst-case check are in app_config.h (cfg::kSocketPlan, lib/net/net_socket_budget).
//
// Every function may be called from any task: the state is atomics in internal RAM (no lock).  A service writes
// only its own entry (http: httpd task; startupPortal: portal task; the product's services: their owning tasks).
// prepare_task() runs in the task it prepares (Z-742).

#include <cstdint>

#include "app/platform_lists.h"
#include "socket_budget.h"

namespace sockets
{

// Services that hold lwIP sockets (order = order in /api/status; the list is the product's).
enum class Service : std::uint8_t
{
#define SOCKETS_LIST_ENUMERATOR(id, ...) id,
  PLATFORM_SOCKET_SERVICES(SOCKETS_LIST_ENUMERATOR)
#undef SOCKETS_LIST_ENUMERATOR
      Count
};

// The service named `name` in the product's list, Service::Count when the list has none: shared code reads an optional
// service through this, so a product without it needs no placeholder entry.
constexpr Service service_named(const char *name)
{
#define SOCKETS_LIST_NAMED(id, ...)                                                                                    \
  if (socket_budget::same_name(name, #id))                                                                             \
  {                                                                                                                    \
    return Service::id;                                                                                                \
  }
  PLATFORM_SOCKET_SERVICES(SOCKETS_LIST_NAMED)
#undef SOCKETS_LIST_NAMED
  return Service::Count;
}

// The optional services the portal client's borrowed socket depends on; Service::Count when the list has none.
inline constexpr Service kReserveService = service_named("ModbusTcp");
inline constexpr Service kShellService = service_named("TelnetShell");

// Use of one service.
struct ServiceUse
{
  std::uint8_t used = 0;
  std::uint8_t max = 0;
  // Times the service could not get a socket since start.
  std::uint16_t failures = 0;
};

// Snapshot of every service and the totals.
struct Snapshot
{
  ServiceUse service[static_cast<std::uint8_t>(Service::Count)];
  std::uint8_t used = 0;
  std::uint8_t max = 0;
};

// Sets the current socket use of `s` (services that know their state).
void set_used(Service s, std::uint8_t used);
// Counts one socket opened or closed by `s` (the web server's session callbacks).
void opened(Service s);
void closed(Service s);
// Counts one failed attempt of `s` to get a socket.
void failed(Service s);
// Current use of `s`.
std::uint8_t used(Service s);
// True when the startupPortal client may open its connection now (cfg::kSocketPlan; an optional service absent from the
// product's list counts as unused).
bool portal_socket_free();
// Short id of `s` for the API ("http", ...; the product's list).
const char *name(Service s);
// Copy of the current state.
Snapshot snapshot();

// Creates now, in the calling task, the lwIP per-task semaphore that its first socket call would create (lwIP
// LWIP_NETCONN_SEM_PER_THREAD: a few small internal blocks kept until the task ends).  A task that starts using sockets
// late (cluio: the first MQTT publish) calls it at its start, so these long-lived blocks are placed among the boot
// blocks and not in the middle of the free RAM a session freed again (Z-742).
void prepare_task();

// TFTP hand-over: the owning task sets this while the TFTP window is open or waiting to open.
void want_tftp(bool on);
bool tftp_wanted();
// Web client limit now (cfg::kHttpMaxOpenSockets, or cfg::kHttpClientsDuringTftp while TFTP is wanted).
std::uint8_t http_client_limit();
// Web client sockets open now (used(Http) without the fixed sockets).
std::uint8_t http_clients();

} // namespace sockets
