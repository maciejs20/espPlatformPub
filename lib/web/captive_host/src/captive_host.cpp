// Host and origin checks of HTTP requests (captive portal redirect, cross-site request guard).
// Pure logic of lib/web/captive_host; the web server calls it with header values.
#include "captive_host.h"

#include <cstring>

namespace captive
{

namespace
{

// Returns the ASCII lower-case form of `c`; other bytes unchanged.
char lower(char c)
{
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

// true = the first `a_len` bytes of `a` equal the whole string `b`, ignoring ASCII case.
bool equal_nocase(const char *a, size_t a_len, const char *b)
{
  const size_t b_len = std::strlen(b);
  if (a_len != b_len)
  {
    return false;
  }
  for (size_t i = 0; i < a_len; ++i)
  {
    if (lower(a[i]) != lower(b[i]))
    {
      return false;
    }
  }
  return true;
}

// true = `s` starts with `prefix`, ignoring ASCII case.
bool starts_nocase(const char *s, const char *prefix)
{
  const size_t n = std::strlen(prefix);
  return std::strlen(s) >= n && equal_nocase(s, n, prefix);
}

// Length of the name part of `host`: without ":port" and without the dot that ends a full DNS name ("panel.local.").
size_t host_name_len(const char *host)
{
  const char *colon = std::strchr(host, ':');
  size_t len = colon != nullptr ? static_cast<size_t>(colon - host) : std::strlen(host);
  if (len > 0 && host[len - 1] == '.')
  {
    --len;
  }
  return len;
}

// true = the first `len` bytes of `host` equal one of the non-empty names of `own`.
bool matches_own(const char *host, size_t len, const char *const *own, size_t own_count)
{
  for (size_t i = 0; i < own_count; ++i)
  {
    if (own[i] != nullptr && own[i][0] != '\0' && equal_nocase(host, len, own[i]))
    {
      return true;
    }
  }
  return false;
}

} // namespace

// Captive portal: true = Host names the panel (see the header for the rules).
bool is_own_host(const char *host, const char *const *own, size_t own_count)
{
  if (host == nullptr || host[0] == '\0' || host[0] == '[')
  {
    return true;
  }
  const size_t len = host_name_len(host);
  return len == 0 || matches_own(host, len, own, own_count);
}

// Rebinding guard: only an exact own name passes (see the header).
bool is_panel_host(const char *host, const char *const *own, size_t own_count)
{
  if (host == nullptr || host[0] == '\0' || host[0] == '[')
  {
    return false;
  }
  const size_t len = host_name_len(host);
  return len != 0 && matches_own(host, len, own, own_count);
}

// Cross-site guard: true = the request may come from the panel page (rules in the header).
bool same_origin_request(const char *origin, const char *host, const char *fetch_site)
{
  // Browsers that send Sec-Fetch-Site mark every request of another page; "same-site" is a
  // different host of the same site (e.g. another device under the same domain) – also foreign.
  if (fetch_site != nullptr && (equal_nocase(fetch_site, std::strlen(fetch_site), "cross-site") ||
                                equal_nocase(fetch_site, std::strlen(fetch_site), "same-site")))
  {
    return false;
  }
  if (origin == nullptr)
  {
    return true;
  }
  if (host == nullptr || host[0] == '\0')
  {
    return false;
  }
  const char *authority = nullptr;
  if (starts_nocase(origin, "http://"))
  {
    authority = origin + std::strlen("http://");
  }
  else if (starts_nocase(origin, "https://"))
  {
    authority = origin + std::strlen("https://");
  }
  else
  {
    return false; // "null" and unknown schemes
  }
  return equal_nocase(authority, std::strlen(authority), host);
}

// Plain comparison of the two address texts; empty never matches.
bool arrived_on_ap(const char *local_addr, const char *ap_addr)
{
  return local_addr != nullptr && ap_addr != nullptr && local_addr[0] != '\0' && std::strcmp(local_addr, ap_addr) == 0;
}

namespace
{

// One character a portal domain may hold: lower-case letter, digit, '-' or '.'.
bool domain_char_ok(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.';
}

// Domain part of a portal vhost: at least two labels, no empty label, only domain_char_ok characters.
bool portal_domain_ok(const char *domain)
{
  const size_t len = std::strlen(domain);
  if (len == 0 || domain[0] == '.' || domain[len - 1] == '.' || std::strchr(domain, '.') == nullptr ||
      std::strstr(domain, "..") != nullptr)
  {
    return false;
  }
  for (size_t i = 0; i < len; ++i)
  {
    if (!domain_char_ok(domain[i]))
    {
      return false;
    }
  }
  return true;
}

} // namespace

// Portal vhost: "<hostname>.<domain>" of a registered device (rules in the header).
bool portal_vhost_ok(bool registered, const char *vhost, const char *hostname)
{
  if (!registered || vhost == nullptr || hostname == nullptr || hostname[0] == '\0')
  {
    return false;
  }
  const size_t name_len = std::strlen(hostname);
  if (std::strncmp(vhost, hostname, name_len) != 0 || vhost[name_len] != '.')
  {
    return false;
  }
  return portal_domain_ok(vhost + name_len + 1);
}

// Rebinding guard of every request (rules in the header).
HostVerdict guard_host(const char *path, const char *host, const char *const *own, size_t own_count, bool is_get,
                       bool on_ap)
{
  if (path != nullptr && (std::strcmp(path, "/health") == 0 || std::strncmp(path, "/health/", 8) == 0))
  {
    return HostVerdict::Allow;
  }
  if (is_panel_host(host, own, own_count))
  {
    return HostVerdict::Allow;
  }
  return (is_get && on_ap) ? HostVerdict::Redirect : HostVerdict::Refuse;
}

// See captive_host.h.
HostVerdict allow_extra_host(HostVerdict verdict, const char *host, bool (*extra)(const char *))
{
  if (verdict == HostVerdict::Allow || host == nullptr || extra == nullptr)
  {
    return verdict;
  }
  return extra(host) ? HostVerdict::Allow : verdict;
}

} // namespace captive
