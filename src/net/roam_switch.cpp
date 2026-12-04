// Run-time switches of the Wi-Fi station roaming and of 802.11r fast transition (net::set_roaming(),
// net::set_fast_transition(), since 0.62.0; contract section 17).  The product writes them from any task; the net task
// reads them (link/wifi_roam.cpp, link/wifi_sta.cpp).  Built on every board, so a product calls them without a
// feature check; without the feature `wifi` nothing reads them.

#include "net/net.h"
#include "net/internal/state.h"

#include <atomic>

#include "app/app_config.h"

namespace net
{

namespace internal
{

namespace
{

// Wanted states.  Written by any task (the product), read by the net task; module statics in internal RAM, only
// load/store.  Roaming starts at the compile-time value, fast transition off: a product that calls nothing keeps the
// behaviour of 0.61.
std::atomic<bool> s_roaming_wanted{cfg::kWifiRoamEnabled};
std::atomic<bool> s_ft_wanted{false};

} // namespace

// See state.h.
bool roaming_wanted()
{
  return s_roaming_wanted.load();
}

// See state.h.
bool fast_transition_wanted()
{
  return s_ft_wanted.load();
}

} // namespace internal

// See net.h.
bool set_roaming(bool on)
{
  if (on && !cfg::kWifiReconnectByScan)
  {
    return false;
  }
  internal::s_roaming_wanted.store(on);
  return true;
}

// See net.h.
void set_fast_transition(bool on)
{
  internal::s_ft_wanted.store(on);
}

} // namespace net
