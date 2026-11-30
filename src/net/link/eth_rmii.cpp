// Ethernet RMII link of the net module (boards with the feature `ethernet` without `eth_spi` whose board spec lists a
// NetKind::EthRmii interface, e.g. the LAN8720 of the KC868-A8): the chip part of its driver (link.h) on the Arduino
// ETH class with every parameter from the board spec (PHY type and address, power pin, RMII clock mode from the
// NetIf; MDC and MDIO from the Role::Eth pins with the lines kEthLineMdc/kEthLineMdio).  Events, start retries, poll,
// address and PHY register reads are shared with the W5500 driver (eth_common.cpp).  Built only on boards with
// `ethernet` and without `eth_spi` (scripts/build/features.py).
//
// Threads: driver operations only from the net task.

#include "net/internal/state.h"
#include "net/link/eth_common.h"
#include "net/link/link.h"

#include <ETH.h>

#include "bsp/board.h"
#include "core/log.h"

namespace net::internal
{
namespace
{

// Board interface of the driver (copied by init; net task only).
board_model::NetIf s_nif{};

// MDC and MDIO pins of the board spec (Role::Eth lines).
constexpr uint8_t kMdcPin = board_model::pin_of(board::kSpec, board_model::Role::Eth, board_model::kEthLineMdc);
constexpr uint8_t kMdioPin = board_model::pin_of(board::kSpec, board_model::Role::Eth, board_model::kEthLineMdio);
static_assert(kMdcPin != 0xFF && kMdioPin != 0xFF, "Ethernet RMII board without MDC/MDIO pins");

// Arduino clock mode of the board's RMII clock; false for a clock the ESP32 EMAC cannot use.
bool clock_mode(board_model::EthClock clock, eth_clock_mode_t &out)
{
  switch (clock)
  {
  case board_model::EthClock::Gpio0In: out = ETH_CLOCK_GPIO0_IN; return true;
  case board_model::EthClock::Gpio16Out: out = ETH_CLOCK_GPIO16_OUT; return true;
  case board_model::EthClock::Gpio17Out: out = ETH_CLOCK_GPIO17_OUT; return true;
  case board_model::EthClock::None: return false;
  }
  return false;
}

// Driver init: keeps the board interface and registers the event callback (net task, once).  False for an interface
// that is not RMII or a PHY or clock this driver does not support (the start is then never tried).
bool eth_init(const board_model::NetIf &nif)
{
  s_nif = nif;
  eth_clock_mode_t clk = ETH_CLOCK_GPIO0_IN;
  if (nif.kind != board_model::NetKind::EthRmii || nif.phy != board_model::EthPhy::Lan8720 ||
      !clock_mode(nif.clock, clk))
  {
    LOGE(kTag, "Ethernet: interface kind, PHY or clock of the board spec not supported by the RMII driver");
    eth_common::mark_failed();
    return false;
  }
  eth_common::register_events();
  return true;
}

// Chip begin: ETH.begin() of the LAN8720 with the board values (net task); true when the PHY answered on MDIO.
bool begin_rmii()
{
  eth_clock_mode_t clk = ETH_CLOCK_GPIO0_IN;
  clock_mode(s_nif.clock, clk);
  return ETH.begin(ETH_PHY_LAN8720, s_nif.phy_addr, kMdcPin, kMdioPin, s_nif.power_gpio, clk);
}

// Failed chip begin: the PHY did not answer on MDIO (net task).
void log_rmii_failure(uint8_t attempt, uint8_t attempts, bool final)
{
  LOGE(kTag, "Ethernet: PHY not found (LAN8720 addr %u, MDC %u, MDIO %u), attempt %u of %u%s",
       static_cast<unsigned>(s_nif.phy_addr), static_cast<unsigned>(kMdcPin), static_cast<unsigned>(kMdioPin),
       static_cast<unsigned>(attempt), static_cast<unsigned>(attempts), final ? "" : ", retry later");
}

// Driver start: the shared start with the LAN8720 begin (net task).
void eth_start(uint32_t now)
{
  eth_common::start(now, begin_rmii, log_rmii_failure);
}

constexpr link::Driver kEthDriver{Link::Eth,         eth_init,         eth_start,
                                  eth_common::stop,  eth_common::stop, eth_common::poll,
                                  eth_common::netif, eth_common::set_addr};

} // namespace

// The Ethernet driver of the board: the RMII driver (init() refuses an interface of another kind).
const link::Driver &link::eth()
{
  return kEthDriver;
}

} // namespace net::internal
