// Wi-Fi power save mode choice and tracker (net_wifi_ps.h).

#include "net_wifi_ps.h"

namespace power
{

// Modem sleep only when wanted and no access point serves clients.
WifiPsMode wifi_ps_mode(bool power_save_wanted, bool ap_active)
{
  return power_save_wanted && !ap_active ? WifiPsMode::MinModem : WifiPsMode::None;
}

// Call needed after an interface restart, or for a new mode that has not just failed.
bool WifiPsTracker::needs_apply(WifiPsMode wanted) const
{
  if (restart_)
  {
    return true;
  }
  if (failed_ && wanted == failed_mode_)
  {
    return false;
  }
  return wanted != applied_;
}

// Records a successful call; clears the restart request and the failure.
bool WifiPsTracker::on_applied(WifiPsMode m)
{
  const bool changed = m != applied_;
  applied_ = m;
  failed_ = false;
  restart_ = false;
  return changed;
}

// Records a failed call; the applied mode stays what the radio still has.
bool WifiPsTracker::on_failed(WifiPsMode m)
{
  const bool first = !failed_ || failed_mode_ != m;
  failed_ = true;
  failed_mode_ = m;
  restart_ = false;
  return first;
}

// Interface restart: the next pass calls the driver again, also after a failure.
void WifiPsTracker::on_interface_restart()
{
  restart_ = true;
  failed_ = false;
}

// Mode of the last successful call.
WifiPsMode WifiPsTracker::applied() const
{
  return applied_;
}

// See header.
bool modem_sleep_wanted(bool power_save_request, bool light_sleep_on)
{
  return power_save_request || light_sleep_on;
}

} // namespace power
