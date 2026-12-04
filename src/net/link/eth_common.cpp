// Ethernet link code shared by the RMII and W5500 drivers (eth_common.h): the Network event counters, the start with
// bounded retries, stop, poll, netif, the address, the PHY register read for `ipconfig phyinfo` and the detector of
// an unstable PHY link (Z-747, lib/net/net_phy phy_flap.h; it takes the register read of every link change and marks
// the link for the snapshot, it does nothing to the PHY).  The link and lease events are counted here and logged by
// the net task (net.cpp, Z-566/Z-710).  The addresses go into the snapshot as fixed-buffer texts (no Arduino String,
// Z-515); the driver start is a boot memory step (mem_steps).  Built only on boards with the feature `ethernet`
// (scripts/build/features.py).
//
// Threads: every function only from the net task; the Network event callback only sets atomics.

#include "net/link/eth_common.h"

#include "net/internal/state.h"
#include "net/internal/addr_text.h"
#include "net_text.h"
#include "net_phy.h"
#include "phy_flap.h"

#include <ETH.h>
#include <esp_eth_driver.h>

#include <atomic>

#include "app/app_config.h"
#include "core/log.h"
#include "core/mem_steps.h"

namespace net::internal
{
namespace
{

// Link and address events of the Ethernet interface (Network event task); read by the net task.
std::atomic<bool> s_eth_link{false};
std::atomic<bool> s_eth_ip{false};
// Link losses and received addresses since boot, counted in the event callback so a flap between two net task polls
// is not missed (module statics in internal SRAM: fetch_add is safe there).
std::atomic<uint16_t> s_link_downs{0};
std::atomic<uint16_t> s_leases{0};
// Whether ETH.begin() succeeded, or the driver failed for good (net task only).
bool s_started = false;
bool s_failed = false;
// Failed ETH.begin() attempts and the time of the last one (net task only).
uint8_t s_begin_failures = 0;
uint32_t s_last_fail_ms = 0;

// Limits of the unstable link detector (app_config.h) and its state (net task only).
constexpr net_phy::FlapLimits kFlapLimits{cfg::kEthPhyLossCount, cfg::kEthPhyLossWindowMs};
static_assert(net_phy::limits_valid(kFlapLimits), "Ethernet PHY flap limits out of range");
net_phy::FlapWatch s_flap{kFlapLimits};

// Network event callback (Network event task): only sets the atomics of the Ethernet link and address and counts link
// losses and leases.
void on_eth_event(arduino_event_id_t event)
{
  switch (event)
  {
  case ARDUINO_EVENT_ETH_CONNECTED: s_eth_link.store(true); break;
  case ARDUINO_EVENT_ETH_DISCONNECTED:
    s_link_downs.fetch_add(1);
    s_eth_link.store(false);
    s_eth_ip.store(false);
    break;
  case ARDUINO_EVENT_ETH_STOP:
    s_eth_link.store(false);
    s_eth_ip.store(false);
    break;
  case ARDUINO_EVENT_ETH_GOT_IP:
    s_leases.fetch_add(1);
    s_eth_ip.store(true);
    break;
  case ARDUINO_EVENT_ETH_LOST_IP: s_eth_ip.store(false); break;
  default: break;
  }
}

} // namespace

// Registers on_eth_event with the Network class (net task, once).
void eth_common::register_events()
{
  Network.onEvent(on_eth_event);
}

// Sets the final failure flag (net task).
void eth_common::mark_failed()
{
  s_failed = true;
}

// Retry decision (lib net_uplink::eth_retry), the chip begin, then the host name, MAC log and address (net task).
void eth_common::start(uint32_t now, BeginFn begin, FailLogFn log_fail)
{
  if (s_started || s_failed)
  {
    return;
  }
  const net_uplink::EthRetry step =
      net_uplink::eth_retry(s_begin_failures, s_last_fail_ms, now, cfg::kEthStartAttempts, cfg::kEthStartRetryMs);
  if (step == net_uplink::EthRetry::Wait)
  {
    return;
  }
  // Boot memory step of the driver (DMA or SPI buffers, its task, the netif), kept for a successful start only.
  const std::uint32_t mark = mem_steps::begin();
  if (!begin())
  {
    // Free what the failed begin left, so the next attempt starts clean.
    ETH.end();
    s_last_fail_ms = now;
    ++s_begin_failures;
    s_failed = net_uplink::eth_retry(s_begin_failures, now, now, cfg::kEthStartAttempts, cfg::kEthStartRetryMs) ==
               net_uplink::EthRetry::GiveUp;
    log_fail(s_begin_failures, cfg::kEthStartAttempts, s_failed);
    return;
  }
  s_started = true;
  mem_steps::end("ethernet driver", kTag, mark);
  if (!ETH.setHostname(s_ctx.cfg.hostname))
  {
    LOGW(kTag, "Ethernet: host name not set");
  }
  std::uint8_t mac[6] = {};
  char mac_txt[net_text::kMacCap] = {};
  mac_text(ETH.macAddress(mac), mac_txt, sizeof mac_txt);
  LOGI(kTag, "Ethernet started, MAC %s", mac_txt);
  apply_ip_config(now);
}

// ETH.end() when started; the link and address flags drop at once (net task).
void eth_common::stop()
{
  if (!s_started)
  {
    return;
  }
  ETH.end();
  s_started = false;
  s_eth_link.store(false);
  s_eth_ip.store(false);
}

// Link state from the event flags and ETH.hasIP(), counters, MAC, speed and addresses (net task).
void eth_common::poll(LinkStatus &out)
{
  out = LinkStatus{};
  out.link = Link::Eth;
  if (s_failed)
  {
    out.state = LinkState::Down;
    out.fault = net_uplink::LinkFault::PhyNotFound;
    return;
  }
  const bool link = s_started && s_eth_link.load();
  out.state = net_uplink::eth_link_state(s_started, link, s_eth_ip.load() && ETH.hasIP());
  if (!s_started)
  {
    return;
  }
  out.link_downs = s_link_downs.load();
  out.leases = s_leases.load();
  out.phy_unstable = s_flap.unstable();
  std::uint8_t mac[6] = {};
  mac_text(ETH.macAddress(mac), out.mac, sizeof out.mac);
  if (link)
  {
    out.speed_mbps = ETH.linkSpeed();
    out.full_duplex = ETH.fullDuplex();
  }
  if (out.state == LinkState::Up)
  {
    out.has_ip = true;
    ip_text(ETH.localIP(), out.ip, sizeof out.ip);
    ip_text(ETH.subnetMask(), out.mask, sizeof out.mask);
    ip_text(ETH.gatewayIP(), out.gw, sizeof out.gw);
  }
}

// The ETH netif once started (net task).
esp_netif_t *eth_common::netif()
{
  return s_started ? ETH.netif() : nullptr;
}

// ETH.config() once started (net task).
bool eth_common::set_addr(const IPAddress &ip, const IPAddress &gw, const IPAddress &mask, const IPAddress &dns1,
                          const IPAddress &dns2)
{
  return s_started && ETH.config(ip, gw, mask, dns1, dns2);
}

// A register read at a link change for the unstable link detector; the mark is logged once (only a power cycle of
// the board clears the state, Z-747).  Net task.
void link::eth_phy_link_change(const uint16_t (&regs)[kPhyRegCount], bool up, uint32_t now)
{
  if (s_started && s_flap.on_link_change(regs, !up, now))
  {
    LOGE(kTag, "Ethernet link unstable: %u losses with symbol errors within %u s - power-cycle the board",
         static_cast<unsigned>(cfg::kEthPhyLossCount), static_cast<unsigned>(cfg::kEthPhyLossWindowMs / 1000));
  }
}

// One PHY register read; a read the EMAC refuses because the esp_eth link check holds the MDIO bus
// (ESP_ERR_INVALID_STATE) is repeated after kPhyBusyPauseMs, as net_phy::retry_read() decides (Z-1024).  Returns the
// result of the last attempt.  Net task.
static esp_err_t read_phy_reg(uint8_t reg, uint32_t &value)
{
  // One MDIO frame takes about 30 us at 2.5 MHz: after 2 ms (at least one tick) the link check read has ended.
  constexpr uint32_t kPhyBusyPauseMs = 2;
  esp_err_t err = ESP_FAIL;
  for (uint8_t attempt = 1;; ++attempt)
  {
    esp_eth_phy_reg_rw_data_t cmd{reg, &value};
    err = esp_eth_ioctl(ETH.handle(), ETH_CMD_READ_PHY_REG, &cmd);
    if (!net_phy::retry_read(err == ESP_ERR_INVALID_STATE, attempt))
    {
      return err;
    }
    vTaskDelay(pdMS_TO_TICKS(kPhyBusyPauseMs));
  }
}

// Reads the PHY registers 0-31 through esp_eth_ioctl(ETH_CMD_READ_PHY_REG), a register refused on a busy MDIO bus
// once more (read_phy_reg(), Z-1024); false before the driver started or on the first failed register (logged once
// per failure streak).  Never called on a W5500 board, which has no such registers
// (net.cpp kPhyReadable, Z-858).  Net task.
bool link::eth_read_phy(uint16_t (&out)[kPhyRegCount])
{
  static bool s_read_failed_logged = false;
  if (!s_started)
  {
    return false;
  }
  for (uint8_t reg = 0; reg < kPhyRegCount; ++reg)
  {
    uint32_t value = 0;
    const esp_err_t err = read_phy_reg(reg, value);
    if (err != ESP_OK)
    {
      if (!s_read_failed_logged)
      {
        LOGW(kTag, "Ethernet: PHY register %u read failed: %s", static_cast<unsigned>(reg), esp_err_to_name(err));
        s_read_failed_logged = true;
      }
      return false;
    }
    out[reg] = static_cast<uint16_t>(value);
  }
  s_read_failed_logged = false;
  return true;
}

} // namespace net::internal
