// Network module: the net task (uplink decisions, station, Ethernet, access point, SNTP) and the public API of
// net.h.
// Wi-Fi, Ethernet and esp_netif calls only from the net task; other tasks read the snapshot and post requests
// through atomics.

#include "net/net.h"
#include "copy_bounded.h"
#include "net/internal/state.h"
#include "net/product_net.h"
#include "net/internal/addr_text.h"
#include "net_phy.h"
#include "net_text.h"
#include "net/link/link.h"
#include "net/startup_portal/startup_portal.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_sntp.h>

#include <cstring>
#include <ctime>

#include "app/app_config.h"
#include "bsp/board.h"
#include "bsp/bsp.h"
#include "core/config_store.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"

namespace net
{

namespace internal
{

// Settings listener (config_store context): only sets flags; the net task applies the change from its own fresh copy
// of the settings (CR-5).  A save of the network or address group raises s_network_saved: step_requests then decides
// the restart for a changed net_uplink or ap_mode (decided only at boot) or a save in service mode.
void on_config_changed(uint32_t changed)
{
  if ((changed & config_store::kChangedNetwork) != 0)
  {
    s_reconnect.store(true);
  }
  if ((changed & (config_store::kChangedNetwork | config_store::kChangedIpOnly)) != 0)
  {
    s_network_saved.store(true);
  }
  if ((changed & config_store::kChangedIpOnly) != 0)
  {
    s_ip_change.store(true);
  }
  if ((changed & config_store::kChangedTime) != 0)
  {
    s_time_config.store(true);
  }
  // The slug is the host name: a network change restarts the registration too.  Without the registration
  // (kStartupPortal off) the flag is never raised.
  if constexpr (kStartupPortal)
  {
    if ((changed & (config_store::kChangedPortal | config_store::kChangedNetwork)) != 0)
    {
      s_portal_config.store(true);
    }
  }
  // The AP passphrase is the admin password: a password change re-keys a running AP (A2-01, Z-861).
  if ((changed & config_store::kChangedAuth) != 0)
  {
    s_auth_changed.store(true);
  }
}

namespace
{

// Ethernet events already logged (state changes only).  Net task only.
net_uplink::EthLog s_eth_log;

// The PHY registers are read once per link change (the log) and on request of net::phy_registers(), the request path
// only where the product has a reader (kPhyPeriodicRead, net/product_state.h).  No periodic read: it collided with
// the esp_eth link check on the MDIO bus (Z-1024).  The W5500 (eth_spi) has no clause-22 registers: neither read
// happens there (Z-858).
constexpr bool kPhyReadable = net_phy::clause22_readable(board::kFeatures.ethernet, board::kFeatures.eth_spi);
constexpr bool kPhyOnDemand = kPhyReadable && kPhyPeriodicRead;
// The W5500: only its PHYCFGR is read, at link changes and on a `phyinfo` request, never periodically (Z-858).
constexpr bool kW5500 = board::kFeatures.ethernet && board::kFeatures.eth_spi;
static_assert(kPhyRegCount == net_phy::kRegCount, "PHY register count of net and net_phy differ");

// A saved address change (net_uplink::address_apply, NS-2): nothing when an Object Manager bind already put the saved
// address on the interface (the CLU binds once and only writes its parameters, R18), at once when the uplink has an
// address, else on the next connect (pending_ip_config).  Net task, after load_settings().
void apply_address_change(uint32_t now)
{
  switch (net_uplink::address_apply(om_bind_covers_saved(), uplink_has_ip()))
  {
  case net_uplink::AddressApply::Covered:
    s_ctx.pending_ip_config = false;
    LOGI(kTag, "saved address already bound by Object Manager");
    break;
  case net_uplink::AddressApply::ApplyNow:
    s_ctx.pending_ip_config = false;
    apply_ip_config(now);
    break;
  case net_uplink::AddressApply::Pending:
    s_ctx.pending_ip_config = true;
    LOGI(kTag, "IP change requested while offline - will apply on reconnect");
    break;
  }
}

// A saved network or address group (s_network_saved): restarts the panel when net_uplink or ap_mode differ from boot
// or the panel is in service mode (net_uplink::restart_on_save), decided on the freshly saved settings (not the
// factory copy of the factory AP mode) so the newest of two overlapping saves counts (CR-5).  Net task, then
// refreshes the net task copy (load_settings).
void check_uplink_restart()
{
  if (!s_network_saved.exchange(false))
  {
    return;
  }
  // Parsed from the saved settings before load_settings(): in the factory AP mode that copy holds the factory
  // net_uplink / ap_mode, so a saved uplink change would never restart the panel out of that mode.
  config_store::get_into(s_ctx.cfg);
  net_uplink::Uplink uplink = s_boot_uplink;
  net_uplink::ApMode ap = s_boot_ap;
  net_uplink::parse_uplink(s_ctx.cfg.net_uplink, uplink);
  net_uplink::parse_ap_mode(s_ctx.cfg.ap_mode, ap);
  const bool uplink_changed = net_uplink::restart_needed(s_boot_uplink, s_boot_ap, uplink, ap);
  if (net_uplink::restart_on_save(s_service_mode.load(), true, uplink_changed))
  {
    LOGI(kTag, "uplink '%s', AP mode '%s'%s - restart", s_ctx.cfg.net_uplink, s_ctx.cfg.ap_mode,
         s_service_mode.load() ? ", network saved in service mode" : "");
    supervisor::restart_later(supervisor::RestartReason::NetUplink, cfg::kRestartDelayAfterResponseMs);
  }
  load_settings();
}

// A saved admin password (s_auth_changed): refreshes the net task copy and acts on a running configuration AP by
// net_uplink::ap_rekey: a changed key restarts the AP at once, so it never stays keyed with the old password (A2-01,
// Z-861; the restart drops its clients, they join again with the new password); the first key on an open AP waits
// for the next AP start (D-18 amended op. 2026-11-20), so the client setting up the device is not dropped in the
// middle of the setup.  Net task.
void check_auth_change(uint32_t now)
{
  if (!s_auth_changed.exchange(false))
  {
    return;
  }
  // Bounded copy: the product's ap_secret() may return a shorter buffer (a literal "") than kApSecretBytes.
  char old_secret[kApSecretBytes];
  const char *current = ap_secret(s_ctx.cfg);
  const size_t current_len = ::strnlen(current, sizeof old_secret - 1);
  std::memcpy(old_secret, current, current_len);
  old_secret[current_len] = '\0';
  load_settings();
  if constexpr (board::kFeatures.wifi)
  {
    switch (net_uplink::ap_rekey(s_ctx.ap_on, old_secret, ap_secret(s_ctx.cfg)))
    {
    case net_uplink::Rekey::Now:
      LOGI(kTag, "admin password changed - restarting configuration AP");
      link::wifi_ap().stop();
      link::wifi_ap().start(now);
      break;
    case net_uplink::Rekey::Defer:
      LOGI(kTag, "admin password set - configuration AP stays open until its next start");
      break;
    case net_uplink::Rekey::None:
      break;
    }
  }
  std::memset(old_secret, 0, sizeof old_secret);
}

// Applies the requests other tasks posted through atomics: the restart check of a network save, new network
// settings, a new address (apply_address_change; both end a binding of the port 24 shell), new time settings, a scan,
// the shell and OM binds, a scan publication a busy lock refused; then polls a running scan and logs the first time
// synchronisation.  Net task.
[[gnu::noinline]] void step_requests(uint32_t now)
{
  check_uplink_restart();
  check_auth_change(now);
  if (s_reconnect.exchange(false))
  {
    volatile_drop();
    bool sta_started = false;
    if constexpr (board::kFeatures.wifi)
    {
      sta_started = s_up.sta_started;
      if (sta_started)
      {
        apply_settings(now);
      }
    }
    if (!sta_started)
    {
      // The station is not the uplink (yet): only the settings copy; the station driver reads it when it starts.  An
      // address saved together with the network (one kChangedNetwork) applies here too (NS-2: Ethernet).
      load_settings();
      apply_address_change(now);
      uplink_restart_offline(now);
    }
  }
  if (s_ip_change.exchange(false))
  {
    volatile_drop();
    load_settings();
    apply_address_change(now);
  }
  if (s_time_config.exchange(false))
  {
    load_settings();
    time_apply();
  }
  if constexpr (kStartupPortal)
  {
    if (s_portal_config.exchange(false))
    {
      load_settings();
      startup_portal::settings_changed();
    }
  }
  // The scan request and its publication exist only with the Wi-Fi feature, like the /api/wifi/scan route that asks
  // for them (register_wifi_scan); without it they are not built (Z-798).
  if constexpr (board::kFeatures.wifi)
  {
    if (s_scan_req.exchange(false))
    {
      // A board whose station is never the uplink does not scan (the scan would start the station): failed at once.
      if constexpr (board::kNetOffer.wifi)
      {
        scan_start(now);
      }
      else
      {
        scan_publish(false, true, nullptr, 0, now);
      }
    }
  }
  volatile_step(now);
  // A scan publication a busy lock refused (NS-3).
  if constexpr (board::kFeatures.wifi)
  {
    scan_publish_retry();
  }
  if constexpr (board::kNetOffer.wifi)
  {
    if (s_ctx.scan_running)
    {
      scan_poll(now);
    }
  }
  time_sync_step();
  log_time_sync();
  rtc_store_step();
}

// The station just connected: applies an address change that waited for the connection, logs the
// link, starts SNTP when it does not run yet.  Net task.
void on_connected(uint32_t now)
{
  s_ctx.was_connected = true;
  s_ctx.connected_since_ms = now;
  if (s_ctx.pending_ip_config)
  {
    s_ctx.pending_ip_config = false;
    apply_ip_config(now);
  }
  ip_text(WiFi.localIP(), s_ctx.last_sta_ip, sizeof s_ctx.last_sta_ip);
  const int tx = static_cast<int>(WiFi.getTxPower());
  // BSSID and channel show which of several access points took the connection.
  std::uint8_t bssid[6] = {};
  char bssid_txt[net_text::kMacCap] = {};
  mac_text(WiFi.BSSID(bssid), bssid_txt, sizeof bssid_txt);
  LOGI(kTag, "connected to '%s' (AP %s, ch %d), IP %s, RSSI %d dBm, TX limit %d.%02d dBm", s_ctx.cfg.wifi_ssid,
       bssid_txt, static_cast<int>(WiFi.channel()), s_ctx.last_sta_ip, WiFi.RSSI(), tx / 4, (tx % 4) * 25);
  if (!s_ctx.time_started)
  {
    time_apply();
  }
}

// Follows the station link: connect (on_connected), a changed address while connected (logged), and a
// lost connection (logged, starts the offline time).  Net task.
[[gnu::noinline]] void step_link(uint32_t now, bool connected)
{
  if (connected && !s_ctx.was_connected)
  {
    on_connected(now);
  }
  else if (connected && s_ctx.was_connected)
  {
    const IPAddress cur = WiFi.localIP();
    char cur_ip[net_text::kIpv4Cap] = {};
    ip_text(cur, cur_ip, sizeof cur_ip);
    if (!ip_unset(cur) && std::strcmp(s_ctx.last_sta_ip, cur_ip) != 0)
    {
      std::snprintf(s_ctx.last_sta_ip, sizeof s_ctx.last_sta_ip, "%s", cur_ip);
      LOGI(kTag, "IP changed: %s", s_ctx.last_sta_ip);
    }
  }
  else if (!connected && s_ctx.was_connected)
  {
    s_ctx.was_connected = false;
    // Arduino's automatic retry comes first, but only for the reasons of its list (STA.cpp:57-84; not e.g. 34
    // MISSING_ACKS): otherwise the next attempt is step_retry() a full kWifiRetryPeriodMs later.  Reconnect by scan
    // (roam_step) starts at once instead.
    s_ctx.last_attempt_ms = now;
    LOGW(kTag, "connection lost");
  }
}

// API-free name of the DHCP client state of the Ethernet netif for the log ("started", "stopped", "init", "none").
// Net task.
const char *eth_dhcpc_state()
{
  const link::Driver *drv = link::find(Link::Eth);
  esp_netif_t *nif = drv != nullptr ? drv->netif() : nullptr;
  esp_netif_dhcp_status_t st = ESP_NETIF_DHCP_INIT;
  if (nif == nullptr || esp_netif_dhcpc_get_status(nif, &st) != ESP_OK)
  {
    return "none";
  }
  switch (st)
  {
  case ESP_NETIF_DHCP_STARTED: return "started";
  case ESP_NETIF_DHCP_STOPPED: return "stopped";
  case ESP_NETIF_DHCP_INIT: return "init";
  default: return "?";
  }
}

// Reads the W5500 PHYCFGR and publishes it under s_mutex for net::phy_cfg() (W5500 boards; net task, Z-858).
void read_phycfgr()
{
  if constexpr (kW5500)
  {
    uint8_t value = 0;
    const bool ok = link::eth_read_phycfgr(value);
    rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(50));
    if (lock.locked())
    {
      s_phycfg_ok = ok;
      if (ok)
      {
        s_phycfg = value;
      }
    }
  }
}

// Logs the PHY registers once per link change (Z-724): one read of the 32 registers right after the event (the
// esp_eth link check found the change at most 2 s earlier, the net task at most cfg::kNetTaskPeriodMs after it), the
// registers that tell the causes of a loss apart and the state lib/net/net_phy names; the same read goes to the
// unstable link detector (Z-747).  A failed read is logged once by eth_read_phy().  Nothing on a W5500 board, which
// has no such registers: there only PHYCFGR is read for `ipconfig phyinfo` (Z-858); the link up/down lines come from
// the esp_eth events.  Net task.
void log_phy_at_link_change(bool up, uint32_t now)
{
  if constexpr (kPhyReadable)
  {
    uint16_t regs[kPhyRegCount];
    if (!link::eth_read_phy(regs))
    {
      return;
    }
    char text[net_phy::kRegsTextCap];
    net_phy::format_regs(regs, text, sizeof text);
    const char *state = net_phy::hint_name(net_phy::link_hint(regs));
    if (up)
    {
      LOGI(kTag, "Ethernet PHY at link up: %s - %s", text, state);
    }
    else
    {
      LOGW(kTag, "Ethernet PHY at link down: %s - %s", text, state);
    }
    link::eth_phy_link_change(regs, up, now);
  }
  else if constexpr (kW5500)
  {
    static_cast<void>(up);
    static_cast<void>(now);
    read_phycfgr();
  }
  else
  {
    (void)up;
    (void)now;
  }
}

// Logs the Ethernet events of one pass (lib/net/net_uplink EthLog, state changes only): link up with speed and
// duplex, link down, got IP with the gateway, lost IP, and while there is no address the wait line with the DHCP
// client state, at most every cfg::kEthDhcpWaitLogMs.  Net task.
void log_eth_events(uint32_t now, const LinkStatus &eth)
{
  const bool started = eth.state != LinkState::Unused && eth.fault == net_uplink::LinkFault::None;
  const bool link = eth.state == LinkState::NoIp || eth.state == LinkState::Up;
  const uint8_t ev = s_eth_log.step(started, link, eth.has_ip, now, cfg::kEthDhcpWaitLogMs);
  if ((ev & net_uplink::kEthLinkUp) != 0)
  {
    // The DHCP client state at link up tells the Z-566 hypotheses apart (stopped/init = client not restarted).
    LOGI(kTag, "Ethernet link up: %u Mb/s %s duplex, DHCP client %s", static_cast<unsigned>(eth.speed_mbps),
         eth.full_duplex ? "full" : "half", eth_dhcpc_state());
    log_phy_at_link_change(true, now);
  }
  if ((ev & net_uplink::kEthLinkDown) != 0)
  {
    LOGW(kTag, "Ethernet link down (link losses %u)", static_cast<unsigned>(eth.link_downs));
    log_phy_at_link_change(false, now);
  }
  if ((ev & net_uplink::kEthGotIp) != 0)
  {
    LOGI(kTag, "Ethernet got IP %s, gateway %s (leases %u)", eth.ip, eth.gw, static_cast<unsigned>(eth.leases));
  }
  if ((ev & net_uplink::kEthLostIp) != 0)
  {
    LOGW(kTag, "Ethernet lost IP");
  }
  if ((ev & net_uplink::kEthNoAddress) != 0)
  {
    LOGW(kTag, "no Ethernet address \u2013 waiting for DHCP (link %s, DHCP client %s)", link ? "up" : "down",
         eth_dhcpc_state());
  }
}

// Follows the Ethernet uplink (Ethernet boards): logs its events (log_eth_events); when it gets an address, applies an
// address change that waited for it and starts SNTP when it does not run yet.  Net task.
void step_eth(uint32_t now, const LinkStatus &eth)
{
  log_eth_events(now, eth);
  const bool up = s_up.actions.uplink == Link::Eth && eth.state == LinkState::Up;
  if (up && !s_up.eth_was_up)
  {
    s_up.eth_was_up = true;
    s_ctx.connected_since_ms = now;
    core_text::copy_bounded(s_ctx.last_sta_ip, eth.ip, sizeof(s_ctx.last_sta_ip) - 1);
    if (s_ctx.pending_ip_config)
    {
      s_ctx.pending_ip_config = false;
      apply_ip_config(now);
    }
    if (!s_ctx.time_started)
    {
      time_apply();
    }
  }
  else if (!up && s_up.eth_was_up)
  {
    s_up.eth_was_up = false;
  }
}

// Makes the uplink's netif the default route once it has an address (IDF's route priority would prefer the
// station over Ethernet); again after the uplink was lost, because the stack may move the default on link events.
// Net task.
void apply_default_netif(const net_uplink::Actions &a)
{
  if (!a.uplink_up)
  {
    s_up.default_netif = Link::None;
    return;
  }
  if (s_up.default_netif == a.uplink)
  {
    return;
  }
  s_up.default_netif = a.uplink;
  const link::Driver *drv = link::find(a.uplink);
  esp_netif_t *nif = drv != nullptr ? drv->netif() : nullptr;
  if (nif == nullptr)
  {
    LOGW(kTag, "default route: no netif for %s", net_uplink::link_name(a.uplink));
    return;
  }
  const esp_err_t err = esp_netif_set_default_netif(nif);
  if (err != ESP_OK)
  {
    LOGW(kTag, "default route on %s failed: %s", net_uplink::link_name(a.uplink), esp_err_to_name(err));
  }
}

// Logs the uplink decision and service mode once each, when they are taken.  Net task.
void log_uplink_decisions(const net_uplink::Actions &before, const net_uplink::Actions &a)
{
  if (a.decided && !before.decided)
  {
    LOGI(kTag, "uplink: %s", net_uplink::link_name(a.uplink));
  }
  if (a.service_mode && !before.service_mode)
  {
    // Without Wi-Fi there is no AP: the panel waits for a lease and is configured over Ethernet.
    LOGW(kTag, "service mode: factory settings and no Ethernet address - %s, CLU not started",
         board::kFeatures.wifi ? "AP on" : "no AP (no Wi-Fi), DHCP retried");
  }
}

// Starts the station when it becomes the uplink and starts / stops the configuration AP as the decisions `a` of input
// `in` say (boards with the feature `wifi`).  Net task.
void step_wifi_links(uint32_t now, const net_uplink::Input &in, const net_uplink::Actions &a)
{
  if (a.run_sta && !s_up.sta_started)
  {
    s_up.sta_started = true;
    link::wifi_sta().start(now);
  }
  if (a.run_ap && !s_ctx.ap_on && !s_ctx.ap_starting)
  {
    if (in.ap_requested)
    {
      LOGI(kTag, "configuration AP started on request from the service screen");
    }
    else if (in.sta_configured && a.uplink == Link::WifiSta)
    {
      LOGW(kTag, "no connection to '%s' for %lu s - starting configuration AP", s_ctx.cfg.wifi_ssid,
           static_cast<unsigned long>(cfg::kWifiApFallbackMs / 1000));
    }
    link::wifi_ap().start(now);
  }
  else if (!a.run_ap && (s_ctx.ap_on || s_ctx.ap_starting))
  {
    link::wifi_ap().stop();
  }
}

// Runs the uplink decisions of one pass (lib/net/net_uplink) and follows them: starts Ethernet while it may be the
// uplink, starts the station when it becomes the uplink, starts and stops the configuration AP (fallback after
// cfg::kWifiApFallbackMs without the uplink, at once without a configured network or admin password, off after
// cfg::kApShutdownGraceMs once the uplink is up, the product's admin password is set and nobody uses the AP), and sets
// the default route.  `connected`: the station link as step() counts it.  Net task.
[[gnu::noinline]] void step_uplink(uint32_t now, bool connected)
{
  net_uplink::Input in;
  in.uplink = s_boot_uplink;
  in.ap_mode = s_boot_ap;
  in.board_eth = board::kNetOffer.eth;
  in.board_wifi = board::kNetOffer.wifi;
  in.board_ap = board::kFeatures.wifi;
  LinkStatus eth;
  if constexpr (board::kFeatures.ethernet)
  {
    link::eth().poll(eth);
  }
  in.eth = eth.state;
  in.eth_has_ip = eth.has_ip;
  in.sta = connected ? LinkState::Up : LinkState::Connecting;
  in.sta_configured = s_ctx.cfg.wifi_ssid[0] != '\0';
  in.now_ms = now - s_up.start_ms;
  in.loaded_from_nvs = s_up.loaded_from_nvs;
  in.ap_requested = s_ap_req.load();
  in.admin_set = admin_set(s_ctx.cfg); // product hook (product_net.h): the AP stays on until the panel is set up
  in.ap_hold = trial_active();         // the Wi-Fi setup trial's client reads its result on the AP (section 26)
  // Access point only after repeated web server crashes (crash escalation): the planner still runs, its links do not.
  net_uplink::Actions a = s_planner.step(in);
  if (supervisor::net_mode() == supervisor::NetMode::ApOnly)
  {
    a = net_uplink::ap_only(a, board::kFeatures.wifi);
  }
  if (net_uplink::ap_request_done(in.ap_requested, a))
  {
    s_ap_req.store(false);
  }
  log_uplink_decisions(s_up.actions, a);
  s_up.actions = a;
  s_service_mode.store(a.service_mode);
  if constexpr (board::kFeatures.ethernet)
  {
    if (a.run_eth)
    {
      link::eth().start(now); // no-op once started (or after a failed start)
    }
    step_eth(now, eth);
  }
  // The Wi-Fi drivers exist only with the feature (the planner never asks for them without it).
  if constexpr (board::kFeatures.wifi)
  {
    step_wifi_links(now, in, a);
  }
  apply_default_netif(a);
}

// Station retries while it has a network and no connection: every cfg::kWifiRetryPeriodMs unless someone uses the AP
// or a scan runs.  Net task.
[[gnu::noinline]] void step_retry(uint32_t now, bool connected)
{
  if (!s_up.sta_started || connected || s_ctx.cfg.wifi_ssid[0] == '\0')
  {
    return;
  }
  // A connect attempt scans every channel and there is one radio, so an AP client loses its link meanwhile. While
  // someone configures the device through the AP the retries wait, but at most cfg::kWifiApFallbackMs in a row
  // (ap_pause_blocks(), R02-01); then one attempt runs. Saving new settings starts a connect at once anyway.
  // A Wi-Fi setup trial connects despite its own client on the AP (section 26).
  const bool ap_client = s_ctx.ap_on && WiFi.softAPgetStationNum() > 0 && !trial_active();
  const bool paused = ap_pause_blocks(now, ap_client);
  if (!paused && !s_ctx.scan_running && now - s_ctx.last_attempt_ms > cfg::kWifiRetryPeriodMs)
  {
    WiFi.disconnect(false, false);
    sta_begin(now);
    ap_pause_attempt_started(now);
  }
}

} // namespace

// One pass of the net task: applies requested changes, keeps the station/AP state and logs connects.  Without the
// feature `wifi` only the uplink decisions run (no station link to follow).
void step(uint32_t now)
{
  step_requests(now);
  if constexpr (board::kFeatures.wifi)
  {
    // While a shell unbind is in force the station has no address until a restart or a later bind (like the CLU,
    // F-103): the association alone counts as connected, so no reconnect loop and no configuration AP.
    // A link that reads up counts only after a connect event of the last start (Z-591: right after a settings
    // change the status bits still describe the dropped association).
    const bool connected = net_bind::sta_connect_counts(
        net_bind::sta_link_up(WiFi.status() == WL_CONNECTED, WiFi.STA.connected(), volatile_unbound()),
        s_sta_connect_events.load(), s_ctx.sta_begin_events);
    step_link(now, connected);
    ap_channel_step(now);
    step_uplink(now, connected);
    link_loss_step(now, connected);
    // Reconnect by scan (since 0.9.8) replaces Arduino's automatic reconnect and the periodic retry.
    if constexpr (cfg::kWifiReconnectByScan)
    {
      roam_step(now, connected);
    }
    else
    {
      step_retry(now, connected);
    }
    trial_step(now, connected);
    ap_log_step(now);
    ap_stats_step(now);
  }
  else
  {
    step_uplink(now, false);
  }
}

// Copies the settings for the net task; the factory AP mode replaces the network fields by the defaults (a failure
// for lack of memory keeps the stored ones and is logged by config_store).
void load_settings()
{
  config_store::get_into(s_ctx.cfg);
  if (supervisor::net_mode() == supervisor::NetMode::FactoryAp)
  {
    config_store::factory_network_into(s_ctx.cfg);
  }
  trial_overlay(s_ctx.cfg); // a running Wi-Fi setup trial keeps its credentials over every reload (section 26)
}

// Fallback time of the uplink from `now` (millis()), on the time base of the decisions.
void uplink_restart_offline(uint32_t now)
{
  s_planner.restart_offline(now - s_up.start_ms);
}

// True when the AP mode at boot is "fallback" (the AP may run without a configured network).
bool ap_allowed()
{
  return s_boot_ap == net_uplink::ApMode::Fallback;
}

namespace
{

// Fills the link entries and the uplink fields of `st` from the drivers and the last decisions (net task).  The
// station entry only where Wi-Fi can be the uplink; the Ethernet entry only on boards with the Ethernet driver.
void snapshot_links(Status &st)
{
  if constexpr (board::kNetOffer.wifi)
  {
    link::wifi_sta().poll(st.links[kLinkSta]);
  }
  if constexpr (board::kFeatures.wifi)
  {
    link::wifi_ap().poll(st.links[kLinkAp]);
  }
  if constexpr (board::kFeatures.ethernet)
  {
    link::eth().poll(st.links[kLinkEth]);
  }
  st.uplink = s_up.actions.uplink;
  st.service_mode = s_up.actions.service_mode;
  st.service_decided = s_up.actions.service_decided;
  st.ap_allowed = board::kFeatures.wifi && s_boot_ap != net_uplink::ApMode::Off;
  for (const LinkStatus &l : st.links)
  {
    if (l.link == st.uplink && st.uplink != Link::None)
    {
      st.uplink_up = l.state == LinkState::Up;
    }
  }
}

// Address fields of the station uplink while it is connected: SSID, address, DHCP lease or static values, DNS
// servers (an empty second DNS instead of "0.0.0.0", so the CLU does not see it), whether the address came from DHCP,
// signal and connection time.
void snapshot_sta_addr(Status &st, uint32_t now)
{
  core_text::copy_bounded(st.ssid, s_ctx.cfg.wifi_ssid, sizeof(st.ssid) - 1);
  ip_text(WiFi.localIP(), st.ip, sizeof st.ip);
  ip_text(WiFi.gatewayIP(), st.gw, sizeof st.gw);
  ip_text(WiFi.subnetMask(), st.mask, sizeof st.mask);
  ip_text(WiFi.dnsIP(0), st.dns1, sizeof st.dns1);
  const IPAddress dns2 = WiFi.dnsIP(1);
  if (!ip_unset(dns2))
  {
    ip_text(dns2, st.dns2, sizeof st.dns2);
  }
  st.dhcp = link_dhcp(Link::WifiSta);
  st.rssi = static_cast<int8_t>(WiFi.RSSI());
  std::uint8_t bssid[6] = {};
  mac_text(WiFi.BSSID(bssid), st.bssid, sizeof st.bssid);
  st.channel = static_cast<uint8_t>(WiFi.channel());
  st.connected_for_s = (now - s_ctx.connected_since_ms) / 1000;
}

// Address fields of the Ethernet uplink with an address: address, mask, gateway from the link entry, the DNS servers
// of its netif (an empty second DNS instead of "0.0.0.0"), whether the address came from DHCP, the connection time
// and its MAC.
void snapshot_eth_addr(Status &st, uint32_t now)
{
  const LinkStatus &eth = st.links[kLinkEth];
  core_text::copy_bounded(st.ip, eth.ip, sizeof(st.ip) - 1);
  core_text::copy_bounded(st.mask, eth.mask, sizeof(st.mask) - 1);
  core_text::copy_bounded(st.gw, eth.gw, sizeof(st.gw) - 1);
  core_text::copy_bounded(st.mac, eth.mac, sizeof(st.mac) - 1);
  const link::Driver *drv = link::find(Link::Eth);
  esp_netif_t *nif = drv != nullptr ? drv->netif() : nullptr;
  esp_netif_dns_info_t dns{};
  if (nif != nullptr && esp_netif_get_dns_info(nif, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK)
  {
    snprintf(st.dns1, sizeof(st.dns1), IPSTR, IP2STR(&dns.ip.u_addr.ip4));
  }
  if (nif != nullptr && esp_netif_get_dns_info(nif, ESP_NETIF_DNS_BACKUP, &dns) == ESP_OK &&
      dns.ip.u_addr.ip4.addr != 0)
  {
    snprintf(st.dns2, sizeof(st.dns2), IPSTR, IP2STR(&dns.ip.u_addr.ip4));
  }
  st.dhcp = link_dhcp(Link::Eth);
  st.connected_for_s = (now - s_ctx.connected_since_ms) / 1000;
}

// Address fields while the Ethernet uplink has no address (boards with the feature `wifi`): the Wi-Fi MAC, then the
// station's fields while it is connected, else the AP's while it runs, else the configured SSID; the AP clients and
// address while the AP runs.  Net task.
void snapshot_wifi_addr(Status &st, uint32_t now, bool sta_up)
{
  std::uint8_t mac[6] = {};
  mac_text(WiFi.macAddress(mac), st.mac, sizeof st.mac);
  if (sta_up)
  {
    snapshot_sta_addr(st, now);
  }
  else if (st.ap_active)
  {
    core_text::copy_bounded(st.ssid, s_ctx.ap_ssid, sizeof(st.ssid) - 1);
    ip_text(WiFi.softAPIP(), st.ip, sizeof st.ip);
  }
  else
  {
    core_text::copy_bounded(st.ssid, s_ctx.cfg.wifi_ssid, sizeof(st.ssid) - 1);
  }
  if (st.ap_active)
  {
    st.ap_clients = WiFi.softAPgetStationNum();
    ip_text(WiFi.softAPIP(), st.ap_ip, sizeof st.ap_ip);
  }
}

// Network mode of the snapshot by net_uplink::net_mode(): off, the uplink up (Ethernet with an address, or the
// station), AP running, else connecting.
Mode snapshot_mode(bool eth_uplink, bool eth_has_ip, bool sta_up, bool ap_active)
{
  net_uplink::ModeInput in;
  in.off = s_ctx.off;
  in.eth_uplink = eth_uplink;
  in.eth_has_ip = eth_has_ip;
  in.sta_up = sta_up;
  in.ap_active = ap_active;
  return net_uplink::net_mode(in);
}

// On a W5500 board reads the PHYCFGR asked by net::phy_cfg() (Z-858).  Net task.
void snapshot_phy()
{
  if constexpr (kW5500)
  {
    if (s_phycfg_req.exchange(false))
    {
      read_phycfgr();
    }
  }
}

// Answers an open net::phy_registers() request (Z-1024): reads the 32 registers, publishes them and the result under
// s_mutex, then marks the request number answered.  Only on boards with a reader (kPhyOnDemand).  Net task, every
// pass.
void serve_phy_request()
{
  if constexpr (kPhyOnDemand)
  {
    const uint32_t asked = s_phy_req_asked.load();
    if (net_phy::request_answered(s_phy_req_done.load(), asked))
    {
      return;
    }
    uint16_t regs[kPhyRegCount];
    const bool ok = link::eth_read_phy(regs);
    {
      rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(50));
      if (lock.locked())
      {
        s_phy_ok = ok;
        if (ok)
        {
          std::memcpy(s_phy_regs, regs, sizeof regs);
        }
      }
    }
    s_phy_req_done.store(asked);
  }
}

} // namespace

// Builds the Status snapshot from the link states and publishes it under the mutex (net task).  The address fields
// are the Ethernet uplink's when it has an address, else the station's while connected, else the AP's.
void update_snapshot(uint32_t now)
{
  Status st;
  st.read = true;
  snapshot_links(st);
  const bool sta_up = st.links[kLinkSta].state == LinkState::Up;
  const bool eth_up = st.uplink == Link::Eth && st.links[kLinkEth].state == LinkState::Up;
  st.ap_active = s_ctx.ap_on;
  st.ap_run = s_ctx.ap_run;
  st.mode = snapshot_mode(st.uplink == Link::Eth, eth_up, sta_up, st.ap_active);
  core_text::copy_bounded(st.last_ip, s_ctx.last_sta_ip, sizeof(st.last_ip) - 1);
  if (eth_up)
  {
    snapshot_eth_addr(st, now);
  }
  else if constexpr (board::kFeatures.wifi)
  {
    snapshot_wifi_addr(st, now, sta_up);
  }
  else
  {
    // No Wi-Fi: the Ethernet MAC also while it has no address.
    core_text::copy_bounded(st.mac, st.links[kLinkEth].mac, sizeof(st.mac) - 1);
  }
  st.time_synced = s_time_synced.load() || time(nullptr) > kMinValidEpoch;
  st.time_source = static_cast<TimeSource>(s_time_source.load());
  st.last_sync_epoch = s_last_sync_epoch.load();
  // The radio power only while Wi-Fi runs (Arduino warns on every call with Wi-Fi off: Ethernet boards).
  if constexpr (board::kFeatures.wifi)
  {
    if (s_up.sta_started || s_ctx.ap_on)
    {
      st.tx_power_qdbm = static_cast<int8_t>(WiFi.getTxPower());
    }
  }
  st.ip_config_error = s_ctx.ip_config_error;
  st.power_save = !s_ctx.off && power_save_applied();
  core_text::copy_bounded(st.hostname, s_ctx.cfg.hostname, sizeof(st.hostname) - 1);
  product_status_fill(st.product, s_ctx.product, s_ctx.off);
  snapshot_phy();

  if constexpr (kStartupPortal)
  {
    startup_portal::note_uplink(st);
  }

  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(50));
  if (lock.locked())
  {
    s_status = st;
  }
}

