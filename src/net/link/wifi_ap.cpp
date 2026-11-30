// Configuration access point link of the net module: its driver (link.h), SSID from the MAC, the AP with the admin
// password (open without one), and the captive portal (DHCP option 114 and a catch-all DNS). Net task only.  Built
// only on boards with the feature `wifi` (scripts/build/features.py).

#include "net/internal/state.h"
#include "net/internal/addr_text.h"
#include "net_ap_channel.h"
#include "net_text.h"
#include "net/link/link.h"
#include "net/product_net.h"

#include <DNSServer.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <esp_netif.h>

#include <atomic>
#include <cstring>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log.h"
#include "wifi_scan_list.h"

namespace net::internal
{

namespace
{

// Captive portal DNS: answers every question with the AP address.  Started and stopped only by the net task (the
// library serves DNS in its own task).
DNSServer s_dns;

} // namespace

// A failed MAC read of the AP name was logged (net task only): logged once, not at every AP start.
bool s_mac_fail_logged = false;

// Builds the AP SSID into s_ctx.ap_ssid (net task, at driver init and before every AP start, so a changed product
// suffix applies at the next start); a failed MAC read is logged once, the name then keeps "0000".
void build_ap_ssid()
{
  if (!ap_ssid(s_ctx.ap_ssid) && !s_mac_fail_logged)
  {
    s_mac_fail_logged = true;
    LOGW(kTag, "AP name: MAC read failed");
  }
}

// DHCP option 114 (the portal page address) through esp_netif: code from Arduino 3.2, which had no
// enableDhcpCaptivePortal() (3.3.8 has one, not used here).  The AP DHCP server has to be stopped during the change.
// False when the option or the server failed.
bool enable_dhcp_captive_portal()
{
  // esp_netif keeps the pointer, not a copy: the buffer must live as long as the AP runs.
  static char uri[32];
  esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (ap == nullptr)
  {
    LOGW(kTag, "captive portal: AP netif not found");
    return false;
  }
  char ip[net_text::kIpv4Cap] = {};
  ip_text(WiFi.softAPIP(), ip, sizeof ip);
  snprintf(uri, sizeof(uri), "http://%s", ip);
  esp_err_t err = esp_netif_dhcps_stop(ap);
  if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED)
  {
    LOGW(kTag, "captive portal: DHCP server stop failed: %s", esp_err_to_name(err));
    return false;
  }
  err = esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI, uri, std::strlen(uri));
  const esp_err_t start_err = esp_netif_dhcps_start(ap);
  if (err != ESP_OK)
  {
    LOGW(kTag, "captive portal: DHCP option 114 failed: %s", esp_err_to_name(err));
  }
  if (start_err != ESP_OK && start_err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED)
  {
    LOGE(kTag, "captive portal: DHCP server start failed: %s", esp_err_to_name(start_err));
    return false;
  }
  return err == ESP_OK;
}

// Starts the captive portal: after joining the AP the device opens the panel page by itself:
//  - DHCP option 114 (RFC 8910): Android 11+, iOS 14+ ask for this address at once,
//  - a catch-all DNS: older systems check connectivity with an HTTP request to their own domain, which reaches the
//    panel and is redirected (web::).
void portal_start()
{
  if (!enable_dhcp_captive_portal())
  {
    LOGW(kTag, "DHCP captive portal option not set");
  }
  s_ctx.dns_on = s_dns.start(kDnsPort, "*", WiFi.softAPIP());
  if (s_ctx.dns_on)
  {
    LOGI(kTag, "captive portal DNS started");
  }
  else
  {
    LOGE(kTag, "captive portal DNS start failed");
  }
}

// Stops the captive portal DNS.
void portal_stop()
{
  if (s_ctx.dns_on)
  {
    s_dns.stop();
    s_ctx.dns_on = false;
  }
}

