// AP map of the net module (since 0.32.0, contract section 27): the AP channel survey and the full scans of the
// settings page feed every record into lib/net/net_ap_map; while the configuration AP runs (or starts) the network
// list is answered from it and the Wi-Fi setup trial joins the strongest mapped access point of its SSID, so no radio
// scan takes the one radio off the AP channel.  Storage of cfg::kApMapSize entries in PSRAM on the first fill;
// kApMapSize 0 = no map (the behaviour of 0.31.0).  Built only on boards with the feature `wifi`.  Net task only.

#include "net/internal/state.h"
#include "net/link/wifi_bss.h"

#include <esp_heap_caps.h>

#include <cstring>
#include <new>

#include "app/app_config.h"
#include "core/log.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "net_ap_map.h"

namespace net::internal
{

namespace
{

// The map and its storage (allocated once, kept); the "no memory" warning is logged once per boot.  Net task only.
ap_map::Map s_map;
ap_map::Entry *s_store = nullptr;
// The map's rows before they are copied into the published net::ApRow list (PSRAM, with the published rows).
ap_map::Row *s_rows_tmp = nullptr;
static_assert(sizeof(ApRow::ssid) == sizeof(ap_map::Row::ssid) && sizeof(ApRow::bssid) == sizeof(ap_map::Row::bssid),
              "net::ApRow mirrors the fields of ap_map::Row");
bool s_no_memory_logged = false;
// A fill runs (between ap_map_begin() and ap_map_end()).
bool s_filling = false;

// Security class of an IDF authmode for the choice.
wifi_roam::Auth auth_of(wifi_auth_mode_t m)
{
  switch (m)
  {
  case WIFI_AUTH_OPEN: return wifi_roam::Auth::Open;
  case WIFI_AUTH_OWE: return wifi_roam::Auth::Owe;
  case WIFI_AUTH_WEP: return wifi_roam::Auth::Wep;
  case WIFI_AUTH_WPA_PSK: return wifi_roam::Auth::WpaPsk;
  case WIFI_AUTH_WPA2_PSK:
  case WIFI_AUTH_WPA_WPA2_PSK:
  case WIFI_AUTH_WPA3_PSK:
  case WIFI_AUTH_WPA2_WPA3_PSK:
  case WIFI_AUTH_WPA3_EXT_PSK:
  case WIFI_AUTH_WPA3_EXT_PSK_MIXED_MODE: return wifi_roam::Auth::Wpa2Psk;
  case WIFI_AUTH_ENTERPRISE:
  case WIFI_AUTH_WPA3_ENTERPRISE:
  case WIFI_AUTH_WPA2_WPA3_ENTERPRISE:
  case WIFI_AUTH_WPA_ENTERPRISE:
  case WIFI_AUTH_WPA3_ENT_192: return wifi_roam::Auth::Enterprise;
  default: return wifi_roam::Auth::Other;
  }
}

// Allocates the published row array (net::ap_list()) with the map storage; none = no list, warned once (this runs
// once, after the map storage was allocated).
void publish_rows_storage()
{
  auto *rows = static_cast<ApRow *>(heap_caps_malloc(sizeof(ApRow) * cfg::kApMapSize, psram::kCaps));
  auto *tmp = static_cast<ap_map::Row *>(heap_caps_malloc(sizeof(ap_map::Row) * cfg::kApMapSize, psram::kCaps));
  if (rows == nullptr || tmp == nullptr)
  {
    heap_caps_free(rows);
    heap_caps_free(tmp);
    LOGW(kTag, "AP map: no memory for the access point list");
    return;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(50));
  if (!lock.locked())
  {
    heap_caps_free(rows);
    heap_caps_free(tmp);
    LOGW(kTag, "AP map: lock busy, no access point list");
    return;
  }
  s_rows_tmp = tmp;
  s_ap_rows = rows;
}

// Copies the finished map into the published rows under s_mutex (a busy lock keeps the previous list).
void publish_rows(uint32_t now)
{
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(50));
  if (!lock.locked() || s_ap_rows == nullptr)
  {
    return;
  }
  const size_t n = s_map.rows(s_rows_tmp, cfg::kApMapSize);
  for (size_t i = 0; i < n; ++i)
  {
    const ap_map::Row &from = s_rows_tmp[i];
    ApRow &to = s_ap_rows[i];
    std::memcpy(to.ssid, from.ssid, sizeof to.ssid);
    std::memcpy(to.bssid, from.bssid, sizeof to.bssid);
    to.channel = from.channel;
    to.rssi = from.rssi;
    to.secure = from.secure;
  }
  s_ap_rows_n = n;
  s_ap_rows_ms = now;
  s_ap_rows_have = true;
}

// Allocates the storage on the first fill; false (warned once) when PSRAM has no room.
bool storage_ready()
{
  if (s_store != nullptr)
  {
    return true;
  }
  s_store = static_cast<ap_map::Entry *>(heap_caps_malloc(sizeof(ap_map::Entry) * cfg::kApMapSize, psram::kCaps));
  if (s_store == nullptr)
  {
    if (!s_no_memory_logged)
    {
      LOGW(kTag, "AP map: no memory, no network list on the configuration AP");
      s_no_memory_logged = true;
    }
    return false;
  }
  for (uint8_t i = 0; i < cfg::kApMapSize; ++i)
  {
    new (&s_store[i]) ap_map::Entry();
  }
  publish_rows_storage();
  s_map.attach(s_store, cfg::kApMapSize);
  return true;
}

} // namespace

