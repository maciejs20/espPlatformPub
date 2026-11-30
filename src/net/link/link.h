#pragma once

// Link drivers of the net module (internal, net module only): one table of operations per network link.  The net
// task brings a link up and down through its driver, reads its state with poll() and makes the uplink's netif the
// default route.  Drivers: the Wi-Fi station (wifi_sta.cpp), the configuration access point (wifi_ap.cpp) and, on
// boards with the feature `ethernet`, the Ethernet driver of the board's interface kind: eth_rmii.cpp for
// NetKind::EthRmii (without `eth_spi`) or eth_w5500.cpp for NetKind::EthSpiW5500 (feature `eth_spi`), one of them
// built, both on the shared part eth_common.cpp; the net task picks the interface from board::kNetifs.
//
// Threads: every operation only from the net task (Wi-Fi, Ethernet and esp_netif APIs only there, project rules).
// Event callbacks of the drivers only set atomics.

#include <IPAddress.h>
#include <esp_netif.h>

#include <cstdint>

#include "board_types.h"
#include "net/net.h"

namespace net::internal::link
{

// Operations of one link driver.
struct Driver
{
  Link link;
  // Prepares the link for the board interface `netif` (once, at the net task start); false when it cannot run.
  bool (*init)(const board_model::NetIf &netif);
  // Brings the link up with the current settings (`now` = millis()).
  void (*start)(uint32_t now);
  // Takes the link down (it can be started again).
  void (*stop)();
  // Releases the link before deep sleep (radio or PHY off).
  void (*deinit)();
  // Fills `out` with the current state of the link.
  void (*poll)(LinkStatus &out);
  // The esp_netif of the link, or nullptr while it does not exist.
  esp_netif_t *(*netif)();
  // Sets the address of the interface (all zero = DHCP); false when refused.  nullptr for the access point.
  bool (*set_addr)(const IPAddress &ip, const IPAddress &gw, const IPAddress &mask, const IPAddress &dns1,
                   const IPAddress &dns2);
};

// The Wi-Fi station driver (uplink on Wi-Fi boards).  Defined only on boards with the feature `wifi`; call under
// `if constexpr (board::kFeatures.wifi)`.
const Driver &wifi_sta();
// The configuration access point driver.  Same condition as wifi_sta().
const Driver &wifi_ap();
// The Ethernet driver of the board (defined only on boards with the feature `ethernet`; call under
// `if constexpr (board::kFeatures.ethernet)`).
const Driver &eth();
// Reads the PHY registers 0-31 of the running Ethernet driver into `out`; false when the driver does not run, has no
// PHY registers or a read fails.  Same condition as eth().
bool eth_read_phy(uint16_t (&out)[kPhyRegCount]);
// Reads the W5500 PHYCFGR into `out`; false before the driver started or on a failed read.  Defined only on boards with
// `eth_spi` (eth_w5500.cpp); call under `if constexpr` of that feature.  Net task (Z-858).
bool eth_read_phycfgr(uint8_t &out);
// A PHY register read at an Ethernet link change (`up`: the link came up) for the unstable link detector (Z-747).
// Same condition as eth().
void eth_phy_link_change(const uint16_t (&regs)[kPhyRegCount], bool up, uint32_t now);
// The driver of `link`, or nullptr when the firmware has none (link.cpp).
const Driver *find(Link link);

} // namespace net::internal::link
