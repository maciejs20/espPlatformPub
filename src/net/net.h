#pragma once

// Network: the uplink (the one interface that carries the panel, like the single interface of the CLU: the Wi-Fi
// station today, Ethernet on boards with it), the configuration access point, time (SNTP).
//
// Link layer (src/net/link/): one driver per link; the decisions (which link is the uplink and the default route,
// when the AP runs, service mode at boot) come from lib/net/net_uplink with the settings net_uplink / ap_mode.  A
// change of either restarts the panel (RestartReason::NetUplink).
//
// All Wi-Fi work runs in the "net" task (core 0). Other tasks do NOT call the WiFi API - they read the state snapshot
// (status()) and post requests (request_reconnect(), shutdown(); the product's own requests in its headers, e.g.:
// net/volatile_bind.h, net/connect_requests.h).
//
// The net task also registers the panel at startupPortal (portal_status(); src/net/startup_portal/): it keeps the
// schedule and hands each HTTP exchange to the portal task, so it never waits for the portal host (Z-853, 0.5.26;
// docs/architektura.md, net task).
//
// Behaviour:
//  - with an SSID: connects as a station; without a connection for kWifiApFallbackMs (from the start, a settings
//    change or a lost network) it also starts the access point "<prefix>-XXXX" (configuration through the web
//    page at 192.168.4.1); the station keeps retrying in the background - paused while someone uses the AP, at most
//    kWifiApFallbackMs in a row, then one attempt (R02-01),
//  - without an SSID: access point only,
//  - the AP is a captive portal: DHCP gives the page address (option 114), DNS answers every name with the panel
//    address and the web server redirects foreign host names - a device opens the panel page by itself,
//  - once the station connects the AP goes off (when nobody uses it),
//  - a lost network does not restart the panel - the screen interface works offline.

#include <array>
#include <cstddef>
#include <cstdint>

#include "app/app_config.h"
#include "core/build_switch.h"
#include "core_clock.h"
#include "net/product_status.h"
#include "net_text.h"
#include "net_uplink.h"
#include "net_wifi_trial.h"
#include "portal_reg.h"
#include "settings_model.h"
#include "wifi_scan_list.h"

