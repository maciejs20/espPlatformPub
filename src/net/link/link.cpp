// Driver lookup of the net module's links (link.h): the table entry of each link the firmware of this board has.
// Built on every board; the Wi-Fi drivers exist only with the feature `wifi`, the Ethernet driver only with the
// feature `ethernet` (scripts/build/features.py), so each is named only under its feature.
//
// Threads: net task only (like every driver operation).

#include "net/link/link.h"

#include "bsp/board.h"

namespace net::internal
{

// The driver of `link`, or nullptr when this board's firmware has none.
const link::Driver *link::find(Link l)
{
  switch (l)
  {
  case Link::WifiSta:
  case Link::WifiAp:
    if constexpr (board::kFeatures.wifi)
    {
      return l == Link::WifiSta ? &wifi_sta() : &wifi_ap();
    }
    return nullptr;
  case Link::Eth:
    if constexpr (board::kFeatures.ethernet)
    {
      return &eth();
    }
    return nullptr;
  case Link::None: return nullptr;
  }
  return nullptr;
}

} // namespace net::internal