namespace
{

// Channel of the last AP start of this boot (net task only): the tie channel of the next survey.
uint8_t s_last_channel = cfg::kApChannel;
// millis() at the start of the running channel survey (net task only).
uint32_t s_survey_ms = 0;
// Deadline of a channel survey: every channel at the longest dwell plus a margin (contract section 25).
constexpr uint32_t kSurveyDeadlineMs = ap_channel::survey_deadline_ms(cfg::kWifiScanMsPerChannel);

// Brings up the configuration AP on `channel` (AP+STA when a network is configured) with the captive portal; the
// password is the product's AP secret (net::ap_secret()) when it has at least 8 characters, otherwise the AP is open.
// The start line names the real channel (the station's when it is connected).  Net task.
void ap_bring_up(uint8_t channel)
{
  const char *pass = net_uplink::ap_passphrase(ap_secret(s_ctx.cfg));
  // The station stays on beside the AP only where it is started (it is the uplink); an Ethernet board runs the AP
  // alone.
  wifi_mode_set(s_up.sta_started && s_ctx.cfg.wifi_ssid[0] != '\0' ? WIFI_AP_STA : WIFI_AP, "AP start");
  build_ap_ssid();
  if (WiFi.softAP(s_ctx.ap_ssid, pass, channel))
  {
    wifi_ap_radio_log();
    s_ctx.ap_on = true;
    ++s_ctx.ap_run;
    ap_log_start();
    // Arduino's auto-reconnect restarts the station after every failed attempt (about every 2.8 s with the full
    // channel scan of sta_init), and each scan takes the one radio off the AP channel: the AP client got the page
    // skeleton but no API answers (operator log 0.3.6).  While the AP runs, step_retry() alone reconnects, every
    // cfg::kWifiRetryPeriodMs; a client on the AP holds it off for at most cfg::kWifiApFallbackMs in a row (roam_step()
    // with reconnect by scan, same bounded guard, R02-01).
    WiFi.setAutoReconnect(false);
    char ip[net_text::kIpv4Cap] = {};
    ip_text(WiFi.softAPIP(), ip, sizeof ip);
    const unsigned ch = WiFi.channel();
    // The password state comes first, unmistakable (operator 2026-11-20); never the passphrase itself.
    if (pass == nullptr)
    {
      LOGW(kTag, "configuration AP '%s' started WITHOUT password (open), ch %u, http://%s", s_ctx.ap_ssid, ch, ip);
    }
    else
    {
      LOGW(kTag, "configuration AP '%s' started WITH password (AP secret), ch %u, http://%s", s_ctx.ap_ssid, ch, ip);
    }
    portal_start();
  }
  else
  {
    LOGE(kTag, "AP start failed");
  }
}

// Ends a channel survey without a choice: one warning, the AP on cfg::kApChannel.  Net task.
void survey_failed(ap_channel::Fail f)
{
  s_ctx.ap_starting = false;
  char buf[96];
  ap_channel::format_failed(cfg::kApChannel, f, buf, sizeof buf);
  LOGW(kTag, "%s", buf);
  ap_bring_up(cfg::kApChannel);
}

// True when an AP start surveys the channels first (contract section 25): the product's switch, a board whose station
// may scan, the station not connected (the AP follows its channel) and the AP interface not up yet (a running AP keeps
// its channel and clients when it is re-configured).
bool survey_wanted()
{
  if constexpr (!cfg::kApChannelSurvey || !board::kNetOffer.wifi)
  {
    return false;
  }
  return !s_ctx.was_connected && (WiFi.getMode() & WIFI_MODE_AP) == 0;
}

// Publishes the per-SSID list of the map just filled by the survey, so the page list exists from the AP start, with
// one log line.  No-op without a map.  Net task.
void publish_map(uint32_t now)
{
  if (!ap_map_valid())
  {
    return;
  }
  wifiscan::Network list[cfg::kWifiScanMaxNetworks];
  const size_t n = ap_map_networks(list, cfg::kWifiScanMaxNetworks);
  scan_publish(false, false, list, n, now);
  LOGI(kTag, "AP map: %u access points, %u networks", static_cast<unsigned>(ap_map_count()),
       static_cast<unsigned>(n));
}

// Reads the records of a finished survey scan into the channel survey and the AP map, logs the choice and brings the
// AP up on it.  Net task.
void survey_done()
{
  const uint32_t now = millis();
  ap_channel::Survey s;
  wifi_ap_record_t rec = {};
  ap_map_begin();
  while (radio_scan_next(rec))
  {
    const int8_t second = rec.second == WIFI_SECOND_CHAN_ABOVE ? 1 : (rec.second == WIFI_SECOND_CHAN_BELOW ? -1 : 0);
    ap_channel::add(s, ap_channel::Seen{rec.primary, second, rec.rssi});
    ap_map_add(rec);
  }
  radio_scan_clear();
  ap_map_end(now);
  publish_map(now);
  const uint8_t ch = ap_channel::pick(s, s_last_channel, cfg::kApChannel);
  s_last_channel = ch;
  char buf[96];
  ap_channel::format_chosen(s, ch, buf, sizeof buf);
  LOGI(kTag, "%s", buf);
  s_ctx.ap_starting = false;
  ap_bring_up(ch);
}

} // namespace

// Starts the configuration AP: at once on the last channel, or, when a survey is wanted, first a scan of every channel
// (hidden networks included) followed by ap_channel_step().  No-op while the AP runs or its survey runs.  Net task.
void ap_start()
{
  if (s_ctx.ap_on || s_ctx.ap_starting)
  {
    return;
  }
  if (!survey_wanted())
  {
    ap_bring_up(s_last_channel);
    return;
  }
  if (s_ctx.radio_scan_on)
  {
    survey_failed(ap_channel::Fail::RadioBusy);
    return;
  }
  const uint32_t now = millis();
  radio_scan_free_station(now);
  if (!radio_scan_start(net_text::ScanOwner::Survey, nullptr, now, true))
  {
    survey_failed(ap_channel::Fail::StartRefused);
    return;
  }
  s_ctx.ap_starting = true;
  s_survey_ms = now;
}

