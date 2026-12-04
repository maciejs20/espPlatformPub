#pragma once

// State of the "net" task and the actions only that task may call (net module only).
// The rest of the firmware uses net.h (snapshot and requests).

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <esp_wifi_types.h>

#include <atomic>
#include <ctime>
#include <type_traits>

#include "app/app_config.h"
#include "core/build_switch.h"
#include "core/config_store.h"
#include "core_clock.h"
#include "net_bind.h"
#include "net_text.h"
#include "net_uplink.h"
#include "net/net.h"
#include "net/product_state.h"
#include "settings_contract.h"

// The settings contract of the shared net code (Z-927, docs/architektura.md "Settings contract").
static_assert(settings_contract::PlatformSettings<settings::Settings>, "the product's settings miss a contract field");
// The registration fields only in a build with the startupPortal registration (G6: an absent feature's fields are
// neither read nor required).
static_assert(!build_switch::kStartupPortal || settings_contract::PortalSettings<settings::Settings>,
              "the product's settings miss a startupPortal field");
static_assert(std::is_same_v<decltype(&settings::parse_ipv4), bool (*)(const char *, uint32_t &)>,
              "the product's settings miss parse_ipv4");

namespace net::internal
{

constexpr const char *kTag = "net";
constexpr uint32_t kSnapshotPeriodMs = 1000;
// Longest wait of net::phy_registers() for the net task (Z-1024): the request wakes the task, which may still finish
// one pass (net::step) or one of its waits of cfg::kNetTaskPeriodMs; the 32 reads take a few ms, a busy register
// 2 ms more.  Two periods plus 100 ms cover that; the callers (port 24 shell, self-test, hardware test) stay far below
// the watchdog limit.
constexpr uint32_t kPhyRequestWaitMs = 2 * cfg::kNetTaskPeriodMs + 100;
static_assert(kPhyRequestWaitMs < cfg::kWdtTimeoutMs / 4, "the PHY request wait stays far below the watchdog limit");
// 2023-11-14: an earlier time means not synchronised (the panel clock bound, Z-784)
constexpr time_t kMinValidEpoch = static_cast<time_t>(core_clock::kMinValidEpoch);
constexpr uint16_t kDnsPort = 53;

// Lock of s_status and s_scan (snapshots read by other tasks); always taken with a timeout.
extern SemaphoreHandle_t s_mutex;
extern StaticSemaphore_t s_mutex_buf;
extern Status s_status;

// Requests from other tasks and callbacks to the net task (flags, consumed with exchange()).
extern std::atomic<bool> s_reconnect;
extern std::atomic<bool> s_ip_change; // mode/address change without dropping Wi-Fi
extern std::atomic<bool> s_time_config;
// The registration settings may have changed (portal fields, host name): the net task refreshes its copy and restarts
// the startupPortal schedule.
extern std::atomic<bool> s_portal_config;
// The admin password was saved: the net task refreshes its copy and re-keys a running configuration AP (A2-01).
extern std::atomic<bool> s_auth_changed;
// A network or address group was saved: step_requests checks the uplink / AP restart on its fresh copy (CR-5).
extern std::atomic<bool> s_network_saved;
extern std::atomic<bool> s_time_synced;
// Last clock source (TimeSource as uint8_t): the RTC at start (net::start), SNTP (callback), SetDateTime (any task).
extern std::atomic<uint8_t> s_time_source;
// An SNTP sync waits to be written to the board RTC (set by the callback, consumed by the net task; feature `rtc`).
extern std::atomic<bool> s_rtc_store;
// "Sync now" request (request_time_sync(), any task) and the Unix time of the last SNTP sync (SNTP callback); net task
// reads both.
extern std::atomic<bool> s_time_sync_req;
extern std::atomic<uint32_t> s_last_sync_epoch;
// Station connect events (ARDUINO_EVENT_WIFI_STA_CONNECTED), counted by the Wi-Fi event callback (Arduino event task,
// fetch_add in SRAM); the net task compares it with Ctx::sta_begin_events (Z-591).
extern std::atomic<uint32_t> s_sta_connect_events;
extern std::atomic<bool> s_shutdown_req;
extern std::atomic<bool> s_scan_req;
// Manual configuration AP request (request_config_ap()); cleared by the net task when net_uplink::ap_request_done().
extern std::atomic<bool> s_ap_req;
// Scan result published under s_mutex; the time of the last successful scan.
extern ScanResult s_scan;
extern bool s_scan_have_result;
extern uint32_t s_scan_done_ms;
// AP map rows published under s_mutex by the net task at the end of a full scan (net::ap_list(), contract section 29):
// PSRAM array of cfg::kApMapSize rows (nullptr until the map storage exists), rows in it, finish time, any yet.
extern ApRow *s_ap_rows;
extern size_t s_ap_rows_n;
extern uint32_t s_ap_rows_ms;
extern bool s_ap_rows_have;
// Given by the net task when the radio is off (shutdown() waits for it with a timeout).
extern SemaphoreHandle_t s_shutdown_done;
extern StaticSemaphore_t s_shutdown_done_buf;
// Handle of the net task; nullptr when it was not created.
extern TaskHandle_t s_task;
// Wakes the net task with a task notification (xTaskNotifyGive) after a product posted work for it; the product's
// net_task_wait() receives it with ulTaskNotifyTake(). Any task, not an ISR. Returns false while the net task does not
// exist (the posted work then runs on the first pass after start()). Contract section 7, since 0.9.29.
bool wake_net_task();
// net_uplink and ap_mode at boot: written once by start() before the settings listener is registered, read-only
// afterwards (the listener compares a change with them; the net task decides with them).
extern net_uplink::Uplink s_boot_uplink;
extern net_uplink::ApMode s_boot_ap;
// Service mode entered at boot: written by the net task once, read by the settings listener (a network save then
// restarts the panel).
extern std::atomic<bool> s_service_mode;
// PHY registers 0-31 of the Ethernet PHY, read by the net task on request of net::phy_registers() (Z-1024);
// s_phy_ok false while they could not be read (Wi-Fi board, board without a reader, driver not started).  Both
// under s_mutex.
extern uint16_t s_phy_regs[kPhyRegCount];
extern bool s_phy_ok;
// The on-demand read (Z-1024): net::phy_registers() takes the next number in s_phy_req_asked (any task), the net task
// stores the number it answered in s_phy_req_done after publishing the registers (net task only).  SRAM statics.
extern std::atomic<uint32_t> s_phy_req_asked;
extern std::atomic<uint32_t> s_phy_req_done;
// W5500 boards (Z-858): PHYCFGR read by the net task at every link change and on s_phycfg_req (set by
// net::phy_cfg() from any task, cleared by the net task); value and s_phycfg_ok under s_mutex.
extern std::atomic<bool> s_phycfg_req;
extern uint8_t s_phycfg;
extern bool s_phycfg_ok;

// Private state of the net task (only the net task changes it).
struct Ctx
{
  settings::Settings cfg;
  uint32_t last_attempt_ms = 0;
  uint32_t sta_begin_events = 0; // s_sta_connect_events right before the last WiFi.begin() (Z-591)
  uint32_t connected_since_ms = 0;
  bool was_connected = false;
  bool ap_on = false;
  bool ap_starting = false;     // the channel survey of an AP start runs (since 0.29.0); net task only
  uint16_t ap_run = 0;          // AP starts since boot, copied into Status::ap_run
  bool dns_on = false;
  bool time_started = false;    // SNTP started (once; again only after a settings change)
  bool time_sync_logged = false;
  char last_sta_ip[16] = {};    // last address from DHCP, shown also while reconnecting
  bool scan_running = false;
  bool scan_ended = false;  // a scan has happened (good or not)
  uint32_t scan_end_ms = 0; // end of the last scan (rate limit)
  // A radio scan runs (the settings page scan or a reconnect / roam scan of wifi_roam.cpp, one at a time) and
  // its start.
  bool radio_scan_on = false;
  uint32_t radio_scan_ms = 0;
  bool off = false;
  char ap_ssid[kApSsidCap] = {};
  // Error of applying the address (the public enum of net.h, copied into the status as it is).
  Status::IpConfigError ip_config_error = Status::IpConfigError::None;
  bool pending_ip_config = false; // address changed while not connected, applied after connecting
  // The product's own fields of the net task state, last (net/product_state.h).
  ProductCtx product;
};

// State of the uplink layer (net task only): millis() at the net task start (the time base of the decisions),
// whether the settings came from NVS at boot, whether the station driver was started, whether the Ethernet uplink was
// up, the last decisions and the netif made the default route.
struct UplinkCtx
{
  uint32_t start_ms = 0;
  bool loaded_from_nvs = false;
  bool sta_started = false;
  bool eth_was_up = false; // the Ethernet uplink had an address on the last pass (connect / loss logged once)
  net_uplink::Actions actions;
  Link default_netif = Link::None;
};

// The only instance of the net task state.
extern Ctx s_ctx;
// Uplink decisions (lib/net/net_uplink) and their state; net task only.
extern net_uplink::Planner s_planner;
extern UplinkCtx s_up;

// SNTP callback: only sets s_time_synced (system context).
void on_time_sync(struct timeval *tv);
// Settings listener: only sets the request flags (CR-5: no settings argument; the net task reads its own copy).
void on_config_changed(uint32_t changed);

// Builds the configuration AP name "<prefix>-XXXX" from the MAC into s_ctx.ap_ssid (net task).
void build_ap_ssid();
// Adds the portal address to the AP DHCP offers (option 114); false when the DHCP server refuses it.
bool enable_dhcp_captive_portal();
// Starts / stops the captive portal DNS of the AP (net task).
void portal_start();
void portal_stop();
// Starts / stops the configuration AP with its portal; no-op when already in that state (net task).
void ap_start();
void ap_stop();
// Follows the channel survey of an AP start (s_ctx.ap_starting, since 0.29.0): brings the AP up on the chosen channel
// when the scan ends, on cfg::kApChannel when it fails or times out.  Every net task pass (Wi-Fi boards).
void ap_channel_step(uint32_t now);
// AP client log (wifi_ap_log.cpp, net task): starts a new AP run (from ap_start()), logs queued client events and
// ended repeat windows (every net step), ends the AP run with its pending summaries (from ap_stop()).
void ap_log_start();
void ap_log_step(uint32_t now);
void ap_log_stop(uint32_t now);
// AP statistics (wifi_ap_stats.cpp, net task, since 0.32.0): one line every cfg::kApStatsPeriodMs while at least one
// client is on the AP (and the driver dump with cfg::kApStatsDump); cfg::kApStatsPeriodMs 0 = off.
void ap_stats_step(uint32_t now);
// Wi-Fi stack diagnostics (wifi_stack_diag.cpp, net task, since 0.32.0; never SSID or password text): what the stack
// holds at the start (once, end of the station init: nvs.net80211 entries, STA and AP config, protocol, bandwidth,
// power save, country; -1 / "?" for a failed read) and the radio of the AP at every AP start.
void wifi_stack_log_start();
void wifi_ap_radio_log();

// Applies the time zone and SNTP servers from the settings (net task).
void time_apply();
// Logs the first clock synchronisation once (net task).
void log_time_sync();
// Serves a "sync now" request (s_time_sync_req): restarts SNTP, or starts it when it never ran (net task).
void time_sync_step();
// Writes the system time to the board RTC after an SNTP sync (net task, outside the SNTP callback; feature `rtc`).
void rtc_store_step();
// Starts a station connection to the configured network (net task); with `bssid` (6 bytes, nullable) and `channel`
// (0 = any) only to that access point.
void sta_begin(uint32_t now, const uint8_t *bssid = nullptr, uint8_t channel = 0);
// Applies the address of the uplink interface (station or Ethernet): the shell binding while one is in effect, else the
// effective address of the settings (one call of the driver's set_addr).  Called from apply_settings(), the
// kChangedIpOnly branch, sta_begin() and the Ethernet start.
void apply_ip_config(uint32_t now);
// True when the uplink interface has an address now (station connected, or Ethernet with an IPv4 address).
bool uplink_has_ip();
// True when the interface of link `l` (station or Ethernet) takes its address from DHCP now (its DHCP client runs);
// false for a static address, a link without a driver or netif.  Net task (snapshot).
bool link_dhcp(Link l);

// Applies new network settings: reconnects the station or starts the AP (net task).
void apply_settings(uint32_t now);
// The uplink gets the full fallback time again from `now` (millis(); settings change).  Net task.
void uplink_restart_offline(uint32_t now);
// Copies the settings into s_ctx.cfg; with the factory AP of the crash-loop escalation (supervisor::net_mode()
// FactoryAp) the network fields come from the firmware defaults instead of the stored ones.  Net task (and start()
// before the task exists).
void load_settings();
// True when the AP mode at boot lets the configuration AP run without a configured network ("fallback").
bool ap_allowed();

// Network scan (net task): publish the result under s_mutex, finish, start and poll a scan.
void scan_publish(bool scanning, bool failed, const wifiscan::Network *list, size_t count, uint32_t now);
// Publishes a scan publication a busy lock refused (NS-3); no-op when none waits.  Every net task pass.
void scan_publish_retry();
void scan_end(uint32_t now);
void scan_start(uint32_t now);
void scan_poll(uint32_t now);

// Turns Wi-Fi off before deep sleep (net task; wifi_sta.cpp, boards with the feature `wifi` only).
void do_shutdown();

// Radio scan of the station (link/wifi_scan.cpp, feature `wifi`, net task only), shared by the settings page scan and
// the reconnect / roam scans: an asynchronous active scan of every channel with the cfg::kWifiScan* times.
enum class RadioScan : uint8_t
{
  Running,
  Done,   // the records are ready: radio_scan_next() until false
  Failed, // the driver reported a failure or the scan did not end within wifi_roam::kScanDeadlineMs
};
// Starts a scan of `owner` at `now`, limited to the network `ssid` (nullptr: every network); false when the driver
// refuses it (logged); `show_hidden` also reports networks without a broadcast SSID.  Adds the station interface to
// the mode and logs the start (since 0.32.0).  Requires !s_ctx.radio_scan_on.
bool radio_scan_start(net_text::ScanOwner owner, const char *ssid, uint32_t now, bool show_hidden = false);
// Stops a station connection attempt in progress, which would refuse a scan (settings page scan, AP channel survey).
void radio_scan_free_station(uint32_t now);
// State of the running scan; Done and Failed end it (s_ctx.radio_scan_on false), Failed also frees its records.
RadioScan radio_scan_poll(uint32_t now);
// Takes the next record of a finished scan out of the driver; false when none is left.
bool radio_scan_next(wifi_ap_record_t &rec);
// Frees the records left in the driver after reading a scan and ends it as "ok".
void radio_scan_clear();
// Stops a running scan and frees its records, ends it as "aborted"; no-op without one (shutdown, new settings).
void radio_scan_abort();
// Ends the scan of the current owner (since 0.32.0): one log line with the records read, the duration and `how` (ok,
// failed, aborted), then wifi_mode_set(wifi_mode_wanted()).  Idempotent: no-op once ended.
void radio_scan_end(const char *how);

// AP map (link/wifi_ap_map.cpp, feature `wifi`, net task only; since 0.32.0, contract section 27): a full scan (the AP
// channel survey, the settings page scan) starts a fill, adds every record and ends it at `now`; answers = the network
// list comes from the map, never a radio scan (cfg::kApMapSize > 0 and the configuration AP on or starting); valid,
// age (UINT32_MAX without a map), per-SSID list and entry count of the map; the strongest mapped access point of `ssid`
// whose security fits `have_password` (false without a map or a match).  cfg::kApMapSize 0: every call a no-op / false.
void ap_map_begin();
void ap_map_add(const wifi_ap_record_t &rec);
void ap_map_end(uint32_t now);
bool ap_map_answers();
bool ap_map_valid();
uint32_t ap_map_age_ms(uint32_t now);
size_t ap_map_networks(wifiscan::Network *out, size_t cap);
uint8_t ap_map_count();
bool ap_map_pick(const char *ssid, bool have_password, uint8_t (&bssid)[6], uint8_t &channel, int8_t &rssi,
                 uint16_t &aps);

// Reconnect by scan and roaming (link/wifi_roam.cpp, feature `wifi`, net task only; since 0.9.8).  Called only when
// cfg::kWifiReconnectByScan is true.
// Registers the disconnect event that ends a failed connect attempt (once, from the station driver's init).
void roam_init();
// One pass: follows a running own scan, starts a reconnect scan after a lost or failed connection, starts a roam scan
// after a weak period, moves to a better access point.  Replaces step_retry().  `connected` as step() counts it.
void roam_step(uint32_t now, bool connected);
// Restart after a long station link loss (since 0.18.0, cfg::kWifiLinkLossRestartMs, 0 off): only after the link was
// up once; a configuration AP client postpones it.  Net task, both reconnect modes.
void link_loss_step(uint32_t now, bool connected);
// A connect attempt starts now (sta_begin(), before WiFi.begin()): the attempt timeout and failure events count from
// here.
void roam_attempt(uint32_t now);
// The AP client keeps the radio as long as the AP fallback waits, then one reconnect attempt runs (R02-01): step_retry()
// and roam_step() ask it instead of waiting without limit.  State in link/wifi_roam.cpp (feature `wifi`, so the
// library net_wifi_roam is linked only on Wi-Fi boards).  Net task only.
// True while a reconnect attempt must wait for the AP client (`ap_client`: someone is on the configuration AP).
bool ap_pause_blocks(uint32_t now, bool ap_client);
// A reconnect attempt starts now: the next AP client window counts from here.
void ap_pause_attempt_started(uint32_t now);
// New network settings: no pending reconnect, no weak period, an own scan stopped.
void roam_restart();
// Run-time switches of net::set_roaming() and net::set_fast_transition() (roam_switch.cpp, every board; since 0.62.0).
// Any task.
bool roaming_wanted();
bool fast_transition_wanted();
// Wi-Fi setup trial (wifi_trial.cpp, since 0.31.0, contract section 26), net task only: registers its disconnect event
// (from the station driver's init); true while the trial owns the station (its credentials and DHCP, the AP held, the
// reconnect not paused by AP clients); lays its credentials and DHCP over the settings copy (load_settings); a
// reconnect scan missed its network; one pass (Wi-Fi boards).
void trial_init();
bool trial_active();
void trial_overlay(settings::Settings &cfg);
void trial_scan_missed(uint32_t now);
void trial_step(uint32_t now, bool connected);
// The target of the trial's connect from the AP map (since 0.32.0): the strongest mapped access point of its SSID, in
// `bssid` and `channel`; only while Connecting and once per trial (the next connect is by name); logged either way.
bool trial_map_target(uint8_t (&bssid)[6], uint8_t &channel);
// One pass of the net task loop and the snapshot publication (net task).
void step(uint32_t now);
void update_snapshot(uint32_t now);
// Body of the net task.
void task(void *arg);
// The one Wi-Fi mode function (link/wifi_mode.cpp, feature `wifi`, net task only; since 0.32.0): sets `mode` with
// one log line naming `reason` (no change = true, nothing logged; a refused change is logged as an error, false), and
// the mode the drivers want now (AP on: AP+STA beside a started station with a network, else AP; AP off: STA while the
// station is started, else kWifiModeUnused).
bool wifi_mode_set(wifi_mode_t mode, const char *reason);
wifi_mode_t wifi_mode_wanted();
// Wi-Fi power save (power_save.cpp, net task only): the start state (no power save) stored before the
// first WiFi.mode(); one pass that applies the wanted mode on change or after an interface restart;
// whether modem sleep is in effect.  power_save_step() returns true when the interface restarted in this pass.
void power_save_start();
bool power_save_step();
bool power_save_applied();
// Wi-Fi transmit power limit (tx_power.cpp, net task only, contract section 28): one pass after power_save_step()
// with its restart flag; applies the requested limit on change or after an interface restart.
void tx_power_step(bool interface_restarted);

} // namespace net::internal