namespace net
{

// Network mode of the panel (rules and API names: net_uplink::NetMode, net_uplink::net_mode_name()).
using Mode = net_uplink::NetMode;

// API name of the network mode ("off", "connecting", "sta", "ap", "eth").
const char *mode_name(Mode m);

// A network link and its state (lib/net/net_uplink; API names link_name() / link_state_name()).
using Link = net_uplink::Link;
using LinkState = net_uplink::LinkState;

// State of one link in the snapshot.  `clients`: stations on the access point; `rssi`: Wi-Fi station only;
// `speed_mbps` / `full_duplex`: Ethernet only.
struct LinkStatus
{
  Link link = Link::None; // None = no such link on this board (entry unused)
  LinkState state = LinkState::Unused;
  bool has_ip = false;
  char ip[16] = {};
  char mask[16] = {};
  char gw[16] = {};
  char mac[18] = {};
  int8_t rssi = 0;
  uint16_t speed_mbps = 0;
  bool full_duplex = false;
  uint8_t clients = 0;
  net_uplink::LinkFault fault = net_uplink::LinkFault::None; // Ethernet: PhyNotFound when its driver did not start
  uint16_t link_downs = 0; // Ethernet: PHY link losses since boot (a flapping link)
  uint16_t leases = 0;     // Ethernet: addresses received (DHCP leases) since boot
  bool phy_unstable = false; // Ethernet: link losses with symbol errors, power cycle needed (Z-747; until reboot)
};

// Entries of Status::links: the Wi-Fi station, the access point, Ethernet.
constexpr uint8_t kLinkSta = 0;
constexpr uint8_t kLinkAp = 1;
constexpr uint8_t kLinkEth = 2;
constexpr uint8_t kLinkCount = 3;
// Number of PHY registers `ipconfig phyinfo` prints (IEEE 802.3 clause 22: 0-31).
constexpr uint8_t kPhyRegCount = 32;

// Last source that set the system clock (`/api/status` time.source, every board): none yet, the board RTC at start
// (feature `rtc`, A-110), an SNTP sync, the CLU SetDateTime method.  The enum and its API / Polish names live in
// lib/core/core_clock (core_clock::time_source_name(), time_source_label(), native tests).
using TimeSource = core_clock::TimeSource;

// Network state snapshot (copy, published by the net task about once a second).  ip / mask / gw / dns* are the
// uplink's (the AP address while only the AP runs); mode, ssid, rssi, mac follow from the links.
struct Status
{
  Mode mode = Mode::Off;
  Link uplink = Link::None; // None until the uplink is decided (net_uplink "auto" waits for Ethernet)
  bool uplink_up = false;   // the uplink has an address
  bool service_mode = false; // ap_mode "service" entered at boot (the CLU subsystem, plugins and MQTT are not started)
  bool service_decided = false; // the service decision is taken (the start of the CLU subsystem waits for it)
  bool ap_allowed = false;      // the board has Wi-Fi and ap_mode at boot is not `off` (request_config_ap() works)
  bool read = false;          // set in every published snapshot: false = status() could not take the lock
  LinkStatus links[kLinkCount];
  bool ap_active = false;
  // Configuration AP starts since boot (since 0.28.0): a change tells the web server a new AP run began (AP client
  // web lines, contract section 24).
  uint16_t ap_run = 0;
  char ssid[33] = {};     // client network or AP name
  char ip[16] = {};       // client or AP address
  char ap_ip[16] = {};    // AP address while it runs (configuration portal)
  char last_ip[16] = {};  // last client address from DHCP (also while reconnecting)
  // DHCP lease (when connected as a client): network parameters to complete the configuration
  char gw[16] = {};       // gateway of the lease
  char mask[16] = {};     // mask of the lease
  char dns1[16] = {};     // DNS1 of the lease
  char dns2[16] = {};     // DNS2 of the lease
  bool dhcp = false;      // the uplink address came from DHCP (false for a static address and while not connected)
  int8_t tx_power_qdbm = 0; // current transmit power limit [0.25 dBm]
  char mac[18] = {};
  int8_t rssi = 0;
  // Access point of the station association (since 0.37.0, contract section 29): BSSID `XX:XX:XX:XX:XX:XX` ('' when
  // not associated) and its channel (0).
  char bssid[18] = {};
  uint8_t channel = 0;
  uint8_t ap_clients = 0;
  bool time_synced = false;
  TimeSource time_source = TimeSource::None;
  uint32_t last_sync_epoch = 0; // Unix time of the last SNTP sync since boot, 0 = none yet (since espPlatform 0.12.0)
  uint32_t connected_for_s = 0;
  // Error of applying the address (the driver's set_addr / WiFi.config()); a code, so the dashboard shows its own
  // Polish text.
  enum class IpConfigError : uint8_t
  {
    None = 0,
    ConfigFailed, // the driver refused the address
    InvalidAddr,  // the address of the settings does not parse (should not happen after validation)
  };
  IpConfigError ip_config_error = IpConfigError::None;
  bool power_save = false; // Wi-Fi modem sleep applied by the net task (false while Wi-Fi is off)
  // Hostname the net task applies to the interfaces (DHCP name, mDNS, portal slug): the web server reads it here
  // instead of copying the whole settings onto its stack (portal_redirect frame, since 0.9.20).
  char hostname[sizeof(settings::Settings::hostname)] = {};
  ProductStatus product; // the product's own fields of the snapshot (net/product_status.h)
};

// Size of the configuration AP name with its terminator (802.11: at most 32 bytes).
inline constexpr size_t kApSsidCap = 33;

// The configuration AP name, "<cfg::kApSsidPrefix>XXXX" with the last two bytes of the station MAC (eFuse), into
// `out`: the name the AP starts with, also before the net task built it (since 0.24.0, for a product that derives the
// AP key, contract section 4.1).  false when the MAC read failed; `out` then ends in "0000", as the AP does.  Any task.
bool ap_ssid(char (&out)[kApSsidCap]);

// Size of the product's AP name suffix with its terminator (net_text::kApSuffixCap, since 0.27.0).
inline constexpr size_t kApSsidSuffixCap = net_text::kApSuffixCap;

// Product hook (optional, contract section 4.5, since 0.27.0): the suffix of the AP name after cfg::kApSsidPrefix.
// true = use `out` (1-4 letters or digits; anything else is refused and the MAC suffix used); false = the MAC suffix.
// The weak default (ap_ssid_suffix.cpp) returns false.  Any task; fast, never waits on a lock.
bool ap_ssid_suffix(char (&out)[kApSsidSuffixCap]);

// --- Wi-Fi setup wizard trial (src/net/wifi_trial.cpp, lib/net/net_wifi_trial; since 0.31.0, contract section 26) ---

// Answer of wifi_trial_start().
enum class TrialStart : uint8_t
{
  Started,
  Busy,       // a trial runs already (or the lock was busy)
  NotOffered, // the board has no Wi-Fi station uplink, or the uplink is up and no trial runs
};

// Snapshot of the trial (API names wifi_trial::state_name / reason_name).
struct WifiTrialStatus
{
  bool read = false; // false = the lock was busy, the rest is empty
  wifi_trial::State state = wifi_trial::State::Idle;
  wifi_trial::Reason reason = wifi_trial::Reason::None;
  char ssid[33] = {};       // the network of the trial
  char ip[16] = {};         // the address the trial got (Saving, Restarting)
  uint32_t restart_in_s = 0; // Restarting: seconds until the restart
  // Since 0.32.0: the stage the page shows, its time left, the access point (the mapped target, else the one the
  // station associated with; "" unknown), its channel (0 unknown) and the time until the restart.
  wifi_trial::Stage stage = wifi_trial::Stage::None;
  uint32_t remaining_ms = 0;
  char bssid[18] = {};
  uint8_t channel = 0;
  uint32_t restart_in_ms = 0;
};

// Starts a trial of the station credentials `ssid` / `pass` (checked by the caller with wifi_trial::check_ssid /
// check_password): the net task connects with them and DHCP, keeps the AP on, and on success hands them to the
// product (Saving, wifi_trial_credentials) before a restart.  Any task; waits for the lock at most 50 ms.
TrialStart wifi_trial_start(const char *ssid, const char *pass);
// Copy of the trial snapshot.  Any task.
WifiTrialStatus wifi_trial();
// The page read the result while Restarting: the restart follows wifi_trial::kSeenRestartMs later.  Any task.
void wifi_trial_seen();
// The credentials of a trial in Saving into `ssid` / `pass` (the caller zeroes its copy after use); false in any other
// state or when the lock is busy.  Any task.
bool wifi_trial_credentials(char (&ssid)[33], char (&pass)[65]);
// The product stored the credentials (`ok`) or failed to; the net task restarts or ends the trial.  Any task.
void wifi_trial_stored(bool ok);

// From setup(): starts the TCP/IP stack synchronously, then the "net" task.  True = the stack is ready - only then may
// sockets be created (web::start()).
bool start();
// Copy of the latest snapshot; an empty Status (read = false) when the lock is busy.  Any task.
Status status();
// Asks the net task to read the Ethernet PHY registers 0-31 now and copies them into `out` (Z-1024); blocks the caller
// up to about two net task periods plus 100 ms.  false on a board without clause-22 PHY registers or whose product
// has no reader (kPhyPeriodicRead false), before the driver started, after a failed read, when the net task did not
// answer in time or when the lock is busy.  Any task but the net task.
bool phy_registers(uint16_t (&out)[kPhyRegCount]);
// Copies the W5500 PHYCFGR value the net task read last (at every link change and on request) into `out` and asks the
// net task to read it again at its next snapshot (about 1 s); false on other boards, before the first read, after a
// failed read or when the lock is busy.  Any task.
bool phy_cfg(uint8_t &out);

// Applies the network settings again (called automatically after a settings change; public for the UI and tests).
// Any task.
void request_reconnect();

// Asks the net task to start the configuration AP at once while the uplink is down (service screen button, operator
// decision 2026-10-15); the AP goes off by the usual grace rule after the uplink came back.  Ignored with ap_mode
// `off`.  Any task.
void request_config_ap();

// Before deep sleep: disconnects and turns the radio off.  Blocks up to kNetShutdownWaitMs.
void shutdown();

// Wi-Fi power save request of the power manager: true while the screen is off.  Any task (stores an
// atomic, never blocks).  Invariant: the net task puts modem sleep on the radio only while the request is
// true and the configuration AP is off; with the AP or without the request the radio stays awake.  It
// applies a change within one net task period and again after the interface restarts; the mode in
// effect is Status::power_save.
void set_power_save(bool on);

// Roaming of the Wi-Fi station at run time (contract section 17, since 0.62.0): starts at cfg::kWifiRoamEnabled.
// Returns false and changes nothing for `on` without cfg::kWifiReconnectByScan (the compile-time requirement of
// roaming); true otherwise.  Any task (stores an atomic, never blocks); the net task follows it within one period: off
// stops roam scans and ends a weak period, a running scan still ends.  A board without Wi-Fi stores it, nothing reads
// it.
bool set_roaming(bool on);

// 802.11r fast transition of the station (contract section 17, since 0.62.0): default off.  On: the next connect
// (reconnect, move, new settings) sets ft_enabled in the station configuration while roaming is on, the network has a
// password and the SDK package has CONFIG_ESP_WIFI_11R_SUPPORT (esp32-3.3.8-h-panel.8).  A connection in progress
// keeps its mode until the next connect.  Any task (stores an atomic, never blocks).
void set_fast_transition(bool on);

// Wi-Fi transmit power limit requested by the product in 0.25 dBm units (contract section 28, since 0.37.0):
// 0 = no limit (default), else 8..84 (esp_wifi_set_max_tx_power range); other values are ignored.  Any task (stores
// an atomic, never blocks).  Invariant: while the request was always 0 the net task never calls the driver (the radio
// keeps its own power); before its first call it reads the radio's power once as the baseline.  The limit is in effect
// only while the configuration AP is off; with the AP, or after a return to 0, the baseline is applied.  A change
// applies within one net task period and again after the interface restarts; the power in effect is
// Status::tx_power_qdbm.
void set_tx_power(int8_t qdbm);

// --- network scan (network choice in the Wi-Fi form) ---
struct ScanResult
{
  bool scanning = false;          // requested or running
  bool failed = false;            // last attempt failed (list of the previous good one)
  uint32_t age_ms = UINT32_MAX;   // since the last good scan; UINT32_MAX = none yet
  size_t count = 0;               // one entry per SSID, by signal descending
  std::array<wifiscan::Network, cfg::kWifiScanMaxNetworks> networks{}; // empty on a board without Wi-Fi
};

// Asks for a network scan - the net task runs it asynchronously.  Ignored while a scan runs or when the previous one
// ended less than kWifiScanMinIntervalMs ago.  Any task.
void request_scan();
// Copy of the latest scan result with its age; empty when the lock is busy.  Any task.
ScanResult scan_result();
// One access point of ap_list() (0.37.1): a plain row of this header, so net.h needs no Wi-Fi-only library and builds
// on a board without Wi-Fi; filled from the AP map's own row by the Wi-Fi driver.
struct ApRow
{
  char ssid[33];       // SSID, NUL-terminated (32 bytes at most, 802.11)
  uint8_t bssid[6];    // MAC of the access point
  uint8_t channel;     // primary channel
  int8_t rssi;         // dBm at the last scan
  bool secure;         // any authentication mode but open
};
// Per access point list of the AP map (since 0.37.0, contract section 29): the rows published by the net task at the
// end of the last full scan (strongest first, hidden left out) into `out[0..cap)`; `age_ms` = since that scan,
// UINT32_MAX when there is none.  Returns the rows copied, SIZE_MAX when the lock is not taken within 50 ms; always 0
// with cfg::kApMapSize 0.  Any task.
size_t ap_list(ApRow *out, size_t cap, uint32_t &age_ms);

// --- startupPortal self-registration (src/net/startup_portal/, lib/net/net_portal_reg) ---

// Compile-time switch of the registration (core/build_switch.h): callers of the functions below keep their calls
// under `if constexpr (kStartupPortal)`; portal_status() is defined only when the switch is on.
using build_switch::kStartupPortal;

// State of the registration (API names portal_reg::state_name()).
using PortalState = portal_reg::State;

// Transport results in PortalStatus::http_status (no HTTP answer); every value below 1.
constexpr int16_t kPortalNoSocket = -1;   // no free socket of the borrowed reserve
constexpr int16_t kPortalNoMemory = -2;   // no work buffer or client
constexpr int16_t kPortalNoHost = -3;     // the registry host name did not resolve
constexpr int16_t kPortalConnect = -4;    // connect or request send failed
constexpr int16_t kPortalTimeout = -5;    // the deadline of the exchange passed
constexpr int16_t kPortalBadAnswer = -6;  // the answer could not be read
constexpr int16_t kPortalNoBody = -7;     // the request body did not fit its buffer

// Registration snapshot, published by the net task after every change; settings fields mirror the net task copy.
struct PortalStatus
{
  bool read = false;      // set in every published snapshot: false = portal_status() could not take the lock
  bool enabled = false;   // portal_enabled
  bool token_set = false; // a Bearer token is stored (the token itself is never published)
  PortalState state = PortalState::Disabled;
  int16_t http_status = 0;                        // last registration answer, a kPortal* value, 0 = none yet
  char url[portal_reg::kUrlMax + 1] = {};         // portal_url (empty = discovery: fixed name, then mDNS)
  char registry[portal_reg::kUrlMax + 1] = {};    // registry in use ("http://host:port"), empty while unknown
  char vhost[portal_reg::kVhostMax + 1] = {};     // name the portal gave the tile (`hostname` of its answer)
};

// Copy of the registration snapshot; an empty PortalStatus (read = false) when the lock is busy.  Any task; only
// with kStartupPortal.
PortalStatus portal_status();

// Local time as text ("HH:MM", "YYYY-MM-DD HH:MM:SS"); false = the clock is not synchronised.  Any task.
bool local_time(char *buf, size_t len, const char *fmt);

// Records that SetDateTime set the system clock (time.source "set").  Any task (one atomic store).
void note_time_set();

// "Sync now" (POST /api/time/sync, since espPlatform 0.12.0): asks the net task to restart SNTP once, so it sends a
// new request at once (or to start it with the settings when it never ran).  The result shows in
// Status::last_sync_epoch when the server answers.  Any task (one atomic store, never blocks).
void request_time_sync();

} // namespace net