namespace
{

// Prepares the link drivers of the board's network interfaces once: an RMII interface gives the Ethernet driver
// (boards with the feature `ethernet`), a Wi-Fi interface the configuration AP and, where Wi-Fi may be the uplink,
// the station.  Net task.
void init_links()
{
  for (uint8_t i = 0; i < board::kSpec.netif_count; ++i)
  {
    const board_model::NetIf &nif = board::kSpec.netifs[i];
    // An Ethernet interface goes to the board's Ethernet driver: RMII or W5500, the one the feature eth_spi selects
    // (validate() rule 3 refuses a netif whose driver the build leaves out).
    if (nif.kind == board_model::NetKind::EthRmii || nif.kind == board_model::NetKind::EthSpiW5500)
    {
      if constexpr (board::kFeatures.ethernet)
      {
        if (!link::eth().init(nif))
        {
          LOGE(kTag, "Ethernet link init failed");
        }
      }
      continue;
    }
    if (nif.kind != board_model::NetKind::WifiNative && nif.kind != board_model::NetKind::WifiHosted)
    {
      continue;
    }
    // Without the feature `wifi` the Wi-Fi drivers are not built: the radio stays off.
    if constexpr (board::kFeatures.wifi)
    {
      if ((board::kNetOffer.wifi && !link::wifi_sta().init(nif)) || !link::wifi_ap().init(nif))
      {
        LOGE(kTag, "Wi-Fi link init failed");
      }
    }
  }
}

} // namespace

