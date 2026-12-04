// Reconnect by scan and roaming of the Wi-Fi station (since 0.9.8; cfg::kWifiReconnectByScan, cfg::kWifiRoamEnabled):
// after a lost or failed connection the net task scans every channel for the configured network and joins its
// strongest access point by BSSID and channel, with a backoff between attempts (lib/net/net_wifi_roam Reconnector);
// a connection weaker than the roam threshold for the hold time scans in the background, at most once per minimum
// interval, and moves to an access point stronger by the margin (Roamer).  No roam scan or move while a web request
// runs (core/mem_busy: every route handler, so also a firmware upload) or the radio is busy otherwise.  Built only on
// boards with the feature `wifi` (scripts/build/features.py).  Net task only; the disconnect event callback only
// counts.

#include "net/internal/state.h"
#include "net/internal/addr_text.h"
#include "net_text.h"
#include "net/link/wifi_bss.h"

#include <WiFi.h>
#include <esp_wifi.h>

#include <atomic>
#include <cstring>

#include "app/app_config.h"
#include "core/log.h"
#include "core/mem_busy.h"
#include "core/supervisor.h"
#include "net_wifi_roam.h"

static_assert(!cfg::kWifiRoamEnabled || cfg::kWifiReconnectByScan, "roaming needs kWifiReconnectByScan");
static_assert(cfg::kWifiReconnectBackoffMs > 0 && cfg::kWifiReconnectBackoffMs <= cfg::kWifiRetryPeriodMs,
              "reconnect backoff must start above 0 and at most at kWifiRetryPeriodMs");
static_assert(cfg::kWifiConnectTimeoutMs > 0, "connect attempt timeout must be above 0");
static_assert(cfg::kWifiRoamThresholdDbm < 0, "roam threshold is a negative dBm value");
static_assert(cfg::kWifiRoamHoldMs > 0 && cfg::kWifiRoamMinIntervalMs >= cfg::kWifiRoamHoldMs,
              "roam hold above 0 and the minimum interval not shorter than the hold");
static_assert(cfg::kWifiRoamPeriodicMs == 0 || cfg::kWifiRoamPeriodicMs >= cfg::kWifiRoamMinIntervalMs,
              "periodic roam scans 0 (off) or not more often than the minimum interval");
static_assert(cfg::kWifiLinkLossRestartMs == 0 || cfg::kWifiLinkLossRestartMs >= cfg::kWifiRetryPeriodMs,
              "link loss restart 0 (off) or not shorter than one retry period");

