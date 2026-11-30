// Applies the address of the uplink interface (the Wi-Fi station or Ethernet): the binding of the port 24 shell while
// one is in effect (volatile_bind.cpp, until a restart), otherwise the effective address of the saved settings
// (effective_ip) through the uplink driver's set_addr.  One function called from apply_settings(), the kChangedIpOnly
// branch, sta_begin() and the Ethernet start.  Also tells whether a link's address came from DHCP (link_dhcp, for the
// snapshot).
//
// Net task only (Wi-Fi / Ethernet API).

#include "copy_bounded.h"
#include "net/internal/state.h"

#include <WiFi.h>

#include <cstring>

#include "bsp/board.h"
#include "core/config_store.h"
#include "core/log.h"
#include "net/link/link.h"

// Argument order of WiFi.config() in Arduino 3.3.8 (WiFiSTA.cpp:170): with subnet[0] != 255 it swaps the arguments
// like the old API (ip, gw, subnet), so an empty mask or one not starting with 255 must not reach it.
// settings::validate() guarantees a contiguous mask starting with 255 (Ipv4Check::StrictMask).  In DHCP mode all
// zeros are passed, which turns the static address off (ETH.config() takes the same arguments).

namespace net::internal
{
namespace
{

// The driver whose interface carries the address: the decided uplink; before the decision Ethernet on a board with
// it, else the station.  nullptr when this firmware has no driver for it.  Net task.
const link::Driver *addr_driver()
{
  const Link l = s_up.actions.uplink != Link::None ? s_up.actions.uplink
                 : board::kNetOffer.eth             ? Link::Eth
                                                    : Link::WifiSta;
  return link::find(l);
}

// set_addr of the address driver; false without a driver (or one without set_addr).  Net task.
bool set_uplink_addr(const IPAddress &ip, const IPAddress &gw, const IPAddress &mask, const IPAddress &dns1,
                     const IPAddress &dns2)
{
  const link::Driver *drv = addr_driver();
  return drv != nullptr && drv->set_addr != nullptr && drv->set_addr(ip, gw, mask, dns1, dns2);
}

// Interface address as text into `out` (16 B); "0.0.0.0" without one.  Net task.
void netif_ip_text(char (&out)[16])
{
  const link::Driver *drv = addr_driver();
  esp_netif_t *nif = drv != nullptr ? drv->netif() : nullptr;
  esp_netif_ip_info_t info{};
  if (nif == nullptr || esp_netif_get_ip_info(nif, &info) != ESP_OK)
  {
    info.ip.addr = 0;
  }
  snprintf(out, sizeof out, IPSTR, IP2STR(&info.ip));
}

// Records the result of applying an address and refreshes the snapshot after a success.  Net task only.
void note_applied(bool ok, uint32_t now)
{
  s_ctx.ip_config_error = ok ? Status::IpConfigError::None : Status::IpConfigError::ConfigFailed;
  if (ok)
  {
    update_snapshot(now);
  }
}

// Back to DHCP (mode dhcp, or the OM-managed mode without an address from OM): clears the static address and logs the
// address the interface still shows.  Net task only.
void apply_dhcp(uint32_t now)
{
  const IPAddress none(0u, 0u, 0u, 0u);
  const bool ok = set_uplink_addr(none, none, none, none, none);
  char ip[16];
  netif_ip_text(ip);
  if (std::strcmp(ip, "0.0.0.0") != 0)
  {
    core_text::copy_bounded(s_ctx.last_sta_ip, ip, sizeof(s_ctx.last_sta_ip) - 1);
    LOGI(kTag, "DHCP mode applied: IP %s - %s", ip, ok ? "ok" : "FAILED");
  }
  else
  {
    LOGI(kTag, "DHCP mode applied - %s", ok ? "ok" : "FAILED");
  }
  note_applied(ok, now);
}

// Static addresses of `eff` parsed for the driver; an empty gateway, mask or DNS stays 0.0.0.0.
struct StaticAddrs
{
  IPAddress local_ip;
  IPAddress gateway;
  IPAddress subnet;
  IPAddress dns1;
  IPAddress dns2;
};

// Parses an optional address text (empty = left at 0.0.0.0).
void parse_optional(const char *text, IPAddress &out)
{
  if (text[0] != '\0')
  {
    out.fromString(text);
  }
}

// Parses the static address of `eff`; false when the own address does not parse.
bool parse_static(const settings::EffectiveIp &eff, StaticAddrs &out)
{
  if (!out.local_ip.fromString(eff.addr))
  {
    return false;
  }
  parse_optional(eff.gw, out.gateway);
  parse_optional(eff.mask, out.subnet);
  parse_optional(eff.dns1, out.dns1);
  parse_optional(eff.dns2, out.dns2);
  return true;
}

// Static address (mode static, or OM-managed mode with the address set by OM): parse, apply, report.  Net task only.
void apply_static(const settings::EffectiveIp &eff, uint32_t now)
{
  StaticAddrs a;
  if (!parse_static(eff, a))
  {
    LOGE(kTag, "apply_ip_config: invalid addr '%s'", eff.addr);
    s_ctx.ip_config_error = Status::IpConfigError::InvalidAddr;
    return;
  }
  // Order: local_ip, gateway, subnet, dns1, dns2 (Arduino 3.3.8 WiFiSTA.cpp:170, NetworkInterface::config).
  const bool ok = set_uplink_addr(a.local_ip, a.gateway, a.subnet, a.dns1, a.dns2);
  if (ok)
  {
    core_text::copy_bounded(s_ctx.last_sta_ip, eff.addr, sizeof(s_ctx.last_sta_ip) - 1);
  }
  LOGI(kTag, "static IP applied: %s (gw %s, mask %s) - %s", eff.addr,
       eff.gw[0] != '\0' ? eff.gw : "-", eff.mask[0] != '\0' ? eff.mask : "-",
       ok ? "ok" : "FAILED");
  note_applied(ok, now);
}

// Applies the effective address of the settings (DHCP, static, or the address set by OM) to the uplink interface
// with its driver's set_addr; `now` is the time of the change.  Net task only.
void apply_saved_ip(uint32_t now)
{
  const settings::EffectiveIp eff = settings::effective_ip(s_ctx.cfg);
  if (eff.dhcp)
  {
    apply_dhcp(now);
    return;
  }
  apply_static(eff, now);
}

} // namespace

// The DHCP client state of the link's netif (esp_netif_dhcpc_get_status): started = the address came from DHCP; a
// static address stops the client (set_addr with an address).  Net task.
bool link_dhcp(Link l)
{
  const link::Driver *drv = link::find(l);
  esp_netif_t *nif = drv != nullptr ? drv->netif() : nullptr;
  esp_netif_dhcp_status_t st = ESP_NETIF_DHCP_INIT;
  return nif != nullptr && esp_netif_dhcpc_get_status(nif, &st) == ESP_OK && st == ESP_NETIF_DHCP_STARTED;
}

// The shell binding while one is in effect (the saved address waits for the restart), else the saved address; the
// DNS server of `ipconfig dns add/del` is applied again either way.  Net task only.
void apply_ip_config(uint32_t now)
{
  if (!volatile_active())
  {
    apply_saved_ip(now);
  }
  volatile_reapply();
}

// True when the uplink interface has an address now: the station connected (WL_CONNECTED), or Ethernet with an IPv4
// address.  Net task only.
bool uplink_has_ip()
{
  if (s_up.actions.uplink == Link::Eth)
  {
    char ip[16];
    netif_ip_text(ip);
    return std::strcmp(ip, "0.0.0.0") != 0;
  }
  if constexpr (board::kFeatures.wifi)
  {
    return WiFi.status() == WL_CONNECTED;
  }
  return false;
}

} // namespace net::internal
