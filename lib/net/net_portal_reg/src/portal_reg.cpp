// startupPortal registration contract of the panel: texts, checks and the heartbeat schedule (see portal_reg.h).

#include "portal_reg.h"

#include <ms_clock.h>

#include <cstdio>
#include <cstring>

namespace portal_reg
{

namespace
{

constexpr char kScheme[] = "http://";
constexpr size_t kSchemeLen = sizeof(kScheme) - 1;
// Jitter of every delay: +-1/kJitterDivisor (10 %, portalAgent jittered()).
constexpr uint32_t kJitterDivisor = 10;
// Largest port number.
constexpr uint32_t kPortMax = 65535;
// Decimal digits of the largest port.
constexpr size_t kPortDigitsMax = 5;
// Printable ASCII without space: the token characters.
constexpr char kTokenFirst = 0x21;
constexpr char kTokenLast = 0x7e;

// True for a character of a registry host (DNS name or IPv4 literal).
bool host_char(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
}

// True when `p` is the end of the URL or a single trailing '/'.
bool url_end(const char *p)
{
  return *p == '\0' || (p[0] == '/' && p[1] == '\0');
}

// Parses the decimal port after ':' up to the end or a single trailing '/'.  False for no digits, 0, above kPortMax
// or another character.
bool parse_port(const char *p, uint16_t &port)
{
  uint32_t value = 0;
  size_t digits = 0;
  for (; *p >= '0' && *p <= '9'; ++p)
  {
    value = value * 10U + static_cast<uint32_t>(*p - '0');
    if (++digits > kPortDigitsMax || value > kPortMax)
    {
      return false;
    }
  }
  if (digits == 0 || value == 0 || !url_end(p))
  {
    return false;
  }
  port = static_cast<uint16_t>(value);
  return true;
}

// Copies `src` into `out` of `out_len` bytes; false and `out` empty when it does not fit.
bool copy_fit(const char *src, char *out, size_t out_len)
{
  const size_t n = std::strlen(src);
  if (n >= out_len)
  {
    out[0] = '\0';
    return false;
  }
  std::memcpy(out, src, n + 1);
  return true;
}

// True when `s` can be written into a JSON string as it is: not null, no control character, quote or backslash.
bool json_plain(const char *s)
{
  if (s == nullptr)
  {
    return false;
  }
  for (; *s != '\0'; ++s)
  {
    const unsigned char c = static_cast<unsigned char>(*s);
    if (c < 0x20 || c == '"' || c == '\\')
    {
      return false;
    }
  }
  return true;
}

// The allocator of a JSON document: `alloc`, or the ArduinoJson default for nullptr (a document must not get null).
ArduinoJson::Allocator *pick(ArduinoJson::Allocator *alloc)
{
  return alloc != nullptr ? alloc : ArduinoJson::detail::DefaultAllocator::instance();
}

} // namespace

// Slug rule ^[a-z0-9][a-z0-9-]{0,30}$.
bool slug_valid(const char *slug)
{
  if (slug == nullptr || slug[0] == '\0' || slug[0] == '-')
  {
    return false;
  }
  size_t n = 0;
  for (; slug[n] != '\0'; ++n)
  {
    const char c = slug[n];
    if (n >= kSlugMax || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
    {
      return false;
    }
  }
  return true;
}

// "http://host[:port][/]" into `out` (see portal_reg.h).
bool parse_registry_url(const char *url, RegistryUrl &out)
{
  if (url == nullptr || std::strlen(url) > kUrlMax || std::strncmp(url, kScheme, kSchemeLen) != 0)
  {
    return false;
  }
  const char *p = url + kSchemeLen;
  size_t host_len = 0;
  while (host_char(p[host_len]))
  {
    ++host_len;
  }
  if (host_len == 0 || host_len > kHostMax)
  {
    return false;
  }
  std::memcpy(out.host, p, host_len);
  out.host[host_len] = '\0';
  p += host_len;
  if (*p == ':')
  {
    return parse_port(p + 1, out.port);
  }
  out.port = kRegistryPort;
  return url_end(p);
}

// Empty or a valid registry URL.
bool url_setting_valid(const char *url)
{
  RegistryUrl parsed;
  return url != nullptr && (url[0] == '\0' || parse_registry_url(url, parsed));
}

// Empty or 1..kTokenMax characters 0x21..0x7E.
bool token_setting_valid(const char *token)
{
  if (token == nullptr)
  {
    return false;
  }
  for (size_t n = 0; token[n] != '\0'; ++n)
  {
    if (n >= kTokenMax || token[n] < kTokenFirst || token[n] > kTokenLast)
    {
      return false;
    }
  }
  return true;
}

// See portal_reg.h: the token only to the registry the operator configured.
bool send_token(bool url_configured, bool token_set)
{
  return url_configured && token_set;
}

// "http://host:port" into `buf`.
size_t format_base_url(const RegistryUrl &url, char *buf, size_t len)
{
  if (buf == nullptr || len == 0)
  {
    return 0;
  }
  const int written = std::snprintf(buf, len, "%s%s:%u", kScheme, url.host, static_cast<unsigned>(url.port));
  // A negative result (encoding error) turns into a huge size_t and is refused like a text that does not fit.
  if (static_cast<size_t>(written) >= len)
  {
    buf[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(written);
}

// The product's fixed name with the registration port.
bool discovery_candidate(const char *host, RegistryUrl &out)
{
  if (host == nullptr)
  {
    return false;
  }
  size_t n = 0;
  while (host_char(host[n]) && n <= kHostMax)
  {
    ++n;
  }
  if (n == 0 || n > kHostMax || host[n] != '\0')
  {
    return false;
  }
  std::memcpy(out.host, host, n + 1);
  out.port = kRegistryPort;
  return true;
}

// Loopback or RFC 1918 (host order).
bool private_ipv4(uint32_t ip)
{
  const uint32_t a = ip >> 24;
  const uint32_t b = (ip >> 16) & 0xffu;
  return a == 127 || a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168);
}

// The portalAgent body (agent/index.cjs `body`, same key order) with the panel's fixed fields, written as text: every
// value is checked to need no JSON escape.
size_t build_register_body(const Registration &reg, char *buf, size_t len)
{
  if (buf == nullptr || len == 0)
  {
    return 0;
  }
  buf[0] = '\0';
  if (!json_plain(reg.slug) || !json_plain(reg.name) || !json_plain(reg.target_host) || !json_plain(reg.version) ||
      !json_plain(reg.description))
  {
    return 0;
  }
  const int written = std::snprintf(
      buf, len,
      "{\"slug\":\"%s\",\"name\":\"%s\",\"description\":\"%s\",\"group\":\"%s\",\"icon\":\"%s\","
      "\"target\":{\"scheme\":\"http\",\"host\":\"%s\",\"port\":%u},\"health\":{\"mode\":\"http\",\"path\":\"%s\"},"
      "\"link\":true,\"route\":true,\"meta\":{\"version\":\"%s\",\"container\":\"\"}}",
      reg.slug, reg.name, reg.description, kGroup, kIcon, reg.target_host, static_cast<unsigned>(kPanelPort), kHealthPath,
      reg.version);
  // A negative result (encoding error) turns into a huge size_t and is refused like a body that does not fit.
  if (static_cast<size_t>(written) >= len)
  {
    buf[0] = '\0';
    return 0;
  }
  return static_cast<size_t>(written);
}

// {"service":"startupPortal", ...}.
bool is_portal_ping(const char *body, size_t len, ArduinoJson::Allocator *alloc)
{
  if (body == nullptr || len == 0)
  {
    return false;
  }
  JsonDocument filter(pick(alloc));
  filter["service"] = true;
  JsonDocument doc(pick(alloc));
  if (deserializeJson(doc, body, len, DeserializationOption::Filter(filter)) != DeserializationError::Ok)
  {
    return false;
  }
  const char *service = doc["service"] | "";
  return std::strcmp(service, kPingService) == 0;
}

// `hostname`, else `record.hostname` of a registration answer.
bool extract_vhost(const char *body, size_t len, char *out, size_t out_len, ArduinoJson::Allocator *alloc)
{
  if (out == nullptr || out_len == 0)
  {
    return false;
  }
  out[0] = '\0';
  if (body == nullptr || len == 0)
  {
    return false;
  }
  JsonDocument filter(pick(alloc));
  filter["hostname"] = true;
  filter["record"]["hostname"] = true;
  JsonDocument doc(pick(alloc));
  if (deserializeJson(doc, body, len, DeserializationOption::Filter(filter)) != DeserializationError::Ok)
  {
    return false;
  }
  const char *name = doc["hostname"] | "";
  if (name[0] == '\0')
  {
    name = doc["record"]["hostname"] | "";
  }
  return name[0] != '\0' && copy_fit(name, out, out_len);
}

// 200, 409.
bool is_registered_status(int status)
{
  return status == 200 || status == 409;
}

// 400, 401, 403, 503.
bool is_permanent_status(int status)
{
  return status == 400 || status == 401 || status == 403 || status == 503;
}

// Heartbeat or backoff, +-10 %.
uint32_t next_delay_ms(uint32_t fail_count, uint32_t random32)
{
  uint32_t base = kHeartbeatMs;
  if (fail_count > 0)
  {
    const uint32_t shift = (fail_count - 1U < kBackoffMaxShift) ? fail_count - 1U : kBackoffMaxShift;
    const uint32_t backoff = kBackoffBaseMs << shift;
    base = (backoff < kHeartbeatMs) ? backoff : kHeartbeatMs;
  }
  const uint32_t jitter = base / kJitterDivisor;
  return base - jitter + random32 % (2U * jitter + 1U);
}

// API names in the order of State.
const char *state_name(State s)
{
  static constexpr const char *kNames[] = {"disabled",  "waiting",    "bad_slug", "bad_address", "searching",
                                           "not_found", "registered", "rejected", "error"};
  const auto i = static_cast<size_t>(s);
  return i < sizeof(kNames) / sizeof(kNames[0]) ? kNames[i] : "error";
}

// Back to idle on the next poll.
void Scheduler::reset()
{
  armed_ = false;
  registry_known_ = false;
  fails_ = 0;
  addr_fails_ = 0;
  http_ = 0;
}

// Idle state `s`.
void Scheduler::idle(State s)
{
  state_ = s;
  reset();
}

// Conditions first, then the first attempt, an address change and the due attempt.
Action Scheduler::poll(uint32_t now, const Input &in)
{
  if (!in.enabled)
  {
    idle(State::Disabled);
    return Action::None;
  }
  if (!in.uplink_up || in.ip == 0)
  {
    idle(State::Waiting);
    return Action::None;
  }
  if (!in.slug_ok)
  {
    idle(State::BadSlug);
    return Action::None;
  }
  if (!private_ipv4(in.ip))
  {
    idle(State::BadAddress);
    return Action::None;
  }
  if (!armed_)
  {
    armed_ = true;
    state_ = State::Searching;
    last_ip_ = in.ip;
    next_ms_ = now + kFirstDelayMs;
    return Action::None;
  }
  // A new address moves the target: register again at once instead of at the next heartbeat.
  if (in.ip != last_ip_)
  {
    last_ip_ = in.ip;
    next_ms_ = now;
  }
  if (!ms_clock::reached(now, next_ms_))
  {
    return Action::None;
  }
  return (!in.url_configured && !registry_known_) ? Action::Discover : Action::Register;
}

// Found: register on the next poll; not found: backoff.
bool Scheduler::discovery_done(bool found, uint32_t now, uint32_t random32)
{
  if (found)
  {
    // A new address starts its own failure count: rediscovery and backoff count only its failures (A2-06, Z-861).
    registry_known_ = true;
    addr_fails_ = 0;
    next_ms_ = now;
    return true;
  }
  const bool changed = state_ != State::NotFound;
  ++fails_;
  state_ = State::NotFound;
  http_ = 0;
  next_ms_ = now + next_delay_ms(fails_, random32);
  return changed;
}

// Registered, permanent error or failure with backoff and rediscovery.
bool Scheduler::register_done(int http_status, uint32_t now, uint32_t random32)
{
  const State before = state_;
  http_ = http_status;
  if (is_registered_status(http_status))
  {
    fails_ = 0;
    addr_fails_ = 0;
    state_ = State::Registered;
    next_ms_ = now + next_delay_ms(0, random32);
    return before != State::Registered;
  }
  ++fails_;
  if (is_permanent_status(http_status))
  {
    // The portal answered: the address is right, so no rediscovery; the next try after the full interval.
    state_ = State::Rejected;
    addr_fails_ = 0;
    next_ms_ = now + next_delay_ms(0, random32);
  }
  else
  {
    state_ = State::Error;
    ++addr_fails_;
    if (registry_known_ && addr_fails_ % kRediscoverAfterFails == 0)
    {
      registry_known_ = false;
    }
    next_ms_ = now + next_delay_ms(addr_fails_, random32);
  }
  return before != state_ || (fails_ & (fails_ - 1U)) == 0;
}

} // namespace portal_reg
