#pragma once

// Wi-Fi power save decisions of the network module: the mode for the radio and its change-only application.  Pure
// logic without hardware; src/net/power_save.cpp maps the mode to the IDF type and calls the driver.  The namespace
// stays `power` (no symbol changes, Z-927).  wifi_ps_mode() is callable from any task; WifiPsTracker has one owner.

#include <cstdint>

namespace power
{

// Wi-Fi power save mode the network module puts on the radio (mapped to the IDF type in src/net).
enum class WifiPsMode : uint8_t
{
  None = 0, // radio always awake
  MinModem, // modem sleep between DTIM beacons
};

// Mode for the radio: modem sleep only when the power profile wants it and the configuration access
// point is off (the AP needs the radio awake for its clients).
WifiPsMode wifi_ps_mode(bool power_save_wanted, bool ap_active);

// Modem sleep wanted (since 0.62.0): by the power manager's request or while automatic light sleep is on
// (cpu_clock::set_light_sleep; the station must sleep between beacons for the chip to sleep).
bool modem_sleep_wanted(bool power_save_request, bool light_sleep_on);

// Change-only application of the Wi-Fi power save mode, owned by the net task (not thread-safe).
// The radio starts without power save (`applied()` None, the start-up state of the net task).
// A failed call is retried only after the wanted mode changes or the interface restarts, so a
// persistent failure is neither retried nor logged in every loop pass.
class WifiPsTracker
{
public:
  // True when the driver must be called for `wanted`: it differs from the applied mode (and did not
  // just fail), or the interface restarted since the last call.
  bool needs_apply(WifiPsMode wanted) const;
  // The call for `m` succeeded.  Returns true when the applied mode changed (log it once).
  bool on_applied(WifiPsMode m);
  // The call for `m` failed.  Returns true for the first failure of `m` (log it once).
  bool on_failed(WifiPsMode m);
  // The Wi-Fi interface (re)started or reconnected: the wanted mode is applied again.
  void on_interface_restart();
  // Mode in effect on the radio (last successful call).
  WifiPsMode applied() const;

private:
  WifiPsMode applied_ = WifiPsMode::None;
  WifiPsMode failed_mode_ = WifiPsMode::None;
  bool failed_ = false;
  bool restart_ = false;
};

} // namespace power
