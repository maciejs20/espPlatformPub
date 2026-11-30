// Ethernet W5500 link of the net module (boards with the features `ethernet` and `eth_spi` whose board spec lists a
// NetKind::EthSpiW5500 interface, e.g. the KC868-A2v3): the chip part of its driver (link.h) on the Arduino ETH class
// with every parameter from the board spec (SPI clock from the NetIf; SCLK, MOSI, MISO, CS and the optional INT and
// RST from the Role::Eth pins with the lines kEthLineSpi* / kEthLineInt / kEthLineRst).  Events, start retries,
// poll and address are shared with the RMII driver (eth_common.cpp); the W5500 has no clause-22 PHY registers, so
// the net module reads only its PHYCFGR, at link changes and for `ipconfig phyinfo` (Z-858).  Built only on
// boards with `eth_spi` (scripts/build/features.py, operator 2026-10-23, Z-790).
//
// Threads: driver operations only from the net task.

#include "net/internal/state.h"
#include "net/link/eth_common.h"
#include "net/link/link.h"

#include <ETH.h>
#include <SPI.h>
#include <esp_eth_driver.h>

#include "bsp/board.h"
#include "core/log.h"

namespace net::internal
{
namespace
{

// SPI bus of the W5500: FSPI is SPI2, the free general-purpose host of the ESP32-S3 (SPI0/1 serve the flash and
// PSRAM).  The chip goes through an SPIClass, not ETH.begin() with a host and pins: on the KC868-A2v3 that path read
// PHYCFGR 0x10 for ever and never reported a link, while the SPIClass path and plain esp_eth calls on the same SDK
// read 0xFF and got a DHCP lease (bench tests 2026-10-27, Z-859; why the host path fails is not known).
SPIClass s_spi(FSPI);
// W5500 address argument of ETH.begin() (the chip has no PHY address; the Arduino examples pass 1).
constexpr int32_t kW5500PhyAddr = 1;

// Pin of Eth line `line` of the board spec as an ETH.begin() argument: -1 when the board has none.
constexpr int eth_pin(uint8_t line)
{
  const uint8_t pin = board_model::pin_of(board::kSpec, board_model::Role::Eth, line);
  return pin == 0xFF ? -1 : static_cast<int>(pin);
}

constexpr int kSclk = eth_pin(board_model::kEthLineSpiSclk);
constexpr int kMosi = eth_pin(board_model::kEthLineSpiMosi);
constexpr int kMiso = eth_pin(board_model::kEthLineSpiMiso);
constexpr int kCs = eth_pin(board_model::kEthLineSpiCs);
constexpr int kInt = eth_pin(board_model::kEthLineInt);
constexpr int kRst = eth_pin(board_model::kEthLineRst);
static_assert(kSclk >= 0 && kMosi >= 0 && kMiso >= 0 && kCs >= 0, "W5500 board without its SPI pins (rule 3)");

// PHYCFGR as the IDF 5.4 W5500 MAC driver addresses it: w5500.h W5500_REG_PHYCFGR = W5500_MAKE_MAP(0x002E,
// W5500_BSB_COM_REG) = offset << 16 | block 0 << 3; emac_w5500_read_phy_reg() accepts only this value (verified
// 2026-10-27 in the literal pool of emac_w5500_read_phy_reg in libesp_eth.a, esp32s3, SDK esp32-3.2.0-h: 0x002E0000).
constexpr uint32_t kPhyCfgrMap = 0x002E0000;

// SPI clock of the interface (copied by init; net task only).
uint8_t s_spi_mhz = 0;

// Driver init: keeps the SPI clock and registers the event callback (net task, once).  False for an interface that is
// not a W5500 or has no SPI clock (the start is then never tried).
bool eth_init(const board_model::NetIf &nif)
{
  if (nif.kind != board_model::NetKind::EthSpiW5500 || nif.spi_mhz == 0)
  {
    LOGE(kTag, "Ethernet: interface kind or SPI clock of the board spec not supported by the W5500 driver");
    eth_common::mark_failed();
    return false;
  }
  s_spi_mhz = nif.spi_mhz;
  eth_common::register_events();
  return true;
}

// Chip begin: the SPI bus on the board pins (once; a retry finds it started), then ETH.begin() of the W5500 through
// it (net task); true when the chip answered.
bool begin_w5500()
{
  s_spi.begin(kSclk, kMiso, kMosi);
  return ETH.begin(ETH_PHY_W5500, kW5500PhyAddr, kCs, kInt, kRst, s_spi, s_spi_mhz);
}

// Failed chip begin: the W5500 did not answer on SPI (net task).
void log_w5500_failure(uint8_t attempt, uint8_t attempts, bool final)
{
  LOGE(kTag,
       "Ethernet: W5500 not found (SCLK %d, MOSI %d, MISO %d, CS %d, INT %d, RST %d, %u MHz), attempt %u of %u%s",
       kSclk, kMosi, kMiso, kCs, kInt, kRst, static_cast<unsigned>(s_spi_mhz), static_cast<unsigned>(attempt),
       static_cast<unsigned>(attempts), final ? "" : ", retry later");
}

// Driver start: the shared start with the W5500 begin (net task).
void eth_start(uint32_t now)
{
  eth_common::start(now, begin_w5500, log_w5500_failure);
}

constexpr link::Driver kEthDriver{Link::Eth,         eth_init,         eth_start,
                                  eth_common::stop,  eth_common::stop, eth_common::poll,
                                  eth_common::netif, eth_common::set_addr};

} // namespace

// Reads PHYCFGR through esp_eth_ioctl(ETH_CMD_READ_PHY_REG) (the driver writes one byte); false before the start or on
// a refused read (net task, Z-858).
bool link::eth_read_phycfgr(uint8_t &out)
{
  if (eth_common::netif() == nullptr)
  {
    return false;
  }
  uint32_t value = 0;
  esp_eth_phy_reg_rw_data_t cmd{kPhyCfgrMap, &value};
  if (esp_eth_ioctl(ETH.handle(), ETH_CMD_READ_PHY_REG, &cmd) != ESP_OK)
  {
    return false;
  }
  out = static_cast<uint8_t>(value);
  return true;
}

// The Ethernet driver of the board: the W5500 driver (init() refuses an interface of another kind).
const link::Driver &link::eth()
{
  return kEthDriver;
}

} // namespace net::internal
