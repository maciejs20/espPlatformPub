// Bounded name resolution of the startupPortal client (portal task): an IPv4 text at once, a name through the lwIP
// DNS client started in the tcpip thread and waited for with a time limit.  getaddrinfo() would block the task for
// the whole lwIP retry series (several seconds per DNS server) beyond the watchdog time; here the wait is
// cfg::kPortalDnsTimeoutMs with the watchdog fed (see startup_portal.h).

#include "net/startup_portal/startup_portal.h"

#include <Arduino.h>
#include <lwip/def.h>
#include <lwip/dns.h>
#include <lwip/ip_addr.h>
#include <lwip/tcpip.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "app/app_config.h"
#include "core/supervisor.h"
#include "portal_reg.h"

namespace net::startup_portal
{

namespace
{

// The lookup in flight.  s_host and s_gen are written by the portal task only while no start is pending
// (s_started == s_gen); the tcpip thread reads them in on_start() and writes s_started (after lwIP copied the name),
// s_addr and s_done (its callbacks run one after another in that thread).  The portal task reads s_done, then s_addr.
char s_host[portal_reg::kHostMax + 1] = {};
std::atomic<uint32_t> s_gen{0};
std::atomic<uint32_t> s_started{0};
std::atomic<uint32_t> s_done{0};
std::atomic<uint32_t> s_addr{0};

// Host-order IPv4 of an lwIP result; 0 for none or an IPv6 address.
uint32_t ipv4_of(const ip_addr_t *addr)
{
  if (addr == nullptr || !IP_IS_V4(addr))
  {
    return 0;
  }
  return lwip_ntohl(ip4_addr_get_u32(ip_2_ip4(addr)));
}

// Records the answer of lookup `gen`; an answer of an older lookup (given up by the portal task) is dropped.
void finish(uint32_t gen, uint32_t addr)
{
  if (gen != s_gen.load())
  {
    return;
  }
  s_addr.store(addr);
  s_done.store(gen);
}

// lwIP DNS callback (tcpip thread): the answer of the lookup whose generation travels in `arg`.
void on_found(const char *, const ip_addr_t *addr, void *arg)
{
  finish(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg)), ipv4_of(addr));
}

// Starts the lookup in the tcpip thread (the lwIP DNS client may only be called there): a cached name answers at
// once, an unknown one later through on_found(), anything else fails at once.
void on_start(void *arg)
{
  const uint32_t gen = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
  ip_addr_t addr;
  const err_t err = dns_gethostbyname(s_host, &addr, on_found, arg);
  // lwIP has copied the name: the portal task may reuse s_host from now on.
  s_started.store(gen);
  if (err == ERR_OK)
  {
    finish(gen, ipv4_of(&addr));
  }
  else if (err != ERR_INPROGRESS)
  {
    finish(gen, 0);
  }
}

} // namespace

// IPv4 text at once; a name: one lookup in the tcpip thread, polled every cfg::kPortalDnsPollMs until it answers or
// `timeout_ms` passed (the watchdog fed on every poll).
bool resolve(const char *host, uint32_t &ip, uint32_t timeout_ms)
{
  ip4_addr_t literal;
  if (ip4addr_aton(host, &literal) != 0)
  {
    ip = lwip_ntohl(ip4_addr_get_u32(&literal));
    return ip != 0;
  }
  // The previous lookup has not reached the tcpip thread yet: its host text must not change under it.
  if (s_started.load() != s_gen.load() || std::strlen(host) >= sizeof s_host)
  {
    return false;
  }
  std::strcpy(s_host, host);
  const uint32_t gen = s_gen.load() + 1;
  s_gen.store(gen);
  if (tcpip_callback(on_start, reinterpret_cast<void *>(static_cast<uintptr_t>(gen))) != ERR_OK)
  {
    // Never started: mark it so, or every later lookup would wait for it.
    s_started.store(gen);
    return false;
  }
  const uint32_t start = millis();
  while (s_done.load() != gen)
  {
    if (millis() - start >= timeout_ms)
    {
      return false;
    }
    supervisor::feed(supervisor::Task::Portal);
    vTaskDelay(pdMS_TO_TICKS(cfg::kPortalDnsPollMs));
  }
  ip = s_addr.load();
  return ip != 0;
}

} // namespace net::startup_portal
