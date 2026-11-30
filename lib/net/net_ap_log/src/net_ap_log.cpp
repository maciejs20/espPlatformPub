// Log of the configuration AP's clients: reason texts, outcome, line format and the Collapser (see net_ap_log.h).

#include "net_ap_log.h"

#include <cstdio>
#include <cstring>

#include "net_text.h"
#include "net_wifi_roam.h"

namespace ap_log
{
namespace
{

// Reason codes of esp_wifi_types_generic.h (IDF 5.5.4, wifi_err_reason_t); 1-39 are IEEE 802.11 table 9-49, 200+
// are IDF's own.
constexpr uint16_t kReasonDeauthLeaving = 3;
constexpr uint16_t kReasonStaLeaving = 36;

// One reason code and its log text.
struct ReasonText
{
  uint16_t code;
  const char *text;
};

constexpr ReasonText kReasons[] = {
    {1, "unspecified"},
    {2, "authentication expired"},
    {kReasonDeauthLeaving, "client deauthenticated"},
    {4, "inactivity"},
    {5, "too many clients"},
    {6, "frame from unauthenticated client"},
    {7, "frame from unassociated client"},
    {wifi_roam::kReasonAssocLeave, "client left"},
    {9, "associated but not authenticated"},
    {13, "invalid information element"},
    {14, "MIC failure, wrong password?"},
    {15, "4-way handshake timeout, wrong password?"},
    {16, "group key update timeout"},
    {17, "handshake element differs"},
    {23, "802.1X authentication failed"},
    {34, "missing ACKs, out of range?"},
    {kReasonStaLeaving, "client leaving"},
    {39, "timeout"},
    {200, "beacon timeout"},
    {202, "authentication failed"},
    {203, "association failed"},
    {204, "handshake timeout, wrong password?"},
    {205, "connection failed"},
};

// Returns true when both events belong to the same run (MAC, kind, reason, address; aid ignored).
bool same_key(const Event &a, const Event &b)
{
  return a.kind == b.kind && a.reason == b.reason && std::memcmp(a.mac, b.mac, sizeof a.mac) == 0 &&
         std::memcmp(a.ip, b.ip, sizeof a.ip) == 0;
}

// Appends a line when there is room (bounded by kSlots + 1).
void push(Lines &out, const Event &e, uint16_t repeats, uint32_t span_ms)
{
  if (out.count < kSlots + 1)
  {
    out.items[out.count].event = e;
    out.items[out.count].repeats = repeats;
    out.items[out.count].span_ms = span_ms;
    ++out.count;
  }
}

// Writes the signal text of `rssi` with `label` ("RSSI" or "last RSSI") into `out`: "RSSI -48 dBm" or "RSSI ?".
void rssi_text(const char *label, int8_t rssi, char (&out)[24])
{
  if (rssi == kRssiUnknown)
  {
    std::snprintf(out, sizeof out, "%s ?", label);
    return;
  }
  std::snprintf(out, sizeof out, "%s %d dBm", label, static_cast<int>(rssi));
}

// Writes the event text (without the summary tail); returns the snprintf result.
int format_event(const Event &e, const char *mac, char *out, std::size_t cap)
{
  char sig[24] = {};
  rssi_text(e.kind == Kind::Connected || e.kind == Kind::IpAssigned ? "RSSI" : "last RSSI", e.rssi, sig);
  switch (e.kind)
  {
  case Kind::Connected:
    return std::snprintf(out, cap, "AP client %s connected (aid %u, %s)", mac, static_cast<unsigned>(e.aid), sig);
  case Kind::IpAssigned:
  {
    char ip[net_text::kIpv4Cap] = {};
    net_text::ipv4(e.ip, ip, sizeof ip);
    return std::snprintf(out, cap, "AP client %s got IP %s (%s)", mac, ip, sig);
  }
  case Kind::Disconnected:
    return std::snprintf(out, cap, "AP client %s %s (reason %u: %s, %s)", mac,
                         outcome(e) == Outcome::Ok ? "left" : "dropped", static_cast<unsigned>(e.reason),
                         reason_text(e.reason), sig);
  case Kind::WrongPassword:
    break;
  }
  return std::snprintf(out, cap, "AP client %s rejected: wrong password (%s)", mac, sig);
}

} // namespace

const char *reason_text(uint16_t reason)
{
  for (const auto &r : kReasons)
  {
    if (r.code == reason)
    {
      return r.text;
    }
  }
  return "unknown reason";
}

bool is_leave_reason(uint16_t reason)
{
  return reason == kReasonDeauthLeaving || reason == wifi_roam::kReasonAssocLeave || reason == kReasonStaLeaving;
}

Outcome outcome(const Event &e)
{
  switch (e.kind)
  {
  case Kind::Connected:
  case Kind::IpAssigned:
    return Outcome::Ok;
  case Kind::Disconnected:
    return is_leave_reason(e.reason) ? Outcome::Ok : Outcome::Failed;
  case Kind::WrongPassword:
    break;
  }
  return Outcome::Failed;
}

bool is_warning(const Line &l)
{
  return outcome(l.event) == Outcome::Failed;
}

bool format_line(const Line &l, char *out, std::size_t cap)
{
  if (out == nullptr || cap < kLineCap)
  {
    if (out != nullptr && cap > 0)
    {
      out[0] = '\0';
    }
    return false;
  }
  char mac[net_text::kMacCap] = {};
  net_text::mac(l.event.mac, mac, sizeof mac);
  const int n = format_event(l.event, mac, out, cap);
  if (l.repeats > 0 && n > 0 && static_cast<std::size_t>(n) < cap)
  {
    std::snprintf(out + n, cap - static_cast<std::size_t>(n), " (+%u repeats in %lu s)",
                  static_cast<unsigned>(l.repeats), static_cast<unsigned long>(l.span_ms / 1000U));
  }
  return true;
}

// See net_ap_log.h.
void RssiTable::put(const uint8_t (&mac)[6], int8_t rssi)
{
  if (rssi == kRssiUnknown)
  {
    return;
  }
  Entry *target = &entries_[0];
  for (auto &en : entries_)
  {
    if (en.used && std::memcmp(en.mac, mac, sizeof mac) == 0)
    {
      target = &en;
      break;
    }
    if (!en.used ? target->used : (target->used && en.seq < target->seq))
    {
      target = &en;
    }
  }
  target->used = true;
  std::memcpy(target->mac, mac, sizeof mac);
  target->rssi = rssi;
  target->seq = ++seq_;
}

// See net_ap_log.h.
int8_t RssiTable::get(const uint8_t (&mac)[6]) const
{
  for (const auto &en : entries_)
  {
    if (en.used && std::memcmp(en.mac, mac, sizeof mac) == 0)
    {
      return en.rssi;
    }
  }
  return kRssiUnknown;
}

// See net_ap_log.h.
void RssiTable::clear()
{
  for (auto &en : entries_)
  {
    en = Entry{};
  }
  seq_ = 0;
}

// Rule 1: a client whose outcome changed ends its runs of the other outcome (summary when they had repeats).
void Collapser::end_other_outcomes(const Event &e, Lines &out)
{
  const Outcome now_outcome = outcome(e);
  for (auto &s : slots_)
  {
    if (s.used && std::memcmp(s.event.mac, e.mac, sizeof e.mac) == 0 && outcome(s.event) != now_outcome)
    {
      if (s.repeats > 0)
      {
        push(out, s.event, s.repeats, s.last_ms - s.first_ms);
      }
      s.used = false;
    }
  }
}

// Returns the used slot with the same run key, or nullptr.
Collapser::Slot *Collapser::find_same_key(const Event &e)
{
  for (auto &s : slots_)
  {
    if (s.used && same_key(s.event, e))
    {
      return &s;
    }
  }
  return nullptr;
}

// Returns a free slot, else evicts the least recently used one (summary when it had repeats).
Collapser::Slot &Collapser::take_slot(Lines &out)
{
  Slot *oldest = &slots_[0];
  for (auto &s : slots_)
  {
    if (!s.used)
    {
      return s;
    }
    // Unsigned age compare: the slot not seen for the longest time (millis may wrap between them).
    if (s.last_ms - oldest->last_ms > UINT32_MAX / 2U)
    {
      oldest = &s;
    }
  }
  if (oldest->repeats > 0)
  {
    push(out, oldest->event, oldest->repeats, oldest->last_ms - oldest->first_ms);
  }
  oldest->used = false;
  return *oldest;
}

Lines Collapser::on_event(const Event &e, uint32_t now)
{
  Lines out;
  end_other_outcomes(e, out);
  Slot *same = find_same_key(e);
  if (same != nullptr)
  {
    if (now - same->first_ms < kRepeatWindowMs)
    {
      if (same->repeats < UINT16_MAX)
      {
        ++same->repeats;
      }
      same->last_ms = now;
      return out;
    }
    if (same->repeats > 0)
    {
      // Window passed before a tick: summary of the run so far, the run goes on with this event counted.
      push(out, same->event, same->repeats, same->last_ms - same->first_ms);
      same->first_ms = now;
      same->last_ms = now;
      same->repeats = 1;
      return out;
    }
    same->used = false;
  }
  Slot &s = take_slot(out);
  s.used = true;
  s.event = e;
  s.first_ms = now;
  s.last_ms = now;
  s.repeats = 0;
  push(out, e, 0, 0);
  return out;
}

Lines Collapser::on_tick(uint32_t now)
{
  Lines out;
  for (auto &s : slots_)
  {
    if (!s.used || now - s.first_ms < kRepeatWindowMs)
    {
      continue;
    }
    if (s.repeats > 0)
    {
      push(out, s.event, s.repeats, s.last_ms - s.first_ms);
      s.first_ms = now;
      s.repeats = 0;
    }
    else
    {
      s.used = false;
    }
  }
  return out;
}

Lines Collapser::flush()
{
  Lines out;
  for (auto &s : slots_)
  {
    if (s.used && s.repeats > 0)
    {
      push(out, s.event, s.repeats, s.last_ms - s.first_ms);
    }
    s.used = false;
  }
  return out;
}

// Header first, then one "; <mac> <rssi> dBm" per client while it fits with room for the " +<k>" tail.
bool format_stats(const Stats &st, const StatsClient *list, std::size_t n, char *out, std::size_t cap)
{
  if (out == nullptr || cap < kStatsCap)
  {
    if (out != nullptr && cap > 0)
    {
      out[0] = '\0';
    }
    return false;
  }
  int len = std::snprintf(out, cap, "AP stats: %u clients, ch %u, PS %s, internal heap %lu B (largest %lu B)",
                          static_cast<unsigned>(st.clients), static_cast<unsigned>(st.channel),
                          st.ps != nullptr ? st.ps : "?", static_cast<unsigned long>(st.heap_free),
                          static_cast<unsigned long>(st.heap_largest));
  constexpr std::size_t kTailRoom = 6; // " +255" and the NUL
  std::size_t i = 0;
  for (; list != nullptr && i < n; ++i)
  {
    char item[40];
    const StatsClient &c = list[i];
    char rssi[8];
    if (c.rssi == kRssiUnknown)
    {
      std::snprintf(rssi, sizeof rssi, "?");
    }
    else
    {
      std::snprintf(rssi, sizeof rssi, "%d", static_cast<int>(c.rssi));
    }
    const int item_len = std::snprintf(item, sizeof item, "; %02X:%02X:%02X:%02X:%02X:%02X %s dBm", c.mac[0], c.mac[1],
                                       c.mac[2], c.mac[3], c.mac[4], c.mac[5], rssi);
    if (static_cast<std::size_t>(len + item_len) + kTailRoom > cap)
    {
      break;
    }
    std::memcpy(out + len, item, static_cast<std::size_t>(item_len) + 1);
    len += item_len;
  }
  if (i < n)
  {
    std::snprintf(out + len, cap - static_cast<std::size_t>(len), " +%u", static_cast<unsigned>(n - i));
  }
  return true;
}

} // namespace ap_log
