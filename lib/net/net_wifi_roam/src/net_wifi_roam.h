#pragma once

// Wi-Fi station reconnect by scan and roaming of the network module (since 0.9.8): which access point of the
// configured network to join, when a lost or failed connection is tried again, and when a weak connection looks for a
// better access point of the same network.  Pure logic without hardware; src/net/link/wifi_roam.cpp reads the scan
// records, maps them to Bss and calls the driver.
//
// Threads: every function is pure or works on its own object; BestPick, Reconnector and Roamer have one owner, the net
// task (not thread-safe).

#include <cstddef>
#include <cstdint>

namespace wifi_roam
{

constexpr size_t kSsidMax = 32;   // 802.11: an SSID has at most 32 bytes
constexpr size_t kBssidBytes = 6; // a BSSID is a MAC address
// IEEE 802.11 reason code 8, "disassociated because the sending station is leaving the BSS": the station's own
// disconnect (WIFI_REASON_ASSOC_LEAVE in esp_wifi_types_generic.h); every other reason ends a connect attempt.
constexpr uint8_t kReasonAssocLeave = 8;
// Longest wait for the end of a scan: the bound of Arduino's WiFiScanClass::_scanTimeout (WiFiScan.cpp:47) that the
// settings page scan had before 0.9.8; a scan of every channel normally ends within 2 s.
constexpr uint32_t kScanDeadlineMs = 60000;

// Security of an access point, as far as the choice needs it (src maps the IDF authmode to it).
enum class Auth : uint8_t
{
  Open,       // no security
  Owe,        // opportunistic wireless encryption, joined without a password
  Wep,        // WEP: refused with a password like Arduino's minimum security WPA2_PSK (STA.cpp:231)
  WpaPsk,     // WPA (TKIP) only: refused, same reason
  Wpa2Psk,    // WPA2 or better with a pre-shared key (WPA/WPA2, WPA2, WPA3, WPA2/WPA3)
  Enterprise, // 802.1X: no credentials for it
  Other,      // anything else (WAPI, DPP, unknown)
};

// One access point of a scan.
struct Bss
{
  uint8_t ssid[kSsidMax] = {};
  uint8_t ssid_len = 0;
  uint8_t bssid[kBssidBytes] = {};
  uint8_t channel = 0;
  int8_t rssi = 0; // dBm
  Auth auth = Auth::Open;
};

// True when an access point of security `a` can be joined with the station's credentials: with a password WPA2-PSK or
// better, without one an open or OWE network.
bool auth_matches(Auth a, bool have_password);

// True when the SSID bytes `a` and `b` (each with its length, no terminating zero needed) are equal.
bool ssid_equal(const uint8_t *a, size_t a_len, const uint8_t *b, size_t b_len);

// True when both BSSIDs are the same 6 bytes.
bool same_bssid(const uint8_t *a, const uint8_t *b);

// True when a disconnect with 802.11 `reason` ends a connect attempt (every reason but the station's own leave).
bool counts_as_failure(uint8_t reason);

// Wait before the next reconnect scan after `failures` failed attempts in a row: none after a link loss (0 failures),
// then `base_ms` * 2^(failures-1), at most `max_ms`.
uint32_t backoff_ms(uint8_t failures, uint32_t base_ms, uint32_t max_ms);

// True when a candidate with `candidate_rssi` is worth leaving the current access point heard at `current_rssi`: it is
// stronger by at least `margin_db`.
bool roam_worth(int candidate_rssi, int current_rssi, uint8_t margin_db);

// Roaming in effect (since 0.62.0, run-time switch net::set_roaming): only when the product wants it and the station
// reconnects by its own scan, the compile-time requirement of roaming (a move that fails continues as that reconnect).
bool roaming_allowed(bool wanted, bool reconnect_by_scan);

// 802.11r fast transition for the next connect (since 0.62.0): ft_enabled goes into the station config only when the
// product turned it on (net::set_fast_transition), roaming is in effect, the SDK package has 802.11r
// (CONFIG_ESP_WIFI_11R_SUPPORT) and the network has a password (ESP-IDF supports FT only with a pre-shared key,
// WPA_KEY_MGMT_FT_PSK).  Whether a move then uses FT is the supplicant's choice: only to an access point of the same
// mobility domain as the current one (rsn_supp/wpa.c), otherwise a full authentication as before.
bool fast_transition_for_connect(bool ft_wanted, bool roaming_on, bool sdk_has_11r, bool has_password);

// Streaming choice of the strongest matching access point of a scan: the records are offered one by one (no list).
class BestPick
{
public:
  // Starts a new choice for the network `ssid` (`ssid_len` bytes); `have_password` decides the security; `exclude`
  // (nullable, copied) is a BSSID never chosen, the current one while roaming.
  void begin(const uint8_t *ssid, size_t ssid_len, bool have_password, const uint8_t *exclude);
  // Offers one record; true when it is the best so far.  Same SSID and matching security are required; at equal RSSI
  // the first offered stays (stable order of the scan).
  bool offer(const Bss &b);
  // True when a record was chosen.
  bool found() const;
  // The chosen record (valid only when found()).
  const Bss &best() const;
  // Number of records offered that matched (the network's access points heard, the excluded one not counted).
  uint16_t matched() const;

private:
  uint8_t ssid_[kSsidMax] = {};
  uint8_t ssid_len_ = 0;
  bool have_password_ = false;
  bool has_exclude_ = false;
  uint8_t exclude_[kBssidBytes] = {};
  bool found_ = false;
  uint16_t matched_ = 0;
  Bss best_;
};

// Timing of the reconnect by scan (cfg:: constants of the product).
struct ReconnectPolicy
{
  uint32_t backoff_base_ms;    // wait after the first failed attempt, doubled per further failure
  uint32_t backoff_max_ms;     // longest wait between two attempts
  uint32_t connect_timeout_ms; // an attempt without a connection after this time has failed
};

// What the net task does now for the reconnect.
enum class ReconnectAction : uint8_t
{
  None,      // nothing
  StartScan, // stop a running driver attempt and scan every channel for the network
};

// State of the reconnect by scan.
enum class ReconnectState : uint8_t
{
  Idle,       // connected (or not started): nothing to do
  Waiting,    // a scan follows after the backoff
  Scanning,   // a scan runs; scan_result() or scan_failed() ends it
  Connecting, // a connect attempt runs until a connection, a failure event or the timeout
};

// Reconnect state machine of the station.  Transitions (every one has a test):
//   Idle       -- step(not connected)                     --> Waiting (0 failures: scan at once; a link loss)
//   any        -- step(connected)                         --> Idle (failures reset)
//   any        -- begin_connect()                         --> Connecting
//   any        -- restart()                               --> Idle (failures reset; new settings)
//   Waiting    -- step(), backoff over, not blocked       --> Scanning (returns StartScan)
//   Scanning   -- scan_result(found)                      --> Connecting (the caller connects to the choice)
//   Scanning   -- scan_result(not found) / scan_failed()  --> Waiting (one more failure)
//   Connecting -- step(attempt_failed or timeout)         --> Waiting (one more failure)
class Reconnector
{
public:
  // constexpr: a static instance needs no start-up code.
  explicit constexpr Reconnector(const ReconnectPolicy &p) : p_(p)
  {
  }
  // One pass of the net task: `connected` the station link, `attempt_failed` a failure event arrived since the last
  // begin_connect(), `blocked` the radio may not scan now (configuration AP client, settings page scan).
  ReconnectAction step(uint32_t now, bool connected, bool attempt_failed, bool blocked);
  // A connect attempt started at `now` (settings, a scan's choice or a roaming move).
  void begin_connect(uint32_t now);
  // The scan ended: `found` an access point to join (the caller then connects and calls begin_connect()).
  void scan_result(uint32_t now, bool found);
  // The scan could not start or did not end in time.
  void scan_failed(uint32_t now);
  // Back to Idle without failures (new network settings).
  void restart();
  ReconnectState state() const;
  // Failed attempts in a row (saturates at 255).
  uint8_t failures() const;

private:
  void fail(uint32_t now);

