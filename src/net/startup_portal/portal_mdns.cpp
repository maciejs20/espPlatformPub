// startupPortal mDNS lookup of the portal task: one PTR query for the portal's service type sent to the mDNS group
// from an ephemeral UDP port, the unicast answers read until one names a valid portal or the time is up (the query
// bytes and the answer check: lib/net/net_portal_reg portal_mdns.h; see startup_portal.h for the thread rules).
//
// The socket is the portal client's one (sockets::Service::Portal) and is closed before the discovery ping opens its
// TCP connection, so the exchanges of one job never hold two sockets.

#include "net/startup_portal/startup_portal.h"

#include <Arduino.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>

#include <cstdint>

#include "core/sockets.h"
#include "core/supervisor.h"
#include "portal_mdns.h"

namespace net::startup_portal
{

namespace
{

// IP TTL of an mDNS query (RFC 6762 section 11: every mDNS packet is sent with TTL 255).
constexpr int kMdnsTtl = 255;

// Time left of `budget_ms` since `start_ms` (millis()); 0 when it has passed.
uint32_t left_ms(uint32_t start_ms, uint32_t budget_ms)
{
  const uint32_t used = millis() - start_ms;
  return used < budget_ms ? budget_ms - used : 0;
}

// Sends the query from `fd` to the mDNS group on the interface of `own_ip` (host order; 0 = the default interface).
// False when the socket options or the send fail.
bool send_query(int fd, uint32_t own_ip)
{
  const int ttl = kMdnsTtl;
  if (lwip_setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl) != 0)
  {
    return false;
  }
  if (own_ip != 0)
  {
    in_addr ifaddr{};
    ifaddr.s_addr = lwip_htonl(own_ip);
    if (lwip_setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &ifaddr, sizeof ifaddr) != 0)
    {
      return false;
    }
  }
  uint8_t query[portal_reg::kMdnsQueryBytes];
  const size_t n = portal_reg::build_mdns_query(query, sizeof query);
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_port = lwip_htons(portal_reg::kMdnsPort);
  to.sin_addr.s_addr = lwip_htonl(portal_reg::kMdnsGroup);
  return lwip_sendto(fd, query, n, 0, reinterpret_cast<const sockaddr *>(&to), sizeof to) == static_cast<int>(n);
}

// Waits for at most the time left of `budget_ms` since `start_ms` for one datagram on `fd` into `buf` of `cap` bytes;
// its length (0 for none in time or an error) and the sender's address (host order) in `from_ip`.  Feeds the watchdog
// before the wait.
size_t receive_one(int fd, uint8_t *buf, std::size_t cap, uint32_t start_ms, uint32_t budget_ms, uint32_t &from_ip)
{
  const uint32_t left = left_ms(start_ms, budget_ms);
  if (left == 0)
  {
    return 0;
  }
  supervisor::feed(supervisor::Task::Portal);
  timeval tv{};
  tv.tv_sec = static_cast<time_t>(left / 1000U);
  tv.tv_usec = static_cast<suseconds_t>((left % 1000U) * 1000U);
  if (lwip_setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) != 0)
  {
    return 0;
  }
  sockaddr_in from{};
  socklen_t from_len = sizeof from;
  const int r = lwip_recvfrom(fd, buf, cap, 0, reinterpret_cast<sockaddr *>(&from), &from_len);
  if (r <= 0)
  {
    return 0;
  }
  from_ip = lwip_ntohl(from.sin_addr.s_addr);
  return static_cast<size_t>(r);
}

} // namespace

// The socket check, the query, then the answers until a valid one or the deadline; the socket is counted while open.
bool mdns_lookup(uint32_t own_ip, uint8_t *buf, std::size_t cap, uint32_t budget_ms, portal_reg::RegistryUrl &out)
{
  if (!sockets::portal_socket_free())
  {
    sockets::failed(sockets::Service::Portal);
    return false;
  }
  const int fd = lwip_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (fd < 0)
  {
    sockets::failed(sockets::Service::Portal);
    return false;
  }
  sockets::opened(sockets::Service::Portal);
  const uint32_t start_ms = millis();
  bool found = false;
  if (send_query(fd, own_ip))
  {
    // Other mDNS traffic or a foreign answer is skipped; the first answer that names a valid portal ends the wait.
    while (!found)
    {
      uint32_t from_ip = 0;
      const size_t n = receive_one(fd, buf, cap, start_ms, budget_ms, from_ip);
      if (n == 0)
      {
        break;
      }
      found = portal_reg::parse_mdns_answer(buf, n, from_ip, out);
    }
  }
  lwip_close(fd);
  sockets::closed(sockets::Service::Portal);
  return found;
}

} // namespace net::startup_portal
