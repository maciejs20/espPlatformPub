#pragma once

// lwIP socket budget of a product (pure logic, no sockets): the plan of sockets per service, the worst-case sum checked
// against the lwIP limit of the SDK, the web client limit while the TFTP window borrows a web socket (operator
// 2026-10-15), the rules for the telnet listeners (log port 23 only while logging is on; one socket per port: the
// listener is closed while a client is connected), the borrowed sockets of port 24 `sendto` and of the startupPortal
// client, and the idle session a new web session replaces in the TFTP window (Z-584), with the WebSocket sessions of
// the status push exempt from that choice, from the overdue rule and from the limit trim (operator 2026-11-02).
// Constexpr functions only; callable from any task.

#include <cstddef>
#include <cstdint>
#include <ms_clock.h>

namespace socket_budget
{

// Sockets each service may hold at most (filled from cfg:: in app_config.h).
struct Plan
{
  std::uint8_t http_fixed = 0;        // web server listener + control socket
  std::uint8_t http_clients = 0;      // web client sockets while no TFTP window is open
  std::uint8_t http_clients_tftp = 0; // web client sockets while the TFTP window is open
  std::uint8_t product_udp = 0;       // the product's own UDP service
  std::uint8_t tftp = 0;              // TFTP, only during the window
  std::uint8_t telnet_log = 0;        // log telnet, only while logging is on
  std::uint8_t telnet_shell = 0;      // command telnet
  std::uint8_t mqtt = 0;              // MQTT client
  std::uint8_t product_tcp = 0;       // the product's own TCP service: listener + connections
  std::uint8_t reserve = 0;           // sockets of a service that may hold none; the portal client borrows from them
  std::uint8_t portal = 0;            // the portal client's own socket, for a product without a reserve to borrow from
};

// True when the portal client can get a socket by plan: its own, or a borrowed one of the reserve.
constexpr bool portal_socket_planned(const Plan &p)
{
  return p.portal > 0 || p.reserve > 0;
}

// True when the C strings `a` and `b` are equal; for names of a product list checked at compile time.
constexpr bool same_name(const char *a, const char *b)
{
  while (*a != '\0' && *a == *b)
  {
    ++a;
    ++b;
  }
  return *a == *b;
}

// Web client sockets allowed now: fewer while the TFTP window holds the borrowed socket.
constexpr std::uint8_t http_client_limit(const Plan &p, bool tftp_window)
{
  return tftp_window ? p.http_clients_tftp : p.http_clients;
}

// Web client sockets while the TFTP window is open: the window's `tftp` sockets are borrowed from the `clients` web
// client sockets (operator 2026-10-15); 0 when they would take every one.
constexpr std::uint8_t http_clients_during_tftp(std::uint8_t clients, std::uint8_t tftp)
{
  return clients > tftp ? static_cast<std::uint8_t>(clients - tftp) : static_cast<std::uint8_t>(0);
}

// Sockets in use in the worst case for the given logging and TFTP window state (every service at its maximum).
constexpr unsigned worst_case(const Plan &p, bool logging_on, bool tftp_window)
{
  return static_cast<unsigned>(p.http_fixed) + http_client_limit(p, tftp_window) + p.product_udp +
         (tftp_window ? p.tftp : 0u) + (logging_on ? p.telnet_log : 0u) + p.telnet_shell + p.mqtt + p.product_tcp +
         p.reserve + p.portal;
}

// Largest worst case over every logging and TFTP window state.
constexpr unsigned worst_case_all(const Plan &p)
{
  const unsigned a = worst_case(p, true, true);
  const unsigned b = worst_case(p, true, false);
  const unsigned c = worst_case(p, false, true);
  const unsigned d = worst_case(p, false, false);
  const unsigned ab = a > b ? a : b;
  const unsigned cd = c > d ? c : d;
  return ab > cd ? ab : cd;
}

// True when the plan fits the lwIP socket limit in every state.
constexpr bool fits(const Plan &p, unsigned lwip_max)
{
  return worst_case_all(p) <= lwip_max;
}

// A new web session may stay when the open sessions counted with it are within the limit.
constexpr bool http_session_allowed(std::uint8_t open_with_new, std::uint8_t limit)
{
  return open_with_new <= limit;
}

// Activity of one open web session (kept by the httpd task): its socket, the end of its last request (or its open),
// and whether a request of it is being handled now.
struct HttpSession
{
  int fd = -1;
  std::uint32_t last_ms = 0;
  bool busy = false;
};

// Z-894: true when session `s` is overdue at `now_ms`: its handler has run (`busy`) `busy_limit_ms` or longer, or it is
// not in a handler (idle, or the server is reading its headers or purging an unread body) and no request ended for
// `idle_limit_ms` or longer.  False for a free entry.  Wrap-safe within 2^31 ms.
constexpr bool session_overdue(const HttpSession &s, std::uint32_t now_ms, std::uint32_t idle_limit_ms,
                               std::uint32_t busy_limit_ms)
{
  if (s.fd < 0)
  {
    return false;
  }
  const std::int32_t age = ms_clock::elapsed(now_ms, s.last_ms);
  return age >= static_cast<std::int32_t>(s.busy ? busy_limit_ms : idle_limit_ms);
}

// Z-894: true when a refused request must stop the body purge of the server by a read shutdown: a body up to
// `small_max` bytes is already in the socket from an honest client and goes in one pass (a shutdown would make the
// close a reset that can take the refusal with it); a slow small one ends at the session deadline.
constexpr bool refuse_shuts_read(std::size_t content_len, std::size_t small_max)
{
  return content_len > small_max;
}

// The LRU choice below with an exemption: `exempt(i)` true leaves `sessions[i]` out (a WebSocket session, which
// lru_idle_session_of() below asks for); the plain lru_idle_session() exempts none.
template <typename Exempt>
constexpr int lru_idle_session_if(const HttpSession *sessions, std::size_t count, int new_fd, std::uint32_t now_ms,
                                  Exempt exempt)
{
  int victim = -1;
  std::uint32_t oldest = 0;
  for (std::size_t i = 0; sessions != nullptr && i < count; ++i)
  {
    const HttpSession &s = sessions[i];
    if (s.fd < 0 || s.fd == new_fd || s.busy || exempt(i))
    {
      continue;
    }
    const std::uint32_t age = now_ms - s.last_ms;
    if (victim < 0 || age > oldest)
    {
      victim = s.fd;
      oldest = age;
    }
  }
  return victim;
}

// Z-584 (operator 2026-10-18): a new session above the client limit of the TFTP window takes the slot of the least
// recently used idle session – the one of `sessions` (`count`) that is not `new_fd`, not busy and has the oldest
// activity at `now_ms` (wrap-safe age; the first one wins a tie).  -1 when there is none (the new session is then
// refused as before).
constexpr int lru_idle_session(const HttpSession *sessions, std::size_t count, int new_fd, std::uint32_t now_ms)
{
  return lru_idle_session_if(sessions, count, new_fd, now_ms, [](std::size_t) { return false; });
}

// The same choice where `websocket` (`count` flags, parallel to `sessions`; nullptr = none) marks the WebSocket
// sessions of the status push (operator 2026-11-02): such a session is never taken for a new one, whatever its age.
constexpr int lru_idle_session_of(const HttpSession *sessions, const bool *websocket, std::size_t count, int new_fd,
                                  std::uint32_t now_ms)
{
  return lru_idle_session_if(sessions, count, new_fd, now_ms,
                             [websocket](std::size_t i) { return websocket != nullptr && websocket[i]; });
}

// Z-894 with the status push (operator 2026-11-02): a WebSocket session (`websocket` true) is never overdue by the
// HTTP idle and busy limits, which would cut a session that only receives pushes about `idle_limit_ms` after its
// handshake; its own ping and timeout end it.  Any other session as session_overdue() above.
constexpr bool session_overdue(const HttpSession &s, bool websocket, std::uint32_t now_ms, std::uint32_t idle_limit_ms,
                               std::uint32_t busy_limit_ms)
{
  return !websocket && session_overdue(s, now_ms, idle_limit_ms, busy_limit_ms);
}

// The sessions to close for a smaller client limit with the status push (operator 2026-11-02): up to `excess` of
// `fds` (`n`, the server's client list order) that are not in `websocket_fds` (`ws_n`), written to `out` (room for
// `excess`); returns how many.  A WebSocket session is never closed for the limit.
constexpr std::size_t sessions_to_trim(const int *fds, std::size_t n, const int *websocket_fds, std::size_t ws_n,
                                       std::uint8_t excess, int *out)
{
  std::size_t picked = 0;
  for (std::size_t i = 0; fds != nullptr && i < n && picked < excess; ++i)
  {
    bool websocket = false;
    for (std::size_t k = 0; websocket_fds != nullptr && k < ws_n; ++k)
    {
      websocket = websocket || websocket_fds[k] == fds[i];
    }
    if (!websocket)
    {
      out[picked++] = fds[i];
    }
  }
  return picked;
}

// Web sessions to close so the open ones fit the limit (0 when they fit).
constexpr std::uint8_t http_sessions_to_close(std::uint8_t open, std::uint8_t limit)
{
  return open > limit ? static_cast<std::uint8_t>(open - limit) : static_cast<std::uint8_t>(0);
}

// The TFTP socket may open while the window is wanted and the web server already serves within its TFTP limit
// (so the borrowed socket is free).
constexpr bool tftp_may_open(bool window, std::uint8_t http_open, std::uint8_t http_limit_tftp)
{
  return window && http_open <= http_limit_tftp;
}

// A telnet listener is open while its service is on and no client is connected (one socket per port).
constexpr bool telnet_listener_wanted(bool service_on, bool client_connected)
{
  return service_on && !client_connected;
}

// A short-lived UDP socket of the command shell (one at a time, open only during the command, operator 2026-10-16)
// borrows a free socket of the reserve: allowed while the service holding the reserve leaves one free.
constexpr bool shell_udp_allowed(std::uint8_t reserve_used, std::uint8_t reserve)
{
  return reserve_used < reserve;
}

// The startupPortal client of the net task (one HTTP connection at a time, held at most a few seconds) borrows a free
// socket of the reserve too: allowed while the service holding the reserve and a shell's UDP socket (the shell use
// above its plan `shell_plan`) leave one free.
constexpr bool portal_socket_allowed(std::uint8_t reserve_used, std::uint8_t shell_used, std::uint8_t shell_plan,
                                     std::uint8_t reserve)
{
  const unsigned shell_extra = shell_used > shell_plan ? static_cast<unsigned>(shell_used - shell_plan) : 0u;
  return reserve_used + shell_extra < reserve;
}

// The startupPortal client under plan `p`: always allowed with a socket of its own (`p.portal`), else the borrowed rule
// above with the plan's sizes.
constexpr bool portal_socket_allowed(const Plan &p, std::uint8_t reserve_used, std::uint8_t shell_used)
{
  return p.portal > 0 || portal_socket_allowed(reserve_used, shell_used, p.telnet_shell, p.reserve);
}

} // namespace socket_budget
