// Address texts of the net module in fixed buffers (net/internal/addr_text.h) over lib/net/net_text.

#include "net/internal/addr_text.h"

#include "net_text.h"

namespace net::internal
{

// The four octets of the IPv4 address, first first.
void ip_text(const IPAddress &ip, char *out, std::size_t cap)
{
  const std::uint8_t octets[4] = {ip[0], ip[1], ip[2], ip[3]};
  net_text::ipv4(octets, out, cap);
}

// All four octets zero.
bool ip_unset(const IPAddress &ip)
{
  return ip[0] == 0 && ip[1] == 0 && ip[2] == 0 && ip[3] == 0;
}

// Upper-case hex pairs, as the Arduino macAddress() text.
void mac_text(const std::uint8_t *mac, char *out, std::size_t cap)
{
  net_text::mac(mac, out, cap);
}

} // namespace net::internal
