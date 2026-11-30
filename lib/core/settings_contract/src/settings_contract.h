#pragma once

// What the shared network and web code reads from a product's settings (Z-927): the product owns the struct
// settings::Settings and its store under the names core/config_store.h and settings_model.h, and meets this concept.
// A concept rather than a base struct: the fields keep their order in the product's struct and nothing costs a byte.
// the product's architecture docs hold the list with its sizes and the config_store functions.
//
// Only a concept: use from any task.

#include <concepts>
#include <cstdint>
#include <type_traits>

namespace settings_contract
{

// True for an array of char (a fixed text field), never for a pointer: the shared code takes sizeof of these fields.
template <typename T>
concept TextField = std::is_bounded_array_v<std::remove_cvref_t<T>> &&
                    std::same_as<std::remove_all_extents_t<std::remove_cvref_t<T>>, char>;

// The fields of the settings struct, and its functions found through it (namespace of the product's struct).
template <typename S>
concept PlatformSettings = requires(S &dst, const S &c) {
  requires TextField<decltype(c.hostname)>;
  requires TextField<decltype(c.wifi_ssid)>;
  requires TextField<decltype(c.wifi_pass)>;
  requires TextField<decltype(c.net_uplink)>;
  requires TextField<decltype(c.ap_mode)>;
  requires TextField<decltype(c.ip_mode)>;
  requires TextField<decltype(c.ip_addr)>;
  requires TextField<decltype(c.ip_mask)>;
  requires TextField<decltype(c.ip_gw)>;
  requires TextField<decltype(c.ip_dns1)>;
  requires TextField<decltype(c.ip_dns2)>;
  requires std::same_as<decltype(S::time_zone), uint32_t>;
  requires TextField<decltype(c.ntp_server)>;
  effective_ip(c).dhcp;
  requires TextField<decltype(effective_ip(c).addr)>;
  requires TextField<decltype(effective_ip(c).mask)>;
  requires TextField<decltype(effective_ip(c).gw)>;
  copy_network_fields(dst, c);
};

// The startupPortal registration fields (src/net/startup_portal/), required only when a build has the registration
// (build_switch::kStartupPortal of src/core/build_switch.h, checked in src/net/internal/state.h); a product without
// it leaves them out (G6).
template <typename S>
concept PortalSettings = requires(const S &c) {
  requires std::same_as<decltype(S::portal_enabled), bool>;
  requires TextField<decltype(c.portal_url)>;
  requires TextField<decltype(c.portal_token)>;
};

} // namespace settings_contract