// See state.h: polls the survey scan; aborted by someone else, past its deadline or failed → cfg::kApChannel.
void ap_channel_step(uint32_t now)
{
  if (!s_ctx.ap_starting)
  {
    return;
  }
  if (!s_ctx.radio_scan_on)
  {
    survey_failed(ap_channel::Fail::Aborted);
    return;
  }
  if (now - s_survey_ms >= kSurveyDeadlineMs)
  {
    radio_scan_abort();
    survey_failed(ap_channel::Fail::Timeout);
    return;
  }
  switch (radio_scan_poll(now))
  {
  case RadioScan::Running:
    return;
  case RadioScan::Failed:
    survey_failed(ap_channel::Fail::DriverFailed);
    return;
  case RadioScan::Done:
    survey_done();
    return;
  }
}

// Stops the captive portal and the AP and returns to station mode (the product's unused mode where the station is not
// started).  A channel survey in progress is cancelled instead (the AP never came up).
void ap_stop()
{
  if (s_ctx.ap_starting)
  {
    // cleared first: the scan end returns to the mode without the AP
    s_ctx.ap_starting = false;
    radio_scan_abort();
    LOGI(kTag, "configuration AP start cancelled");
    return;
  }
  if (!s_ctx.ap_on)
  {
    return;
  }
  ap_log_stop(millis());
  portal_stop();
  WiFi.softAPdisconnect(true);
  wifi_mode_set(s_up.sta_started ? WIFI_STA : kWifiModeUnused, "AP stop");
  // The station alone again: Arduino reconnects at once after a drop, or the net task with reconnect by scan
  // (sta_init).
  WiFi.setAutoReconnect(!cfg::kWifiReconnectByScan);
  s_ctx.ap_on = false;
  LOGI(kTag, "configuration AP stopped");
}

namespace
{

// Driver init: the AP name from the MAC (net task, once).
bool ap_init(const board_model::NetIf &)
{
  build_ap_ssid();
  return true;
}

// Driver start: the AP with its captive portal (net task).
void ap_driver_start(uint32_t)
{
  ap_start();
}

// Driver deinit: nothing of its own; the radio goes off with the station driver.
void ap_deinit()
{
}

// Driver poll: Up with the AP address and its clients while the AP runs, Down otherwise (net task).
void ap_poll(LinkStatus &out)
{
  out = LinkStatus{};
  out.link = Link::WifiAp;
  if (!s_ctx.ap_on)
  {
    out.state = LinkState::Down;
    return;
  }
  out.state = LinkState::Up;
  out.has_ip = true;
  ip_text(WiFi.softAPIP(), out.ip, sizeof out.ip);
  ip_text(WiFi.softAPSubnetMask(), out.mask, sizeof out.mask);
  std::uint8_t mac[6] = {};
  mac_text(WiFi.softAPmacAddress(mac), out.mac, sizeof out.mac);
  out.clients = WiFi.softAPgetStationNum();
}

// Driver netif: the access point interface of the Wi-Fi stack.
esp_netif_t *ap_netif()
{
  return esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
}

constexpr link::Driver kApDriver{Link::WifiAp, ap_init,  ap_driver_start, ap_stop,
                                 ap_deinit,    ap_poll,  ap_netif,        nullptr};

} // namespace

// The configuration access point driver.
const link::Driver &link::wifi_ap()
{
  return kApDriver;
}

} // namespace net::internal

namespace net
{

namespace
{

// The refused product suffix was logged (any task: atomic, logged once per boot).
std::atomic<bool> s_suffix_refused_logged{false};

} // namespace

// See net.h: the prefix and the product's suffix (net::ap_ssid_suffix, since 0.27.0) or, without a valid one, the
// last two bytes of the station MAC.  Read from eFuse (esp_read_mac), not from the station netif: on a board whose
// station is not started the netif does not exist and the name was "<prefix>-0000" (Z-565).
bool ap_ssid(char (&out)[kApSsidCap])
{
  char suffix[kApSsidSuffixCap] = {};
  const bool hook = ap_ssid_suffix(suffix);
  suffix[kApSsidSuffixCap - 1] = '\0'; // a hook that filled the whole buffer is refused, never read past
  if (hook && net_text::ap_suffix_ok(suffix))
  {
    return net_text::ap_ssid(cfg::kApSsidPrefix, suffix, out, sizeof out);
  }
  if (hook && !s_suffix_refused_logged.exchange(true))
  {
    LOGW(internal::kTag, "AP name: product suffix refused, MAC suffix used");
  }
  uint8_t mac[6] = {};
  const bool ok = esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK;
  if (!ok)
  {
    std::memset(mac, 0, sizeof mac);
  }
  net_text::mac_suffix(mac, suffix);
  return net_text::ap_ssid(cfg::kApSsidPrefix, suffix, out, sizeof out) && ok;
}

} // namespace net
