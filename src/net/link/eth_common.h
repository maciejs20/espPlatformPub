#pragma once

// Ethernet link code shared by the board's Ethernet chip drivers (internal, net module only): the RMII driver
// (eth_rmii.cpp, NetKind::EthRmii) and the W5500 driver (eth_w5500.cpp, NetKind::EthSpiW5500, feature `eth_spi`).
// Both run the Arduino ETH class; only the chip check and the ETH.begin() call differ.  This part holds the Network
// event counters, the start with its bounded retries, stop, poll, netif, the address, the PHY register read and the
// unstable link detector (Z-747).  Built on every board with the feature `ethernet` (scripts/build/features.py).
//
// Threads: every function only from the net task; the Network event callback (registered here) only sets atomics.

#include <IPAddress.h>
#include <esp_netif.h>

#include <cstdint>

#include "net/link/link.h"

namespace net::internal::eth_common
{

// Chip part of a start: ETH.begin() of the chip with the board values; true when the chip answered.
using BeginFn = bool (*)();
// Chip part of a failed start: logs the chip, its pins, `attempt` of `attempts` and whether it is retried later.
using FailLogFn = void (*)(uint8_t attempt, uint8_t attempts, bool final);

// Registers the Network event callback of the Ethernet link (once, from the chip driver's init).
void register_events();
// Marks the driver as failed for good (an interface the chip driver does not support): poll() then reports
// LinkFault::PhyNotFound and start() does nothing.
void mark_failed();
// Start with the chip's `begin`: bounded retries cfg::kEthStartAttempts, cfg::kEthStartRetryMs apart (a chip that
// answers late at power-on); a failed begin is cleaned up with ETH.end() and logged by `log_fail`; after the last one
// the failure is final.  On success: boot memory step, host name, MAC log and the address of the settings.
void start(uint32_t now, BeginFn begin, FailLogFn log_fail);
// Driver stop (also deinit): the Ethernet driver off (it can be started again).
void stop();
// Driver poll: link, speed, duplex and address; a failed driver is Down with LinkFault::PhyNotFound.
void poll(LinkStatus &out);
// Driver netif: the Ethernet interface; nullptr before the driver started.
esp_netif_t *netif();
// Driver set_addr: ETH.config() (all zero = DHCP); false before the driver started.
bool set_addr(const IPAddress &ip, const IPAddress &gw, const IPAddress &mask, const IPAddress &dns1,
              const IPAddress &dns2);

} // namespace net::internal::eth_common
