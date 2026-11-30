#pragma once

// Product part of the Wi-Fi code of the net module (docs/contract.md, "Product headers").  Net task only.

#include <WiFi.h>

#include <cstddef>

#include "settings_model.h"

namespace net
{

// Mode set when Wi-Fi is not in use.
inline constexpr wifi_mode_t kWifiModeUnused = WIFI_OFF;

// Bytes of the AP secret that decide whether it changed.
inline constexpr std::size_t kApSecretBytes = sizeof(settings::Settings::wifi_pass);

// Text the AP passphrase is made from.
inline const char *ap_secret(const settings::Settings &s)
{
  return s.wifi_pass;
}

// Whether the product's setup is done for the configuration AP rule (net_uplink::Input::admin_set): the fixture has no
// admin password, so always true (the AP follows the plain fallback rules).
inline bool admin_set(const settings::Settings &)
{
  return true;
}

// Fixed name of the startupPortal registry, tried first by the discovery (port 8098); "" = no name step, the
// discovery asks mDNS only.  Called by the net task on its settings copy at each discovery round; the pointer stays
// valid while that copy lives.  The fixture names no deployment.
inline const char *portal_discovery_host(const settings::Settings &)
{
  return "";
}

// Polish tile description sent in the startupPortal registration body (portal_reg::Registration::description);
// a product contract value since 0.9.31.  JSON-plain text (no quote, backslash or control character).
inline const char *portal_description()
{
  return "Fixture – sterownik ESP32";
}

} // namespace net
