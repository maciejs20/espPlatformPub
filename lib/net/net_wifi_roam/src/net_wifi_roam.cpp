// Wi-Fi reconnect by scan and roaming decisions (net_wifi_roam.h).

#include "net_wifi_roam.h"

#include <cstring>

namespace wifi_roam
{

// With a password WPA2-PSK or better (Arduino's minimum security when a passphrase is given, STA.cpp:396); without
// one only networks joined without a password.
bool auth_matches(Auth a, bool have_password)
{
  if (have_password)
  {
    return a == Auth::Wpa2Psk;
  }
  return a == Auth::Open || a == Auth::Owe;
}

// Equal lengths and bytes.
bool ssid_equal(const uint8_t *a, size_t a_len, const uint8_t *b, size_t b_len)
{
  return a_len == b_len && (a_len == 0 || std::memcmp(a, b, a_len) == 0);
}

// Byte compare of two MAC addresses.
bool same_bssid(const uint8_t *a, const uint8_t *b)
{
  return std::memcmp(a, b, kBssidBytes) == 0;
}

// Only the station's own leave is not a failure.
bool counts_as_failure(uint8_t reason)
{
  return reason != kReasonAssocLeave;
}

// Doubling from base_ms, capped; the shift stops at the cap so it never overflows.
uint32_t backoff_ms(uint8_t failures, uint32_t base_ms, uint32_t max_ms)
{
  if (failures == 0)
  {
    return 0;
  }
  uint64_t d = base_ms;
  for (uint8_t i = 1; i < failures && d < max_ms; ++i)
  {
    d *= 2;
  }
  return d < max_ms ? static_cast<uint32_t>(d) : max_ms;
}

// Candidate stronger by the margin or more.
bool roam_worth(int candidate_rssi, int current_rssi, uint8_t margin_db)
{
  return candidate_rssi >= current_rssi + static_cast<int>(margin_db);
}

// Stores the network and the excluded BSSID; no choice yet.
void BestPick::begin(const uint8_t *ssid, size_t ssid_len, bool have_password, const uint8_t *exclude)
{
  ssid_len_ = static_cast<uint8_t>(ssid_len < kSsidMax ? ssid_len : kSsidMax);
  std::memcpy(ssid_, ssid, ssid_len_);
  have_password_ = have_password;
  has_exclude_ = exclude != nullptr;
  if (has_exclude_)
  {
    std::memcpy(exclude_, exclude, kBssidBytes);
  }
  found_ = false;
  matched_ = 0;
  best_ = Bss{};
}

// Filters by SSID, security and the excluded BSSID, then keeps the strongest.
bool BestPick::offer(const Bss &b)
{
  if (!ssid_equal(b.ssid, b.ssid_len, ssid_, ssid_len_) || !auth_matches(b.auth, have_password_) ||
      (has_exclude_ && same_bssid(b.bssid, exclude_)))
  {
    return false;
  }
  if (matched_ < UINT16_MAX)
  {
    ++matched_;
  }
  if (found_ && b.rssi <= best_.rssi)
  {
    return false;
  }
  best_ = b;
  found_ = true;
  return true;
}

// A record was chosen.
bool BestPick::found() const
{
  return found_;
}

// The chosen record.
const Bss &BestPick::best() const
{
  return best_;
}

// Matching records offered.
uint16_t BestPick::matched() const
{
  return matched_;
}

// See the transition table in the header.
ReconnectAction Reconnector::step(uint32_t now, bool connected, bool attempt_failed, bool blocked)
{
  if (connected)
  {
    state_ = ReconnectState::Idle;
    failures_ = 0;
    return ReconnectAction::None;
  }
  switch (state_)
  {
  case ReconnectState::Idle:
    // A link loss: the first scan at once.
    state_ = ReconnectState::Waiting;
    since_ms_ = now;
    break;
  case ReconnectState::Connecting:
    if (attempt_failed || now - since_ms_ >= p_.connect_timeout_ms)
    {
      fail(now);
    }
    return ReconnectAction::None;
  case ReconnectState::Scanning:
    return ReconnectAction::None;
  case ReconnectState::Waiting:
    break;
  }
  if (blocked || now - since_ms_ < backoff_ms(failures_, p_.backoff_base_ms, p_.backoff_max_ms))
  {
    return ReconnectAction::None;
  }
  state_ = ReconnectState::Scanning;
  since_ms_ = now;
  return ReconnectAction::StartScan;
}

// An attempt runs from now.
void Reconnector::begin_connect(uint32_t now)
{
  state_ = ReconnectState::Connecting;
  since_ms_ = now;
}

// Found: the caller connects (begin_connect); not found: one more failure.
void Reconnector::scan_result(uint32_t now, bool found)
{
  if (found)
  {
    begin_connect(now);
  }
  else
  {
    fail(now);
  }
}

// The scan did not give a result.
void Reconnector::scan_failed(uint32_t now)
{
  fail(now);
}

// New settings: nothing pending.
void Reconnector::restart()
{
  state_ = ReconnectState::Idle;
  failures_ = 0;
}

// Current state.
ReconnectState Reconnector::state() const
{
  return state_;
}

// Failures in a row.
uint8_t Reconnector::failures() const
{
  return failures_;
}

// One more failure; the backoff wait starts now.
void Reconnector::fail(uint32_t now)
{
  if (failures_ < UINT8_MAX)
  {
    ++failures_;
  }
  state_ = ReconnectState::Waiting;
  since_ms_ = now;
}

// Weak = RSSI strictly below the threshold; the hold time and the minimum interval are inclusive.
// The periodic interval runs from the later of link up and the last roam scan (inclusive).
bool Roamer::want_scan(uint32_t now, bool connected, int rssi, bool busy)
{
  if (!p_.enabled || !connected)
  {
    weak_ = false;
    linked_ = false;
    return false;
  }
  if (!linked_)
  {
    linked_ = true;
    periodic_ref_ms_ = now;
  }
  const bool periodic_due = p_.periodic_ms > 0 && now - periodic_ref_ms_ >= p_.periodic_ms;
  if (rssi >= p_.threshold_dbm)
  {
    weak_ = false;
    return !busy && periodic_due;
  }
  if (!weak_)
  {
    weak_ = true;
    weak_since_ms_ = now;
  }
  if (busy)
  {
    return false;
  }
  if (periodic_due)
  {
    return true;
  }
  if (now - weak_since_ms_ < p_.hold_ms)
  {
    return false;
  }
  return !scanned_ || now - last_scan_ms_ >= p_.min_interval_ms;
}

// The minimum interval runs from the scan start.
void Roamer::scan_started(uint32_t now)
{
  scanned_ = true;
  last_scan_ms_ = now;
  periodic_ref_ms_ = now;
}

// In a weak period.
bool Roamer::weak() const
{
  return weak_;
}

// The weak period ends; the rate limit stays.
void Roamer::reset()
{
  weak_ = false;
}

// See header.
void Roamer::set_enabled(bool on)
{
  p_.enabled = on;
  if (!on)
  {
    weak_ = false;
    linked_ = false;
  }
}

// See header.
bool Roamer::enabled() const
{
  return p_.enabled;
}

// See header.
bool roaming_allowed(bool wanted, bool reconnect_by_scan)
{
  return wanted && reconnect_by_scan;
}

// See header.
bool fast_transition_for_connect(bool ft_wanted, bool roaming_on, bool sdk_has_11r, bool has_password)
{
  return ft_wanted && roaming_on && sdk_has_11r && has_password;
}

// See header: a client that just arrived opens the window; inside it the reconnect waits.
bool ApClientPause::blocks(uint32_t now, bool ap_client)
{
  if (!ap_client)
  {
    active_ = false;
    return false;
  }
  if (!active_)
  {
    active_ = true;
    start_ms_ = now;
  }
  return now - start_ms_ < max_ms_;
}

// See header.
void ApClientPause::attempt_started(uint32_t now)
{
  start_ms_ = now;
}

// See the header for the transitions.
bool LinkLossRestart::step(uint32_t now, bool connected, bool hold)
{
  if (connected)
  {
    was_up_ = true;
    down_ = false;
    fired_ = false;
    return false;
  }
  if (limit_ms_ == 0 || !was_up_ || fired_)
  {
    return false;
  }
  if (!down_ || hold)
  {
    down_ = true;
    down_since_ms_ = now;
    return false;
  }
  if (now - down_since_ms_ < limit_ms_)
  {
    return false;
  }
  fired_ = true;
  return true;
}

} // namespace wifi_roam