// See wifi_bss.h.
wifi_roam::Bss bss_of(const wifi_ap_record_t &rec)
{
  wifi_roam::Bss b;
  b.ssid_len = static_cast<uint8_t>(strnlen(reinterpret_cast<const char *>(rec.ssid), wifi_roam::kSsidMax));
  std::memcpy(b.ssid, rec.ssid, b.ssid_len);
  std::memcpy(b.bssid, rec.bssid, sizeof b.bssid);
  b.channel = rec.primary;
  b.rssi = rec.rssi;
  b.auth = auth_of(rec.authmode);
  return b;
}

// Starts a fill of a full scan (the previous map is dropped); no-op without a map.
void ap_map_begin()
{
  if constexpr (cfg::kApMapSize == 0)
  {
    return;
  }
  s_filling = storage_ready();
  if (s_filling)
  {
    s_map.begin();
  }
}

// Adds one scan record with its HT40 secondary channel.
void ap_map_add(const wifi_ap_record_t &rec)
{
  if (!s_filling)
  {
    return;
  }
  ap_map::Entry e;
  e.bss = bss_of(rec);
  e.second = rec.second == WIFI_SECOND_CHAN_ABOVE ? 1 : (rec.second == WIFI_SECOND_CHAN_BELOW ? -1 : 0);
  s_map.add(e);
}

// Ends the fill at `now`: the map becomes valid and its age counts from here.
void ap_map_end(uint32_t now)
{
  if (!s_filling)
  {
    return;
  }
  s_filling = false;
  s_map.finish(now);
  publish_rows(now);
}

// See state.h.
bool ap_map_answers()
{
  return cfg::kApMapSize > 0 && (s_ctx.ap_on || s_ctx.ap_starting);
}

// See state.h.
bool ap_map_valid()
{
  return cfg::kApMapSize > 0 && s_map.valid();
}

// See state.h.
uint32_t ap_map_age_ms(uint32_t now)
{
  return cfg::kApMapSize > 0 ? s_map.age_ms(now) : UINT32_MAX;
}

// See state.h.
size_t ap_map_networks(wifiscan::Network *out, size_t cap)
{
  return ap_map_valid() ? s_map.networks(out, cap) : 0;
}

// See state.h.
uint8_t ap_map_count()
{
  return ap_map_valid() ? s_map.count() : 0;
}

// See state.h: the strongest mapped access point of `ssid` whose security fits.
bool ap_map_pick(const char *ssid, bool have_password, uint8_t (&bssid)[6], uint8_t &channel, int8_t &rssi,
                 uint16_t &aps)
{
  aps = 0;
  if (!ap_map_valid() || ssid == nullptr)
  {
    return false;
  }
  ap_map::Entry e;
  const auto *bytes = reinterpret_cast<const uint8_t *>(ssid);
  if (!s_map.best(bytes, strnlen(ssid, wifi_roam::kSsidMax), have_password, e, aps))
  {
    return false;
  }
  std::memcpy(bssid, e.bss.bssid, sizeof bssid);
  channel = e.bss.channel;
  rssi = e.bss.rssi;
  return true;
}

} // namespace net::internal
