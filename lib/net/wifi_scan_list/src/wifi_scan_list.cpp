// Wi-Fi scan result list for the network choice in the settings (see wifi_scan_list.h): one entry per SSID with its
// strongest reading, fixed capacity; the pending publication of a busy lock (NS-3). Pure logic, tested natively.

#include "wifi_scan_list.h"

#include <algorithm>
#include <cstring>

namespace wifiscan
{

namespace
{

// Progi pasków jak w typowych wskaźnikach systemów (Android/iOS).
constexpr int kBars4Dbm = -55;
constexpr int kBars3Dbm = -67;
constexpr int kBars2Dbm = -75;
constexpr int kBars1Dbm = -85;

// RSSI limited to the int8_t range.
int8_t clamp_rssi(int rssi)
{
  return static_cast<int8_t>(std::clamp(rssi, -128, 127));
}

// True when entry `n` has the SSID of `len` bytes at `ssid`.
bool same_ssid(const Network &n, const char *ssid, size_t len)
{
  return std::strlen(n.ssid) == len && std::memcmp(n.ssid, ssid, len) == 0;
}

// Writes SSID, RSSI and security into entry `n` (SSID terminated).
void assign(Network &n, const char *ssid, size_t len, int8_t rssi, bool secure)
{
  std::memcpy(n.ssid, ssid, len);
  n.ssid[len] = '\0';
  n.rssi = rssi;
  n.secure = secure;
  n.aps = 1;
}

} // namespace

// Adds one scan reading: the SSID ends at the first zero, hidden networks are skipped, a known SSID keeps its strongest
// reading and counts its access points, and on a full list the new network replaces the weakest one when it is
// stronger.
void add(Network *items, size_t &count, size_t capacity, const char *ssid, size_t ssid_len, int rssi, bool secure)
{
  if (ssid == nullptr || capacity == 0)
  {
    return;
  }
  // nazwa kończy się na pierwszym zerze (część stosów dopełnia SSID zerami)
  const void *zero = std::memchr(ssid, '\0', ssid_len);
  size_t len = zero != nullptr ? static_cast<size_t>(static_cast<const char *>(zero) - ssid) : ssid_len;
  len = std::min(len, kSsidMax);
  if (len == 0)
  {
    return; // sieć ukryta
  }
  const int8_t r = clamp_rssi(rssi);
  for (size_t i = 0; i < count; ++i)
  {
    if (same_ssid(items[i], ssid, len))
    {
      if (items[i].aps < UINT8_MAX)
      {
        ++items[i].aps;
      }
      if (r > items[i].rssi)
      {
        items[i].rssi = r;
        items[i].secure = secure;
      }
      return;
    }
  }
  if (count < capacity)
  {
    assign(items[count++], ssid, len, r, secure);
    return;
  }
  size_t weakest = 0;
  for (size_t i = 1; i < count; ++i)
  {
    if (items[i].rssi < items[weakest].rssi)
    {
      weakest = i;
    }
  }
  if (r > items[weakest].rssi)
  {
    assign(items[weakest], ssid, len, r, secure);
  }
}

// Sorts by RSSI, strongest first, equal ones by SSID.
void sort(Network *items, size_t count)
{
  std::sort(items, items + count, [](const Network &a, const Network &b) {
    if (a.rssi != b.rssi)
    {
      return a.rssi > b.rssi;
    }
    return std::strcmp(a.ssid, b.ssid) < 0;
  });
}

// Signal bars 0..4 of `rssi` with the usual phone thresholds.
uint8_t signal_bars(int rssi)
{
  if (rssi >= kBars4Dbm)
  {
    return 4;
  }
  if (rssi >= kBars3Dbm)
  {
    return 3;
  }
  if (rssi >= kBars2Dbm)
  {
    return 2;
  }
  if (rssi >= kBars1Dbm)
  {
    return 1;
  }
  return 0;
}

// Attaches the caller's list storage.
void PendingPublish::attach(Network *storage, size_t capacity)
{
  storage_ = storage;
  capacity_ = storage != nullptr ? capacity : 0;
}

// Copies the list (unless it already is the storage: a retried publication) and marks it pending.
bool PendingPublish::set(bool scanning, bool failed, const Network *list, size_t count, uint32_t at)
{
  if (list != nullptr && storage_ == nullptr)
  {
    return false;
  }
  held_ = Publication{};
  held_.scanning = scanning;
  held_.failed = failed;
  held_.at = at;
  if (list != nullptr)
  {
    const size_t n = count < capacity_ ? count : capacity_;
    if (list != storage_)
    {
      std::copy(list, list + n, storage_);
    }
    held_.has_list = true;
    held_.list = storage_;
    held_.count = n;
  }
  pending_ = true;
  return true;
}

// Hands the held publication over once.
bool PendingPublish::take(Publication &out)
{
  if (!pending_)
  {
    return false;
  }
  out = held_;
  pending_ = false;
  return true;
}

} // namespace wifiscan
