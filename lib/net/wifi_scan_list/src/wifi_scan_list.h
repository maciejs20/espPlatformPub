#pragma once

// Lista sieci Wi-Fi z wyniku skanowania – do wyboru sieci w konfiguracji.
//
// Jedna pozycja na SSID, niezależnie od liczby punktów dostępowych, które go
// rozgłaszają (mesh, repeatery, kilka pasm): zostaje najsilniejszy odczyt
// i zabezpieczenie z tego punktu. Sieci ukryte (pusty SSID) są pomijane – nie
// da się ich wybrać z listy. Pojemność stała (tablica wywołującego, bez
// alokacji): gdy lista jest pełna, nowa sieć wypiera najsłabszą, jeśli ma
// silniejszy sygnał.
//
// Czysta logika – testowana na PC (test/native/net/test_wifi_scan_list).
// PendingPublish keeps a scan publication that a busy lock refused until the net task retries it (NS-3).

#include <cstddef>
#include <cstdint>

namespace wifiscan
{

constexpr size_t kSsidMax = 32; // 802.11: SSID do 32 bajtów

struct Network
{
  char ssid[kSsidMax + 1] = {};
  int8_t rssi = 0; // dBm
  bool secure = false;
  uint8_t aps = 0; // access points heard for this SSID (since 0.32.0), saturating at 255
};

// Dodaje odczyt jednego punktu dostępowego do `items[0..count)`.
// `ssid` – bajty nazwy (bez wymaganego zera na końcu), dłuższe niż kSsidMax
// są przycinane; `rssi` w dBm (ograniczane do zakresu int8_t). Counts the SSID's access points in `aps`.
void add(Network *items, size_t &count, size_t capacity, const char *ssid, size_t ssid_len, int rssi,
         bool secure);

// Malejąco po sile sygnału, przy równej – alfabetycznie (stała kolejność).
void sort(Network *items, size_t count);

// Poziom sygnału 0–4 (paski) z RSSI w dBm.
uint8_t signal_bars(int rssi);

// One scan publication: the state, the list (when `has_list`) and the time of the result.
struct Publication
{
  bool scanning = false;
  bool failed = false;
  bool has_list = false;
  const Network *list = nullptr;
  size_t count = 0;
  uint32_t at = 0;
};

// The last scan publication a busy lock refused (NS-3), kept until the next try: the latest one wins, its list is
// copied into the storage the caller attached (clamped to its capacity).  One task only (the net task).
class PendingPublish
{
public:
  // Storage for `capacity` networks owned by the caller (PSRAM on the panel); nullptr / 0 = no list can be kept.
  void attach(Network *storage, size_t capacity);
  // Keeps a publication (replacing any pending one).  false when it has a list but no storage is attached.
  bool set(bool scanning, bool failed, const Network *list, size_t count, uint32_t at);
  // Returns the pending publication in `out` and clears it; false when none is pending.  `out.list` points into the
  // attached storage and stays valid until the next set().
  bool take(Publication &out);
  bool pending() const
  {
    return pending_;
  }

private:
  Network *storage_ = nullptr;
  size_t capacity_ = 0;
  Publication held_;
  bool pending_ = false;
};

} // namespace wifiscan