namespace net::internal
{

namespace
{

// Purpose of the own scan that runs.
enum class OwnScan : uint8_t
{
  None,
  Reconnect,
  Roam,
};

constexpr wifi_roam::ReconnectPolicy kReconnectPolicy{cfg::kWifiReconnectBackoffMs, cfg::kWifiRetryPeriodMs,
                                                      cfg::kWifiConnectTimeoutMs};
constexpr wifi_roam::RoamPolicy kRoamPolicy{cfg::kWifiRoamEnabled, cfg::kWifiRoamThresholdDbm, cfg::kWifiRoamHoldMs,
                                            cfg::kWifiRoamMinIntervalMs, cfg::kWifiRoamPeriodicMs};

// Net task state of this file.
wifi_roam::Reconnector s_reconnect_sm{kReconnectPolicy};
wifi_roam::Roamer s_roamer{kRoamPolicy};
// Restart after a long station link loss (since 0.18.0, cfg::kWifiLinkLossRestartMs; link_loss_step()).
wifi_roam::LinkLossRestart s_link_loss{cfg::kWifiLinkLossRestartMs};
OwnScan s_own = OwnScan::None;
uint8_t s_roam_from[wifi_roam::kBssidBytes] = {}; // BSSID of the connection when the roam scan started
// Failure disconnects (every reason but the own leave) counted by the event callback (Arduino event task, fetch_add
// on an SRAM static); the net task compares the count with the one taken at the start of the attempt.
std::atomic<uint32_t> s_fail_events{0};
uint32_t s_fail_events_at_attempt = 0;
// Bounded wait of a reconnect for a configuration AP client (R02-01, ap_pause_blocks()).
wifi_roam::ApClientPause s_ap_pause{cfg::kWifiApFallbackMs};
// Repeated outcomes logged once: no access point of the network found (until a connection), no better access point
// (until the weak period ends).
bool s_not_found_logged = false;
bool s_no_better_logged = false;

// Station disconnect event (Arduino event task): counts a failure; nothing else (project rules).
void on_sta_disconnected(arduino_event_id_t, arduino_event_info_t info)
{
  if (wifi_roam::counts_as_failure(info.wifi_sta_disconnected.reason))
  {
    s_fail_events.fetch_add(1);
  }
}

// True while the radio must not scan for us: the settings page scan, or a client on the configuration AP (a scan takes
// the one radio off the AP channel).  Used for roaming scans while connected; the reconnect uses
// reconnect_blocked(), whose AP client wait is bounded (R02-01).
bool radio_blocked()
{
  return s_ctx.scan_running || s_ctx.radio_scan_on || (s_ctx.ap_on && WiFi.softAPgetStationNum() > 0);
}

// True while a reconnect scan must wait: the settings page scan, a radio scan, or a configuration AP client within
// its bounded window (ap_pause_blocks(), R02-01).  Net task.
bool reconnect_blocked(uint32_t now)
{
  // A Wi-Fi setup trial scans despite its own client on the AP (section 26).
  const bool ap_client = s_ctx.ap_on && WiFi.softAPgetStationNum() > 0 && !trial_active();
  const bool paused = ap_pause_blocks(now, ap_client);
  return s_ctx.scan_running || s_ctx.radio_scan_on || paused;
}

// Starts a reconnect scan: a driver attempt still running is stopped first (a scan is refused while connecting,
// ESP_ERR_WIFI_STATE; the own leave is no failure).  The first scan of a series is logged.
void reconnect_scan_start(uint32_t now)
{
  WiFi.disconnect(false, false);
  if (s_reconnect_sm.failures() == 0)
  {
    LOGI(kTag, "scanning for '%s' to reconnect", s_ctx.cfg.wifi_ssid);
  }
  const net_text::ScanOwner owner = trial_active() ? net_text::ScanOwner::Trial : net_text::ScanOwner::Reconnect;
  if (radio_scan_start(owner, s_ctx.cfg.wifi_ssid, now))
  {
    s_own = OwnScan::Reconnect;
  }
  else
  {
    s_reconnect_sm.scan_failed(now);
  }
}

// Starts a roam scan of the network; the minimum interval runs from here even when the start fails.
void roam_scan_start(uint32_t now, int rssi)
{
  s_roamer.scan_started(now);
  WiFi.BSSID(s_roam_from);
  if (s_roamer.weak())
  {
    if (!s_no_better_logged)
    {
      LOGI(kTag, "weak signal %d dBm: scanning for a better access point", rssi);
    }
  }
  else
  {
    LOGI(kTag, "periodic scan for a better access point (%d dBm)", rssi);
  }
  if (radio_scan_start(net_text::ScanOwner::Roam, s_ctx.cfg.wifi_ssid, now))
  {
    s_own = OwnScan::Roam;
  }
}

// Reads the records of a finished own scan into `pick` (the current access point excluded while roaming); the
// current one's RSSI goes to `current_rssi` when heard.
void read_records(OwnScan kind, wifi_roam::BestPick &pick, int &current_rssi)
{
  const auto *ssid = reinterpret_cast<const uint8_t *>(s_ctx.cfg.wifi_ssid);
  pick.begin(ssid, strnlen(s_ctx.cfg.wifi_ssid, wifi_roam::kSsidMax), s_ctx.cfg.wifi_pass[0] != '\0',
             kind == OwnScan::Roam ? s_roam_from : nullptr);
  wifi_ap_record_t rec;
  while (radio_scan_next(rec))
  {
    const wifi_roam::Bss b = bss_of(rec);
    if (kind == OwnScan::Roam && wifi_roam::same_bssid(b.bssid, s_roam_from))
    {
      current_rssi = b.rssi;
    }
    pick.offer(b);
  }
  radio_scan_clear();
}

// A reconnect scan ended: joins the strongest access point found, or counts a failure (logged once per series).
void reconnect_result(uint32_t now, const wifi_roam::BestPick &pick)
{
  s_reconnect_sm.scan_result(now, pick.found());
  if (!pick.found())
  {
    trial_scan_missed(now);
    if (!s_not_found_logged)
    {
      LOGW(kTag, "no access point of '%s' found, next scan in %lu s", s_ctx.cfg.wifi_ssid,
           static_cast<unsigned long>(wifi_roam::backoff_ms(s_reconnect_sm.failures(), cfg::kWifiReconnectBackoffMs,
                                                            cfg::kWifiRetryPeriodMs) /
                                      1000));
      s_not_found_logged = true;
    }
    return;
  }
  LOGI(kTag, "%u access points of '%s', strongest %d dBm", static_cast<unsigned>(pick.matched()),
       s_ctx.cfg.wifi_ssid, static_cast<int>(pick.best().rssi));
  sta_begin(now, pick.best().bssid, pick.best().channel);
}

// A roam scan ended: moves when still connected, nothing marked busy, and the best other access point is stronger by
// the margin than the current one (its scan reading, else the live RSSI).  "No better" is logged once per weak period.
void roam_result(uint32_t now, bool connected, const wifi_roam::BestPick &pick, int current_rssi)
{
  if (!connected || mem_busy::active())
  {
    return;
  }
  if (!pick.found() || !wifi_roam::roam_worth(pick.best().rssi, current_rssi, cfg::kWifiRoamMarginDb))
  {
    if (!s_no_better_logged)
    {
      LOGI(kTag, "no better access point (current %d dBm, best other %d dBm)", current_rssi,
           pick.found() ? static_cast<int>(pick.best().rssi) : 0);
      s_no_better_logged = true;
    }
    return;
  }
  char from[net_text::kMacCap] = {};
  mac_text(s_roam_from, from, sizeof from);
  LOGI(kTag, "roaming from AP %s (%d dBm) to %d dBm", from, current_rssi, static_cast<int>(pick.best().rssi));
  s_roamer.reset();
  s_no_better_logged = false;
  sta_begin(now, pick.best().bssid, pick.best().channel);
}

// Follows a running own scan; at its end hands the choice to the reconnect or the roam decision.
void own_scan_step(uint32_t now, bool connected)
{
  const RadioScan st = radio_scan_poll(now);
  if (st == RadioScan::Running)
  {
    return;
  }
  const OwnScan kind = s_own;
  s_own = OwnScan::None;
  if (st == RadioScan::Failed)
  {
    if (kind == OwnScan::Reconnect)
    {
      s_reconnect_sm.scan_failed(now);
    }
    return;
  }
  wifi_roam::BestPick pick;
  int current_rssi = connected ? WiFi.RSSI() : 0;
  read_records(kind, pick, current_rssi);
  if (kind == OwnScan::Reconnect)
  {
    reconnect_result(now, pick);
  }
  else
  {
    roam_result(now, connected, pick, current_rssi);
  }
}

// Connected: the reconnect is idle; the roam timer runs on the live RSSI.
void connected_step(uint32_t now, bool blocked)
{
  // Run-time switch (net::set_roaming, since 0.62.0); the Roamer keeps cfg::kWifiRoamEnabled until it changes.
  const bool roam_on = wifi_roam::roaming_allowed(roaming_wanted(), cfg::kWifiReconnectByScan);
  if (roam_on != s_roamer.enabled())
  {
    s_roamer.set_enabled(roam_on);
    LOGI(kTag, "roaming %s", roam_on ? "on" : "off");
  }
  s_reconnect_sm.step(now, true, false, blocked);
  s_not_found_logged = false;
  const int rssi = WiFi.RSSI();
  if (s_roamer.want_scan(now, true, rssi, blocked || mem_busy::active()))
  {
    roam_scan_start(now, rssi);
  }
  else if (!s_roamer.weak())
  {
    s_no_better_logged = false;
  }
}

} // namespace

// The disconnect event of the failure count.
void roam_init()
{
  WiFi.onEvent(on_sta_disconnected, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
}

// See state.h; nothing without a started station and a configured network (sta_begin() would not connect).
void roam_step(uint32_t now, bool connected)
{
  if (!s_up.sta_started || s_ctx.cfg.wifi_ssid[0] == '\0')
  {
    return;
  }
  if (s_own != OwnScan::None)
  {
    own_scan_step(now, connected);
    return;
  }
  if (connected)
  {
    connected_step(now, radio_blocked());
    return;
  }
  s_roamer.reset();
  const bool failed = s_fail_events.load() != s_fail_events_at_attempt;
  if (s_reconnect_sm.step(now, false, failed, reconnect_blocked(now)) == wifi_roam::ReconnectAction::StartScan)
  {
    ap_pause_attempt_started(now);
    reconnect_scan_start(now);
  }
}

// See state.h: a link down for cfg::kWifiLinkLossRestartMs after it was up restarts the device; a client on the
// configuration AP postpones it.  Runs in both reconnect modes.
void link_loss_step(uint32_t now, bool connected)
{
  const bool ap_client = s_ctx.ap_on && WiFi.softAPgetStationNum() > 0;
  if (s_link_loss.step(now, connected, ap_client))
  {
    LOGW(kTag, "station link down for %lu s: restart", static_cast<unsigned long>(cfg::kWifiLinkLossRestartMs / 1000));
    supervisor::restart_later(supervisor::RestartReason::WifiLost, 0);
  }
}

// Failure events before this attempt do not count against it.
void roam_attempt(uint32_t now)
{
  s_fail_events_at_attempt = s_fail_events.load();
  s_reconnect_sm.begin_connect(now);
}

// New settings: an own scan is stopped and its result dropped.
void roam_restart()
{
  if (s_own != OwnScan::None)
  {
    radio_scan_abort();
    s_own = OwnScan::None;
  }
  s_reconnect_sm.restart();
  s_roamer.reset();
  s_not_found_logged = false;
  s_no_better_logged = false;
}

// True while a reconnect attempt waits for a configuration AP client, at most cfg::kWifiApFallbackMs in a row
// (R02-01).  Net task.
bool ap_pause_blocks(uint32_t now, bool ap_client)
{
  return s_ap_pause.blocks(now, ap_client);
}

// Starts the next AP client window at a reconnect attempt (R02-01).  Net task.
void ap_pause_attempt_started(uint32_t now)
{
  s_ap_pause.attempt_started(now);
}

} // namespace net::internal
