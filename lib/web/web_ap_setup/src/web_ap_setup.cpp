// Offer of the Wi-Fi setup wizard (web_ap_setup.h).

#include "web_ap_setup.h"

namespace ap_setup
{

// See web_ap_setup.h.
bool offered(const Offer &in)
{
  return in.on_ap && in.board_wifi && in.uplink_wifi_or_none && (!in.uplink_up || in.trial_running);
}

} // namespace ap_setup
