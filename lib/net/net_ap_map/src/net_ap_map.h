#pragma once

// AP map of the network module (since 0.32.0, contract section 27): the access points heard by the last full scan
// (the AP channel survey before the configuration AP starts, or a full scan of the settings page).  While the
// configuration AP runs the network list is answered from it and the Wi-Fi setup trial joins the strongest access
// point of the chosen SSID by BSSID and channel, so no radio scan takes the one radio off the AP channel.
// Pure logic without hardware; src/net/link/wifi_ap_map.cpp feeds the scan records and owns the storage.
//
// Threads: one owner, the net task; not thread-safe.

#include <cstddef>
#include <cstdint>

#include "net_wifi_roam.h"
#include "wifi_scan_list.h"

namespace ap_map
{

// One access point of the map.
struct Entry
{
  wifi_roam::Bss bss;
  int8_t second = 0; // HT40 secondary channel: +1 above, -1 below, 0 none
};

// One access point as a list row (since 0.37.0, contract section 29): NUL-terminated SSID, BSSID, primary channel,
// RSSI and whether it needs a password (anything but open, as the page scan).
struct Row
{
  char ssid[33];
  uint8_t bssid[6];
  uint8_t channel;
  int8_t rssi;
  bool secure;
};

// The map: a fixed array owned by the caller, filled between begin() and finish().
class Map
{
public:
  // Storage for `cap` entries owned by the caller (PSRAM on the products); nullptr / 0 = no map.  Clears the map.
  void attach(Entry *storage, uint8_t cap);
  // Starts a new fill: the map is emptied and invalid until finish().
  void begin();
  // Adds one access point: a known BSSID keeps its stronger reading; on a full map the new one replaces the weakest
  // entry only when it is stronger.
  void add(const Entry &e);
  // Ends the fill at `now` (ms): the map becomes valid and its age counts from here.
  void finish(uint32_t now);
  // True after finish() of a fill on attached storage.
  bool valid() const;
  // Milliseconds since finish() (unsigned, correct across the 32-bit wrap); UINT32_MAX when not valid.
  uint32_t age_ms(uint32_t now) const;
  // Entries in the map (hidden ones included).
  uint8_t count() const;
  // Entry `i` (i < count()).
  const Entry &at(uint8_t i) const;
  // The strongest access point of the SSID `ssid` (`len` bytes) whose security fits `have_password`, in `out`, and
  // the number of matching access points in `aps`; false when none (or `len` 0: hidden entries never match).
  bool best(const uint8_t *ssid, size_t len, bool have_password, Entry &out, uint16_t &aps) const;
  // The per-SSID list (hidden entries left out, strongest first) into `out[0..cap)`; returns its length.
  size_t networks(wifiscan::Network *out, size_t cap) const;
  // Every non-hidden entry as a row into `out[0..cap)`, strongest first (ties by BSSID bytes); the `cap` strongest
  // when more exist; 0 when the map is not valid.  Returns the rows written.
  size_t rows(Row *out, size_t cap) const;

private:
  Entry *storage_ = nullptr;
  uint8_t cap_ = 0;
  uint8_t count_ = 0;
  bool valid_ = false;
  uint32_t finished_ms_ = 0;
};

} // namespace ap_map
