// Wi-Fi station link of the net module: its driver (link.h), connecting, applying network settings and shutting the
// radio down.  Called only from the net task.  Built only on boards with the feature `wifi`
// (scripts/build/features.py).

#include "net/internal/state.h"
#include "net/internal/addr_text.h"
#include "net_text.h"
#include "net/link/link.h"
#include "net/product_net.h"

#include <WiFi.h>
#include <esp_wifi.h>
#include <sdkconfig.h>

#include <cstring>

#include "app/app_config.h"
#include "core/config_store.h"
#include "core/log.h"
#include "net_wifi_roam.h"

namespace net::internal
{

namespace
{

// 802.11r in the SDK package (CONFIG_ESP_WIFI_11R_SUPPORT, esp32-3.3.8-h-panel.8 and later).
#if CONFIG_ESP_WIFI_11R_SUPPORT
constexpr bool kSdkHas11r = true;
#else
constexpr bool kSdkHas11r = false;
#endif

// Connect with 802.11r fast transition (since 0.62.0): adds ft_enabled to the configuration WiFi.begin() just stored
// and starts the connect.  The supplicant authenticates by FT only towards an access point of the mobility domain of
// the last connection (rsn_supp/wpa.c), otherwise as before; the station's own disconnect (reason 8) keeps the FT
// keys (esp_wpa_main.c, wpa_sta_disconnected_cb).  A failure is logged; the attempt timeout of the reconnect then
// handles it like any failed attempt.  Net task.
void sta_connect_ft()
{
  wifi_config_t conf{};
  esp_err_t err = esp_wifi_get_config(WIFI_IF_STA, &conf);
  if (err == ESP_OK)
  {
    conf.sta.ft_enabled = 1;
    err = esp_wifi_set_config(WIFI_IF_STA, &conf);
  }
  if (err == ESP_OK)
  {
    err = esp_wifi_connect();
  }
  if (err != ESP_OK)
  {
    LOGW(kTag, "fast transition connect failed: %s", esp_err_to_name(err));
  }
}

} // namespace

// Starts a station connection to the configured network with the chosen IP mode, with `bssid` (nullable) and
// `channel` (0 = any) only to that access point (a reconnect or roam choice of wifi_roam.cpp).  While connected,
// Arduino's connect first disconnects and waits up to 1 s for it (STA.cpp, connect()).  Net task.
void sta_begin(uint32_t now, const uint8_t *bssid, uint8_t channel)
{
  s_ctx.last_attempt_ms = now;
  if (s_ctx.cfg.wifi_ssid[0] == '\0')
  {
    return;
  }
  // The address before WiFi.begin(): every reconnect gets the right address (D-06).
  apply_ip_config(now);
  // A connection counts only after a connect event of this start (Z-591): right after the disconnect of a settings
  // change the Arduino status bits still read connected until the disconnect event arrives.
  s_ctx.sta_begin_events = s_sta_connect_events.load();
  if constexpr (cfg::kWifiReconnectByScan)
  {
    roam_attempt(now);
  }
  const bool has_pass = s_ctx.cfg.wifi_pass[0] != '\0';
  const bool ft = wifi_roam::fast_transition_for_connect(
    fast_transition_wanted(), wifi_roam::roaming_allowed(roaming_wanted(), cfg::kWifiReconnectByScan),
    kSdkHas11r, has_pass);
  // With fast transition Arduino only prepares the configuration (its own disconnect included); ft_enabled is added
  // and the connect is ours (sta_connect_ft).  Without it the call is the one of every version before 0.62.0.
  WiFi.begin(s_ctx.cfg.wifi_ssid, has_pass ? s_ctx.cfg.wifi_pass : nullptr, channel, bssid, !ft);
  if (ft)
  {
    sta_connect_ft();
  }
  // WiFi.begin() starts the DHCP client again unless Arduino itself set a static address; a binding of the port 24
  // shell must outlive the reconnect.
  volatile_reapply();
  if (bssid != nullptr)
  {
    char bssid_txt[net_text::kMacCap] = {};
    mac_text(bssid, bssid_txt, sizeof bssid_txt);
    LOGI(kTag, "connecting to '%s' (AP %s, ch %u)", s_ctx.cfg.wifi_ssid, bssid_txt, static_cast<unsigned>(channel));
  }
  else
  {
    LOGI(kTag, "connecting to '%s'", s_ctx.cfg.wifi_ssid);
  }
}

// Applies new network settings: disconnects and starts the station, or the AP when no network is set and
// the AP mode allows it (net task).  The fallback time of the uplink starts again.
void apply_settings(uint32_t now)
{
  s_ctx.pending_ip_config = false;
  load_settings();
  if constexpr (cfg::kWifiReconnectByScan)
  {
    roam_restart();
  }
  WiFi.disconnect(false, true);
  s_ctx.was_connected = false;
  uplink_restart_offline(now); // new network data: the full time to connect
  // The host name must be set before the interface starts.
  WiFi.setHostname(s_ctx.cfg.hostname);
  if (s_ctx.cfg.wifi_ssid[0] == '\0')
  {
    if (ap_allowed())
    {
      s_ctx.ap_on = false; // forces the AP to be configured again
      ap_start();
    }
    return;
  }
  wifi_mode_set(s_ctx.ap_on ? WIFI_AP_STA : WIFI_STA, "settings");
  // A Wi-Fi setup trial joins the strongest mapped access point of its SSID (since 0.32.0), else by name.
  uint8_t bssid[6] = {};
  uint8_t channel = 0;
  if (trial_map_target(bssid, channel))
  {
    sta_begin(now, bssid, channel);
  }
  else
  {
    sta_begin(now);
  }
}

// Turns Wi-Fi off before deep sleep: scan, the access point and the station (net task).
void do_shutdown()
{
  LOGI(kTag, "shutting down Wi-Fi");
  radio_scan_abort();
  if (s_ctx.scan_running)
  {
    scan_end(millis());
    scan_publish(false, true, nullptr, 0, millis());
  }
  link::wifi_ap().stop();
  link::wifi_sta().stop();
  link::wifi_sta().deinit();
  s_ctx.off = true;
}

namespace
{

// Wi-Fi event callback (Arduino event task): counts the station connect events; nothing else (project rules).
void on_sta_connected(arduino_event_id_t, arduino_event_info_t)
{
  s_sta_connect_events.fetch_add(1);
}

// Driver init: Wi-Fi configuration of the station before the first start (net task, once).
bool sta_init(const board_model::NetIf &)
{
  WiFi.onEvent(on_sta_connected, ARDUINO_EVENT_WIFI_STA_CONNECTED);
  trial_init();
  WiFi.persistent(false); // the network data live in our settings, not in the Wi-Fi stack's NVS
  // Arduino reconnects by itself after a drop with a reason of its list (STA.cpp:57-84); with reconnect by scan the net
  // task alone reconnects (wifi_roam.cpp).
  WiFi.setAutoReconnect(!cfg::kWifiReconnectByScan);
  if constexpr (cfg::kWifiReconnectByScan)
  {
    roam_init();
  }
  // Modem sleep only while the screen is off (operator decision 2026-10-12): with the screen on the
  // radio stays awake so the web page and the screen preview stay fast; while the screen is off the CLU subsystem
  // frames may wait up to one DTIM interval.  The earlier MISSING_ACKS drops came from the USB cable,
  // not from modem sleep.  The start state is no power save; it is stored before WiFi.mode(), because
  // Arduino applies the stored value when the station interface starts.
  power_save_start();
  // A network is often served by several access points (mesh, repeaters).  The default WIFI_FAST_SCAN joins the
  // FIRST one found, often a distant one (RSSI -78 instead of -50, MISSING_ACKS drops, no traffic).  A full scan of
  // every channel and the choice by signal give the nearest AP (also on every reconnect: Arduino's connect() keeps the
  // configuration, STA.cpp:335-336); cost: about 1–2 s longer.  The choice is the driver's: with reconnect by scan
  // (cfg::kWifiReconnectByScan) the net task scans and names the access point itself.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  wifi_mode_set(WIFI_STA, "station init");
  wifi_stack_log_start();
  return true;
}

// Driver start: applies the network settings and connects (net task).
void sta_start(uint32_t now)
{
  apply_settings(now);
}

// Driver stop: disconnects the station and switches its radio off (net task).
void sta_stop()
{
  WiFi.disconnect(true, false);
  s_ctx.was_connected = false;
}

// Driver deinit: Wi-Fi in the product's unused mode (net task).
void sta_deinit()
{
  wifi_mode_set(kWifiModeUnused, "deinit");
}

// Driver poll: station state, address and signal (net task).  Up = connected with an address (WL_CONNECTED), NoIp =
// associated without one, Connecting while a network is configured, Down without one, Unused while Wi-Fi is off.
void sta_poll(LinkStatus &out)
{
  out = LinkStatus{};
  out.link = Link::WifiSta;
  std::uint8_t mac[6] = {};
  mac_text(WiFi.macAddress(mac), out.mac, sizeof out.mac);
  if (s_ctx.off)
  {
    return;
  }
  if (WiFi.status() == WL_CONNECTED)
  {
    out.state = LinkState::Up;
    out.has_ip = true;
    ip_text(WiFi.localIP(), out.ip, sizeof out.ip);
    ip_text(WiFi.subnetMask(), out.mask, sizeof out.mask);
    ip_text(WiFi.gatewayIP(), out.gw, sizeof out.gw);
    out.rssi = static_cast<int8_t>(WiFi.RSSI());
  }
  else if (WiFi.STA.connected())
  {
    out.state = LinkState::NoIp;
    out.rssi = static_cast<int8_t>(WiFi.RSSI());
  }
  else
  {
    out.state = s_ctx.cfg.wifi_ssid[0] != '\0' ? LinkState::Connecting : LinkState::Down;
  }
}

// Driver netif: the station interface of the Wi-Fi stack; nullptr while Wi-Fi is off.
esp_netif_t *sta_netif()
{
  return WiFi.STA.netif();
}

// Driver set_addr: WiFi.config() of the station (all zero = DHCP).  The argument order of Arduino 3.3.8
// (WiFiSTA.cpp:170): local_ip, gateway, subnet, dns1, dns2.  Net task.
bool sta_set_addr(const IPAddress &ip, const IPAddress &gw, const IPAddress &mask, const IPAddress &dns1,
                  const IPAddress &dns2)
{
  return WiFi.config(ip, gw, mask, dns1, dns2);
}

constexpr link::Driver kStaDriver{Link::WifiSta, sta_init,  sta_start, sta_stop,
                                  sta_deinit,    sta_poll,  sta_netif, sta_set_addr};

} // namespace

// The Wi-Fi station driver.
const link::Driver &link::wifi_sta()
{
  return kStaDriver;
}

} // namespace net::internal
