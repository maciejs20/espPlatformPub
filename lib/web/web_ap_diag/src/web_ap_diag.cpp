// Web lines of configuration-AP clients: line budget and formats (web_ap_diag.h).

#include "web_ap_diag.h"

#include <cstdio>
#include <cstring>

namespace ap_diag
{

namespace
{

constexpr const char *kPrefix = "AP web: ";

// Returns the text of a Host verdict.
const char *verdict_text(captive::HostVerdict v)
{
  switch (v)
  {
  case captive::HostVerdict::Allow:
    return "allow";
  case captive::HostVerdict::Redirect:
    return "redirect";
  case captive::HostVerdict::Refuse:
  default:
    return "refuse";
  }
}

// Returns true when snprintf result `n` fitted into `cap`; otherwise empties `out` (cap > 0) and returns false.
bool fitted(int n, char *out, std::size_t cap)
{
  if (n >= 0 && static_cast<std::size_t>(n) < cap)
  {
    return true;
  }
  if (cap > 0)
  {
    out[0] = '\0';
  }
  return false;
}

} // namespace

// See web_ap_diag.h.
void Budget::sync_run(std::uint16_t run)
{
  if (run_known_ && run == run_)
  {
    return;
  }
  run_known_ = true;
  run_ = run;
  for (Entry &e : entries_)
  {
    e = Entry{};
  }
  next_order_ = 1;
}

// See web_ap_diag.h.
Decision Budget::take(const std::uint8_t (&ip)[4])
{
  Entry *found = nullptr;
  Entry *oldest = &entries_[0];
  for (Entry &e : entries_)
  {
    if (e.order != 0 && std::memcmp(e.ip, ip, sizeof ip) == 0)
    {
      found = &e;
      break;
    }
    if (e.order < oldest->order)
    {
      oldest = &e;
    }
  }
  if (found == nullptr)
  {
    found = oldest;
    *found = Entry{};
    std::memcpy(found->ip, ip, sizeof ip);
    found->order = next_order_++;
  }
  if (found->used < kApWebLinesPerClient)
  {
    ++found->used;
    return Decision::Log;
  }
  if (found->used == kApWebLinesPerClient)
  {
    ++found->used;
    return Decision::Suppressed;
  }
  return Decision::Drop;
}

// See web_ap_diag.h.
bool format_connected(const Peer &p, int fd, unsigned clients, unsigned limit, char *out, std::size_t cap)
{
  return fitted(std::snprintf(out, cap, "%s%u.%u.%u.%u:%u connected (fd %d, clients %u of %u)", kPrefix, p.ip[0],
                              p.ip[1], p.ip[2], p.ip[3], static_cast<unsigned>(p.port), fd, clients, limit),
                out, cap);
}

// See web_ap_diag.h.
bool format_refused(const Peer &p, unsigned limit, char *out, std::size_t cap)
{
  return fitted(std::snprintf(out, cap, "%s%u.%u.%u.%u:%u refused: no free web session (limit %u)", kPrefix, p.ip[0],
                              p.ip[1], p.ip[2], p.ip[3], static_cast<unsigned>(p.port), limit),
                out, cap);
}

// See web_ap_diag.h.
bool format_request(const std::uint8_t (&ip)[4], const char *method, const char *path, std::size_t path_len,
                    const char *host, captive::HostVerdict verdict, char *out, std::size_t cap)
{
  const int plen = static_cast<int>(path_len < kPathMax ? path_len : kPathMax);
  return fitted(std::snprintf(out, cap, "%s%u.%u.%u.%u %s %.*s host %.*s -> %s", kPrefix, ip[0], ip[1], ip[2], ip[3],
                              method, plen, path, static_cast<int>(kHostMax), host != nullptr ? host : "-",
                              verdict_text(verdict)),
                out, cap);
}

// See web_ap_diag.h.
bool format_suppressed(const std::uint8_t (&ip)[4], char *out, std::size_t cap)
{
  return fitted(std::snprintf(out, cap, "%s%u.%u.%u.%u further lines suppressed until the AP restarts", kPrefix,
                              ip[0], ip[1], ip[2], ip[3]),
                out, cap);
}

} // namespace ap_diag