// Body of the net task: prepares the links once, then runs step(), the snapshot and the startupPortal step and feeds
// the watchdog in a loop; between passes it runs the posted TCP connects (CLU images, Z-878).
void task(void *)
{
  supervisor::register_task(supervisor::Task::Net);
  supervisor::mark(supervisor::Task::Net, supervisor::Stage::Wifi);

  load_settings();
  s_up.start_ms = millis();
  s_up.loaded_from_nvs = config_store::loaded_from_nvs();
  init_links();
  if constexpr (kStartupPortal)
  {
    startup_portal::init();
  }
  sntp_set_time_sync_notification_cb(on_time_sync);
  // The station starts on the first pass, once the uplink decision makes it the uplink (at once on Wi-Fi boards).

  uint32_t last_snapshot = 0;
  for (;;)
  {
    supervisor::feed(supervisor::Task::Net);
    const uint32_t now = millis();
    // Without a product shutdown the branch, the request flag and the confirmation semaphore are not built.
    if (kNetShutdown && s_shutdown_req.load())
    {
      if (!s_ctx.off)
      {
        // Only the radio goes off before deep sleep; a board without Wi-Fi just marks the network off.
        if constexpr (board::kFeatures.wifi)
        {
          do_shutdown();
        }
        else
        {
          s_ctx.off = true;
        }
        update_snapshot(now);
      }
      xSemaphoreGive(s_shutdown_done);
    }
    else
    {
      step(now);
      tx_power_step(power_save_step());
      serve_phy_request();
      if (now - last_snapshot >= kSnapshotPeriodMs)
      {
        last_snapshot = now;
        update_snapshot(now);
        // After the snapshot, outside its lock: the startupPortal schedule; its exchange runs in the portal task and
        // never blocks this one (Z-853, startup_portal.h).
        if constexpr (kStartupPortal)
        {
          startup_portal::step(now);
        }
      }
    }
    net_task_wait(cfg::kNetTaskPeriodMs);
  }
}

} // namespace internal

