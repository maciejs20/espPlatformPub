#pragma once

// Settings of the fixture product (docs/contract.md, "Settings contract"): the fields and functions the shared network
// and web code reads, with the sizes a real product may change.  Plain data: the store (core/config_store) locks.

#include <cstddef>
#include <cstdint>

#include "portal_reg.h"

namespace settings
{

// The contract's fields.  Sizes with the NUL; a product chooses its own, except the portal fields.
struct Settings
{
  char hostname[33] = "fixture";
  char wifi_ssid[33] = {};
  char wifi_pass[65] = {};
  char net_uplink[6] = "wifi";
  char ap_mode[10] = "fallback";
  char ip_mode[8] = "dhcp";
  char ip_addr[16] = {};
  char ip_mask[16] = {};
  char ip_gw[16] = {};
  char ip_dns1[16] = {};
  char ip_dns2[16] = {};
  uint32_t time_zone = 0;
  char ntp_server[64] = {};
  bool portal_enabled = false;
  char portal_url[portal_reg::kUrlMax + 1] = {};
  char portal_token[portal_reg::kTokenMax + 1] = {};
  char mqtt_url[97] = {};
};

// The address the interface uses after the product's choice of source.
struct EffectiveIp
{
  bool dhcp = true;
  char addr[16] = {};
  char mask[16] = {};
  char gw[16] = {};
  char dns1[16] = {};
  char dns2[16] = {};
};

// Address fields of `s` in effect: its static fields unless ip_mode is "dhcp".
EffectiveIp effective_ip(const Settings &s);

// Copies the network fields of `src` to `dst` (hostname, Wi-Fi, uplink, AP mode, addresses).
void copy_network_fields(Settings &dst, const Settings &src);

// Parses a dotted IPv4 text into `out` (first octet in the top byte); false, `out` unchanged, on anything else.
bool parse_ipv4(const char *text, uint32_t &out);

} // namespace settings