  ReconnectPolicy p_;
  ReconnectState state_ = ReconnectState::Idle;
  uint32_t since_ms_ = 0; // start of the wait or of the attempt
  uint8_t failures_ = 0;
};

// Roaming rules (cfg:: constants of the product).
struct RoamPolicy
{
  bool enabled;
  int8_t threshold_dbm;     // weak: RSSI below this
  uint32_t hold_ms;         // weak for this long before a roam scan
  uint32_t min_interval_ms; // at most one roam scan (so at most one move) per this time
  uint32_t periodic_ms;     // also scan this long after the link came up or the last roam scan, weak or not; 0 off
};

// Weak-signal hold timer and rate limit of the roam scans.  A scan is wanted when the connection has been weak for
// hold_ms, no roam scan ran in the last min_interval_ms (across reconnects) and the device is not busy.  A strong
// reading, a lost connection or reset() end the weak period.  With periodic_ms (since 0.18.0) a scan is also wanted
// periodic_ms after the link came up or after the last roam scan, whatever the signal: a station that joined a
// fair access point still finds a much stronger one of the same network (several access points per SSID).
class Roamer
{
public:
  // constexpr: a static instance needs no start-up code.
  explicit constexpr Roamer(const RoamPolicy &p) : p_(p)
  {
  }
  // One pass: true when a roam scan should start now.  `rssi` is read only while `connected`.
  bool want_scan(uint32_t now, bool connected, int rssi, bool busy);
  // A roam scan started at `now`: the minimum interval runs from here.
  void scan_started(uint32_t now);
  // True while the connection is in a weak period.
  bool weak() const;
  // Ends the weak period (new settings, a move).
  void reset();
  // Run-time switch of the policy's `enabled` (since 0.62.0, net::set_roaming); off ends the weak period.
  void set_enabled(bool on);
  // The policy's `enabled` in effect.
  bool enabled() const;

private:
  RoamPolicy p_;
  bool weak_ = false;
  uint32_t weak_since_ms_ = 0;
  bool scanned_ = false;
  uint32_t last_scan_ms_ = 0;
  bool linked_ = false;           // the link was up at the last pass
  uint32_t periodic_ref_ms_ = 0;  // link up or last roam scan, whichever came later
};

// Restart after a long loss of the station link (since 0.18.0, cfg::kWifiLinkLossRestartMs): a driver or access
// point state that no reconnect recovers ends with a restart.  Only after the link was up once since boot (a device
// that never joined stays in its configuration AP); a client on the configuration AP postpones it.  Transitions
// (every one has a test):
//   any       -- step(connected)                              --> Up (fired cleared)
//   Up        -- step(not connected)                          --> Down, since = now
//   Down      -- step(not connected, hold)                    --> Down, since = now (false)
//   Down      -- step(not connected), now - since >= limit    --> Fired (true once)
//   NeverUp   -- step(not connected)                          --> NeverUp (false)
// limit_ms 0 turns it off.  Unsigned differences, so a wrap of `now` over UINT32_MAX is harmless.
class LinkLossRestart
{
public:
  // constexpr: a static instance needs no start-up code.
  explicit constexpr LinkLossRestart(uint32_t limit_ms) : limit_ms_(limit_ms)
  {
  }
  // One pass: true once when the device should restart now.
  bool step(uint32_t now, bool connected, bool hold);

private:
  uint32_t limit_ms_;
  bool was_up_ = false;
  bool down_ = false;
  bool fired_ = false;
  uint32_t down_since_ms_ = 0;
};

// Limit of the configuration AP client's hold on the radio (R02-01): a station scan or connect takes the one radio
// off the AP channel, so reconnects wait while a client uses the AP, but at most max_ms in a row; then one attempt
// runs and the next window starts.  Transitions (every one has a test):
//   Inactive -- blocks(no client)                        --> Inactive (false)
//   Inactive -- blocks(client)                           --> Active, start = now (true)
//   Active   -- blocks(client), now - start < max_ms     --> Active (true)
//   Active   -- blocks(client), now - start >= max_ms    --> Active (false until attempt_started)
//   Active   -- blocks(no client)                        --> Inactive (false)
//   Active   -- attempt_started(now)                     --> Active, start = now
// Unsigned differences, so a wrap of `now` over UINT32_MAX is harmless.
class ApClientPause
{
public:
  // constexpr: a static instance needs no start-up code.
  explicit constexpr ApClientPause(uint32_t max_ms) : max_ms_(max_ms)
  {
  }
  // One pass: true while the reconnect must wait for the AP client `ap_client` (a station is connected to the AP).
  bool blocks(uint32_t now, bool ap_client);
  // A reconnect attempt started at `now`: a new window of max_ms starts (only while a client is there).
  void attempt_started(uint32_t now);

private:
  uint32_t max_ms_;
  uint32_t start_ms_ = 0;
  bool active_ = false;
};

} // namespace wifi_roam