// API name of the network mode ("off", "connecting", "sta", "ap", "eth").
const char *mode_name(Mode m)
{
  return net_uplink::net_mode_name(m);
}

// Starts the TCP/IP stack synchronously and creates the net task; false only when the stack fails.
bool start()
{
  if (internal::s_task != nullptr)
  {
    return true;
  }
  // The TCP/IP stack starts here, synchronously: web::start() creates the server socket
  // right after net::start(), and WiFi.mode() in the "net" task would start the stack only
  // later (socket() before tcpip_init() = an lwIP assert, a restart loop).
  // Network.begin() calls esp_netif_init() only once; WiFi.mode() uses the same one.
  if (!Network.begin())
  {
    LOGE(internal::kTag, "TCP/IP stack init failed");
    return false;
  }
  internal::s_mutex = xSemaphoreCreateMutexStatic(&internal::s_mutex_buf);
  if constexpr (internal::kNetShutdown)
  {
    internal::s_shutdown_done = xSemaphoreCreateBinaryStatic(&internal::s_shutdown_done_buf);
  }
  // The uplink settings at boot, before the listener that compares changes with them. Read through the settings
  // copy of the net task (not started yet, so nobody else uses it): no Settings temporary on the loopTask stack.
  internal::load_settings();
  net_uplink::parse_uplink(internal::s_ctx.cfg.net_uplink, internal::s_boot_uplink);
  net_uplink::parse_ap_mode(internal::s_ctx.cfg.ap_mode, internal::s_boot_ap);
  config_store::add_listener(internal::on_config_changed);
  // bsp::init() ran before: a clock restored from the board RTC is the first time source; a valid clock without it was
  // kept across a software restart (F6).
  internal::s_time_source.store(static_cast<uint8_t>(
    core_clock::start_source(bsp::status().rtc_time_set, static_cast<int64_t>(time(nullptr)))));
  // Factory AP of the crash escalation: the access point runs at once (the manual request of the service screen).
  // Access point only: the planner's actions are replaced on every pass (step_uplink).
  if (supervisor::net_mode() != supervisor::NetMode::Normal)
  {
    LOGW(internal::kTag, "crash escalation: network mode %s", crash_escalation::net_mode_name(supervisor::net_mode()));
  }
  if (supervisor::net_mode() == supervisor::NetMode::FactoryAp)
  {
    internal::s_ap_req.store(true);
  }
  const cfg::TaskSpec &spec = cfg::kTaskNet;
  if (xTaskCreatePinnedToCore(internal::task, spec.name, spec.stack_bytes, nullptr, spec.priority, &internal::s_task,
                             spec.core) != pdPASS)
  {
    internal::s_task = nullptr;
    LOGE(internal::kTag, "task create failed");
  }
  return true; // the stack runs without the task too, so the web server can start
}

