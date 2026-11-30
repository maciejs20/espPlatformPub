// Pure functions of the fixture product's settings.  Any task; the caller owns the data.

#include "settings_model.h"

#include <cstdio>
#include <cstring>

namespace settings
{

namespace
{

// Copies the array `src` over the array `dst` of the same size.
template <std::size_t N> void copy_text(char (&dst)[N], const char (&src)[N])
{
  std::memcpy(dst, src, N);
}

} // namespace

// See settings_model.h.
EffectiveIp effective_ip(const Settings &s)
{
  EffectiveIp out;
  out.dhcp = std::strcmp(s.ip_mode, "dhcp") == 0;
  if (!out.dhcp)
  {
    copy_text(out.addr, s.ip_addr);
    copy_text(out.mask, s.ip_mask);
    copy_text(out.gw, s.ip_gw);
    copy_text(out.dns1, s.ip_dns1);
    copy_text(out.dns2, s.ip_dns2);
  }
  return out;
}

// See settings_model.h.
void copy_network_fields(Settings &dst, const Settings &src)
{
  copy_text(dst.hostname, src.hostname);
  copy_text(dst.wifi_ssid, src.wifi_ssid);
  copy_text(dst.wifi_pass, src.wifi_pass);
  copy_text(dst.net_uplink, src.net_uplink);
  copy_text(dst.ap_mode, src.ap_mode);
  copy_text(dst.ip_mode, src.ip_mode);
  copy_text(dst.ip_addr, src.ip_addr);
  copy_text(dst.ip_mask, src.ip_mask);
  copy_text(dst.ip_gw, src.ip_gw);
  copy_text(dst.ip_dns1, src.ip_dns1);
  copy_text(dst.ip_dns2, src.ip_dns2);
}

// See settings_model.h.
bool parse_ipv4(const char *text, uint32_t &out)
{
  unsigned a = 0, b = 0, c = 0, d = 0;
  char tail = 0;
  if (text == nullptr || std::sscanf(text, "%3u.%3u.%3u.%3u%c", &a, &b, &c, &d, &tail) != 4 || a > 255 || b > 255 ||
      c > 255 || d > 255)
  {
    return false;
  }
  out = (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(c) << 8) |
        static_cast<uint32_t>(d);
  return true;
}

} // namespace settings
