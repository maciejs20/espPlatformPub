#pragma once

// Wi-Fi transmit power limit decisions of the network module (contract section 28, since 0.37.0): the limit for the
// radio and its change-only application.  Pure logic without hardware; src/net/tx_power.cpp reads the baseline and
// calls the driver.  valid_request() and wanted() are callable from any task; TxTracker has one owner (net task).

#include <cstdint>

namespace net_tx
{

// Request "no limit of the product": the driver is left alone (the radio keeps its baseline power).
constexpr int8_t kAuto = 0;
// Range of esp_wifi_set_max_tx_power() in 0.25 dBm units (esp_wifi.h: [8, 84] = 2 dBm to 21 dBm).
constexpr int8_t kMinQdbm = 8;
constexpr int8_t kMaxQdbm = 84;

// True for kAuto or a limit inside [kMinQdbm, kMaxQdbm].
bool valid_request(int8_t request);

// Limit for the radio in 0.25 dBm units: `request` while the configuration AP is off and a limit is requested;
// `baseline` (the power read before the first driver call) when no limit is requested or the configuration AP runs
// (the rescue AP stays at full power, a low limit must not make it unreachable); 0 = leave the driver alone while
// `baseline` is still unknown (0) and no limit is requested.
int8_t wanted(int8_t request, bool ap_active, int8_t baseline);

// Change-only application of the limit, owned by the net task (not thread-safe).  Nothing is applied at the start
// (`applied()` 0).  A failed call is retried only after the wanted limit changes or the interface restarts, so a
// persistent failure is neither retried nor logged in every loop pass.
class TxTracker
{
public:
  // True when the driver must be called for `want` (never for 0): it differs from the applied limit (and did not
  // just fail), or the interface restarted since the last call.
  bool needs_apply(int8_t want) const;
  // The call for `q` succeeded.  Returns true when the applied limit changed (log it once).
  bool on_applied(int8_t q);
  // The call for `q` failed.  Returns true for the first failure of `q` (log it once).
  bool on_failed(int8_t q);
  // The Wi-Fi interface (re)started or reconnected: the wanted limit is applied again.
  void on_interface_restart();
  // Limit of the last successful call (0 = none yet).
  int8_t applied() const;

private:
  int8_t applied_ = 0;
  int8_t failed_q_ = 0;
  bool failed_ = false;
  bool restart_ = false;
};

} // namespace net_tx
