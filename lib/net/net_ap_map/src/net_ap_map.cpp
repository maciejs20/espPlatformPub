// AP map of the network module (see net_ap_map.h): fill with the strongest reading per BSSID, the strongest access
// point of an SSID and the per-SSID list.  Pure logic, tested natively (test_net_ap_map).

#include "net_ap_map.h"

#include <cstring>

namespace ap_map
{

// Keeps the caller's storage and empties the map.
void Map::attach(Entry *storage, uint8_t cap)
{
  storage_ = storage;
  cap_ = storage != nullptr ? cap : 0;
  begin();
}

// Empties the map; it stays invalid until finish().
void Map::begin()
{
  count_ = 0;
  valid_ = false;
}

// A known BSSID keeps the stronger reading; a new one is appended or, on a full map, replaces the weakest entry when
// it is stronger.
void Map::add(const Entry &e)
{
  if (cap_ == 0)
  {
    return;
  }
  for (uint8_t i = 0; i < count_; ++i)
  {
    if (wifi_roam::same_bssid(storage_[i].bss.bssid, e.bss.bssid))
    {
      if (e.bss.rssi > storage_[i].bss.rssi)
      {
        storage_[i] = e;
      }
      return;
    }
  }
  if (count_ < cap_)
  {
    storage_[count_++] = e;
    return;
  }
  uint8_t weakest = 0;
  for (uint8_t i = 1; i < count_; ++i)
  {
    if (storage_[i].bss.rssi < storage_[weakest].bss.rssi)
    {
      weakest = i;
    }
  }
  if (e.bss.rssi > storage_[weakest].bss.rssi)
  {
    storage_[weakest] = e;
  }
}

// Marks the fill complete at `now`; without storage the map stays invalid.
void Map::finish(uint32_t now)
{
  valid_ = cap_ > 0;
  finished_ms_ = now;
}

// True after a finished fill.
bool Map::valid() const
{
  return valid_;
}

// Unsigned difference, so a wrap of the millisecond clock between finish() and now still gives the right age.
uint32_t Map::age_ms(uint32_t now) const
{
  return valid_ ? now - finished_ms_ : UINT32_MAX;
}

// Number of entries.
uint8_t Map::count() const
{
  return count_;
}

// Entry `i`.
const Entry &Map::at(uint8_t i) const
{
  return storage_[i];
}

// wifi_roam::BestPick over the entries: same SSID and fitting security; the first of equal strength stays.
bool Map::best(const uint8_t *ssid, size_t len, bool have_password, Entry &out, uint16_t &aps) const
{
  aps = 0;
  if (!valid_ || ssid == nullptr || len == 0)
  {
    return false;
  }
  wifi_roam::BestPick pick;
  pick.begin(ssid, len, have_password, nullptr);
  int found = -1;
  for (uint8_t i = 0; i < count_; ++i)
  {
    if (pick.offer(storage_[i].bss))
    {
      found = i;
    }
  }
  aps = pick.matched();
  if (found < 0)
  {
    return false;
  }
  out = storage_[found];
  return true;
}

// One wifiscan::add per named entry (secure = anything but open, as the page scan), then sorted.
size_t Map::networks(wifiscan::Network *out, size_t cap) const
{
  size_t n = 0;
  for (uint8_t i = 0; i < count_; ++i)
  {
    const wifi_roam::Bss &b = storage_[i].bss;
    if (b.ssid_len == 0)
    {
      continue;
    }
    wifiscan::add(out, n, cap, reinterpret_cast<const char *>(b.ssid), b.ssid_len, b.rssi,
                  b.auth != wifi_roam::Auth::Open);
  }
  wifiscan::sort(out, n);
  return n;
}

namespace
{

// True when `a` ranks before `b`: stronger first, then the smaller BSSID bytes.
bool ranks_before(const wifi_roam::Bss &a, const Row &b)
{
  if (a.rssi != b.rssi)
  {
    return a.rssi > b.rssi;
  }
  return std::memcmp(a.bssid, b.bssid, sizeof b.bssid) < 0;
}

// The row of one entry.
Row row_of(const wifi_roam::Bss &b)
{
  Row r{};
  std::memcpy(r.ssid, b.ssid, b.ssid_len);
  r.ssid[b.ssid_len] = '\0';
  std::memcpy(r.bssid, b.bssid, sizeof r.bssid);
  r.channel = b.channel;
  r.rssi = b.rssi;
  r.secure = b.auth != wifi_roam::Auth::Open;
  return r;
}

} // namespace

// Insertion into the sorted output: an entry that ranks below every row of a full output is skipped, otherwise the
// weakest row drops off the end.
size_t Map::rows(Row *out, size_t cap) const
{
  size_t n = 0;
  if (!valid_ || out == nullptr)
  {
    return 0;
  }
  for (uint8_t i = 0; i < count_; ++i)
  {
    const wifi_roam::Bss &b = storage_[i].bss;
    if (b.ssid_len == 0)
    {
      continue;
    }
    size_t pos = n;
    while (pos > 0 && ranks_before(b, out[pos - 1]))
    {
      --pos;
    }
    if (pos >= cap)
    {
      continue;
    }
    const size_t last = n < cap ? n : cap - 1;
    for (size_t k = last; k > pos; --k)
    {
      out[k] = out[k - 1];
    }
    out[pos] = row_of(b);
    if (n < cap)
    {
      ++n;
    }
  }
  return n;
}

} // namespace ap_map