// Copy of the latest snapshot; an empty Status (read = false) when the mutex is not taken in time. Any task.
Status status()
{
  rtos::MutexLock lock(internal::s_mutex, pdMS_TO_TICKS(50));
  if (!lock.locked())
  {
    return Status{};
  }
  return internal::s_status;
}

// Asks the net task for a read of the PHY registers and waits for its answer at most internal::kPhyRequestWaitMs
// (Z-1024), polling every 10 ms; then copies the registers.  false without a reader (kPhyOnDemand: a constant false
// and nothing linked, Z-803), when the answer did not come in time, after a failed read or when the mutex is not taken
// in time.  Any task but the net task (it would wait for itself); blocks the caller up to kPhyRequestWaitMs.
bool phy_registers(uint16_t (&out)[kPhyRegCount])
{
  if constexpr (!internal::kPhyOnDemand)
  {
    return false;
  }
  constexpr uint32_t kPollMs = 10;
  const uint32_t asked = internal::s_phy_req_asked.fetch_add(1) + 1;
  internal::wake_net_task();
  for (uint32_t waited = 0; !net_phy::request_answered(internal::s_phy_req_done.load(), asked); waited += kPollMs)
  {
    if (waited >= internal::kPhyRequestWaitMs)
    {
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
  rtos::MutexLock lock(internal::s_mutex, pdMS_TO_TICKS(50));
  if (!lock.locked() || !internal::s_phy_ok)
  {
    return false;
  }
  std::memcpy(out, internal::s_phy_regs, sizeof out);
  return true;
}

// The PHYCFGR value read last; asks the net task for a fresh read (W5500 boards, Z-858).  Any task.
bool phy_cfg(uint8_t &out)
{
  if constexpr (internal::kW5500)
  {
    internal::s_phycfg_req.store(true);
    rtos::MutexLock lock(internal::s_mutex, pdMS_TO_TICKS(50));
    if (!lock.locked() || !internal::s_phycfg_ok)
    {
      return false;
    }
    out = internal::s_phycfg;
    return true;
  }
  else
  {
    static_cast<void>(out);
    return false;
  }
}

// Asks the net task for a network scan and marks the result as pending. Any task.
void request_scan()
{
  internal::s_scan_req.store(true);
  rtos::MutexLock lock(internal::s_mutex, pdMS_TO_TICKS(50));
  if (lock.locked())
  {
    internal::s_scan.scanning = true; // requested, so a read right after the request does not show the old "done"
  }
}

// Copy of the latest scan result with its age; empty when the mutex is not taken in time. Any task.
ScanResult scan_result()
{
  ScanResult r;
  rtos::MutexLock lock(internal::s_mutex, pdMS_TO_TICKS(50));
  if (!lock.locked())
  {
    return r;
  }
  r = internal::s_scan;
  r.age_ms = internal::s_scan_have_result ? millis() - internal::s_scan_done_ms : UINT32_MAX;
  return r;
}

// Copy of the published AP map rows with their age (net.h); SIZE_MAX when the mutex is not taken in time. Any task.
size_t ap_list(ApRow *out, size_t cap, uint32_t &age_ms)
{
  age_ms = UINT32_MAX;
  if constexpr (cfg::kApMapSize == 0)
  {
    return 0;
  }
  rtos::MutexLock lock(internal::s_mutex, pdMS_TO_TICKS(50));
  if (!lock.locked())
  {
    return SIZE_MAX;
  }
  if (!internal::s_ap_rows_have || internal::s_ap_rows == nullptr || out == nullptr)
  {
    return 0;
  }
  const size_t n = internal::s_ap_rows_n < cap ? internal::s_ap_rows_n : cap;
  std::memcpy(out, internal::s_ap_rows, n * sizeof(ApRow));
  age_ms = millis() - internal::s_ap_rows_ms;
  return n;
}

// Asks the net task to start the configuration AP now (request_config_ap() in net.h). Any task.
void request_config_ap()
{
  internal::s_ap_req.store(true);
}

// Asks the net task to reconnect with the current settings. Any task.
void request_reconnect()
{
  internal::s_reconnect.store(true);
}

// Asks the net task to turn the radio off and waits for it at most cfg::kNetShutdownWaitMs.  Called only by deep sleep
// (boards with the feature deep_sleep).
void shutdown()
{
  if (internal::s_task == nullptr || internal::s_shutdown_done == nullptr)
  {
    return;
  }
  internal::s_shutdown_req.store(true);
  if (xSemaphoreTake(internal::s_shutdown_done, pdMS_TO_TICKS(cfg::kNetShutdownWaitMs)) != pdTRUE)
  {
    LOGW(internal::kTag, "shutdown not confirmed in time");
  }
}

// Formats the local time with `fmt` into `buf`; false while the clock is not synced or the buffer is empty.
bool local_time(char *buf, size_t len, const char *fmt)
{
  const time_t now = time(nullptr);
  if (now < internal::kMinValidEpoch || buf == nullptr || len == 0)
  {
    return false;
  }
  struct tm t;
  localtime_r(&now, &t);
  return strftime(buf, len, fmt, &t) != 0;
}

// SetDateTime set the clock: the next snapshot reports time.source "set".
void note_time_set()
{
  internal::s_time_source.store(static_cast<uint8_t>(TimeSource::Set));
}

// "Sync now": only the flag; the net task restarts SNTP at its next step (time_sync_step()).
void request_time_sync()
{
  internal::s_time_sync_req.store(true);
}

} // namespace net
