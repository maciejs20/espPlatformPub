// Address texts in fixed buffers and the broker URL parser (net_text.h).

#include "net_text.h"

#include <cstring>

#include <cstdio>

namespace net_text
{

// "a.b.c.d" with snprintf into the caller's buffer.
bool ipv4(const std::uint8_t (&octets)[4], char *out, std::size_t cap)
{
  if (out == nullptr || cap < kIpv4Cap)
  {
    if (out != nullptr && cap > 0)
    {
      out[0] = '\0';
    }
    return false;
  }
  std::snprintf(out, cap, "%u.%u.%u.%u", static_cast<unsigned>(octets[0]), static_cast<unsigned>(octets[1]),
                static_cast<unsigned>(octets[2]), static_cast<unsigned>(octets[3]));
  return true;
}

// Octets from the low byte up (lwIP network order on a little-endian CPU).
bool ipv4(std::uint32_t addr, char *out, std::size_t cap)
{
  const std::uint8_t octets[4] = {
    static_cast<std::uint8_t>(addr),
    static_cast<std::uint8_t>(addr >> 8),
    static_cast<std::uint8_t>(addr >> 16),
    static_cast<std::uint8_t>(addr >> 24),
  };
  return ipv4(octets, out, cap);
}

namespace
{

// Reads one part of 1-3 digits at `p` without a leading zero (except "0") into `value` (0-255); advances `p`. false
// for anything else.
bool parse_octet(const char *&p, std::uint8_t &value)
{
  unsigned v = 0;
  int digits = 0;
  while (*p >= '0' && *p <= '9')
  {
    if (digits == 3 || (digits == 1 && v == 0))
    {
      return false;
    }
    v = v * 10u + static_cast<unsigned>(*p - '0');
    ++digits;
    ++p;
  }
  if (digits == 0 || v > 255u)
  {
    return false;
  }
  value = static_cast<std::uint8_t>(v);
  return true;
}

} // namespace

// Four parts, '.' between them, the end of the text after the fourth; `out` written only on success.
bool parse_ipv4(const char *text, std::uint8_t (&out)[4])
{
  if (text == nullptr)
  {
    return false;
  }
  std::uint8_t parts[4] = {};
  const char *p = text;
  for (int i = 0; i < 4; ++i)
  {
    if (!parse_octet(p, parts[i]) || *p != (i < 3 ? '.' : '\0'))
    {
      return false;
    }
    ++p;
  }
  std::memcpy(out, parts, sizeof parts);
  return true;
}

// Octet form, then packed from the low byte up.
bool parse_ipv4(const char *text, std::uint32_t &out)
{
  std::uint8_t o[4];
  if (!parse_ipv4(text, o))
  {
    return false;
  }
  out = static_cast<std::uint32_t>(o[0]) | (static_cast<std::uint32_t>(o[1]) << 8) |
        (static_cast<std::uint32_t>(o[2]) << 16) | (static_cast<std::uint32_t>(o[3]) << 24);
  return true;
}

// Six upper-case hex pairs separated by ':'.
bool mac(const std::uint8_t *bytes, char *out, std::size_t cap)
{
  if (out == nullptr || cap < kMacCap || bytes == nullptr)
  {
    if (out != nullptr && cap > 0)
    {
      out[0] = '\0';
    }
    return false;
  }
  std::snprintf(out, cap, "%02X:%02X:%02X:%02X:%02X:%02X", static_cast<unsigned>(bytes[0]),
                static_cast<unsigned>(bytes[1]), static_cast<unsigned>(bytes[2]), static_cast<unsigned>(bytes[3]),
                static_cast<unsigned>(bytes[4]), static_cast<unsigned>(bytes[5]));
  return true;
}

namespace
{
// Value of one hex digit, or -1.
int hex_digit(char c)
{
  if (c >= '0' && c <= '9')
  {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f')
  {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F')
  {
    return c - 'A' + 10;
  }
  return -1;
}
} // namespace

// Exactly 17 characters: six pairs, five ':'; parsed into a copy so a failure leaves `out` unchanged.
bool parse_mac(const char *text, std::uint8_t (&out)[6])
{
  if (text == nullptr)
  {
    return false;
  }
  std::uint8_t tmp[6] = {};
  for (std::size_t i = 0; i < 6; ++i)
  {
    const char *p = text + i * 3;
    const int hi = hex_digit(p[0]);
    const int lo = hi < 0 ? -1 : hex_digit(p[1]);
    if (lo < 0)
    {
      return false;
    }
    const char sep = p[2];
    if ((i < 5 && sep != ':') || (i == 5 && sep != '\0'))
    {
      return false;
    }
    tmp[i] = static_cast<std::uint8_t>(hi * 16 + lo);
  }
  std::memcpy(out, tmp, sizeof tmp);
  return true;
}

// Uplink first, then the Ethernet link, then the station MAC.
void pick_report_mac(const char *status_mac, const char *eth_mac, bool has_ethernet, const std::uint8_t (&sta)[6],
                     std::uint8_t (&out)[6])
{
  if (parse_mac(status_mac, out))
  {
    return;
  }
  if (has_ethernet && parse_mac(eth_mac, out))
  {
    return;
  }
  std::memcpy(out, sta, sizeof sta);
}

// See net_text.h.
bool ap_suffix_ok(const char *s)
{
  if (s == nullptr)
  {
    return false;
  }
  std::size_t n = 0;
  for (; s[n] != '\0'; ++n)
  {
    const char ch = s[n];
    const bool alnum = (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
    if (!alnum || n + 1 >= kApSuffixCap)
    {
      return false;
    }
  }
  return n > 0;
}

// See net_text.h.
void mac_suffix(const std::uint8_t (&mac)[6], char (&out)[kApSuffixCap])
{
  std::snprintf(out, sizeof out, "%02X%02X", mac[4], mac[5]);
}

// See net_text.h.
bool ap_ssid(const char *prefix, const char *suffix, char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  out[0] = '\0';
  if (prefix == nullptr || suffix == nullptr)
  {
    return false;
  }
  const std::size_t len = std::strlen(prefix) + std::strlen(suffix);
  if (len >= cap || len > kApSsidMax)
  {
    return false;
  }
  std::snprintf(out, cap, "%s%s", prefix, suffix);
  return true;
}

// Fixed names of the owners, in enum order.
const char *scan_owner_name(ScanOwner owner)
{
  static constexpr const char *kNames[] = {"survey", "page", "reconnect", "roam", "trial"};
  const auto i = static_cast<std::uint8_t>(owner);
  return i < sizeof kNames / sizeof kNames[0] ? kNames[i] : "?";
}

// Names of WIFI_MODE_NULL..WIFI_MODE_APSTA (esp_wifi_types_generic.h).
const char *wifi_mode_name(std::uint8_t mode)
{
  static constexpr const char *kNames[] = {"off", "STA", "AP", "AP+STA"};
  return mode < sizeof kNames / sizeof kNames[0] ? kNames[mode] : "?";
}

// Names of WIFI_PS_NONE, WIFI_PS_MIN_MODEM, WIFI_PS_MAX_MODEM (esp_wifi_types_generic.h).
const char *ps_name(std::uint8_t ps)
{
  static constexpr const char *kNames[] = {"none", "min-modem", "max-modem"};
  return ps < sizeof kNames / sizeof kNames[0] ? kNames[ps] : "?";
}

// Joins the names of the set bits with '/'.
bool protocol_text(std::uint8_t bits, char *out, std::size_t cap)
{
  if (out == nullptr || cap < kProtocolCap)
  {
    if (out != nullptr && cap > 0)
    {
      out[0] = '\0';
    }
    return false;
  }
  static constexpr struct
  {
    std::uint8_t bit;
    const char *name;
  } kNames[] = {{kProto11b, "b"}, {kProto11g, "g"}, {kProto11n, "n"},  {kProtoLr, "LR"},
                {kProto11a, "a"}, {kProto11ac, "ac"}, {kProto11ax, "ax"}};
  out[0] = '\0';
  std::size_t len = 0;
  for (const auto &n : kNames)
  {
    if ((bits & n.bit) == 0)
    {
      continue;
    }
    len += static_cast<std::size_t>(std::snprintf(out + len, cap - len, "%s%s", len > 0 ? "/" : "", n.name));
  }
  if (len == 0)
  {
    std::snprintf(out, cap, "none");
  }
  return true;
}

// Names of WIFI_AUTH_OPEN..WIFI_AUTH_WPA_ENTERPRISE (esp_wifi_types_generic.h, IDF 5.5), in enum order.
const char *auth_name(std::uint8_t mode)
{
  static constexpr const char *kNames[] = {
      "open",     "WEP",       "WPA-PSK", "WPA2-PSK",     "WPA/WPA2-PSK",       "WPA2-Enterprise",
      "WPA3-PSK", "WPA2/WPA3-PSK", "WAPI-PSK", "OWE", "WPA3-Ent-192", "WPA3-EXT-PSK", "WPA3-EXT-PSK-mixed",
      "DPP",      "WPA3-Enterprise", "WPA2/WPA3-Enterprise", "WPA-Enterprise"};
  return mode < sizeof kNames / sizeof kNames[0] ? kNames[mode] : "?";
}

} // namespace net_text

namespace net_broker
{
namespace
{

constexpr char kPlain[] = "mqtt://";
constexpr char kSecure[] = "mqtts://";

// True for a character of a host name: letter, digit, '-' or '.'.
bool host_char(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.';
}

// Parses the decimal port "1".."65535" (no sign, no leading zero, nothing after).  Returns false for
// anything else.
bool parse_port(const char *text, uint16_t &out)
{
  if (text[0] < '1' || text[0] > '9')
  {
    return false;
  }
  uint32_t value = 0;
  for (const char *p = text; *p != '\0'; ++p)
  {
    if (*p < '0' || *p > '9' || p - text >= 5)
    {
      return false;
    }
    value = value * 10 + static_cast<uint32_t>(*p - '0');
  }
  if (value > 65535)
  {
    return false;
  }
  out = static_cast<uint16_t>(value);
  return true;
}

} // namespace

// Scheme, then host up to ':', then the port to the end.
bool parse_broker_url(const char *url, BrokerUrl &out)
{
  if (url == nullptr)
  {
    return false;
  }
  const char *rest = nullptr;
  if (std::strncmp(url, kSecure, sizeof kSecure - 1) == 0)
  {
    out.tls = true;
    rest = url + sizeof kSecure - 1;
  }
  else if (std::strncmp(url, kPlain, sizeof kPlain - 1) == 0)
  {
    out.tls = false;
    rest = url + sizeof kPlain - 1;
  }
  else
  {
    return false;
  }
  const char *colon = std::strchr(rest, ':');
  if (colon == nullptr || colon == rest)
  {
    return false;
  }
  const std::size_t host_len = static_cast<std::size_t>(colon - rest);
  if (host_len > kHostMax)
  {
    return false;
  }
  for (std::size_t i = 0; i < host_len; ++i)
  {
    if (!host_char(rest[i]))
    {
      return false;
    }
  }
  if (rest[0] == '.' || rest[0] == '-' || rest[host_len - 1] == '.' || rest[host_len - 1] == '-')
  {
    return false;
  }
  if (!parse_port(colon + 1, out.port))
  {
    return false;
  }
  std::memcpy(out.host, rest, host_len);
  out.host[host_len] = '\0';
  return true;
}

} // namespace net_broker
