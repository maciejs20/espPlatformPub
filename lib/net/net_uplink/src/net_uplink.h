#pragma once

// Network uplink decisions of the net task (pure logic, tested in test/native/net/test_net_uplink).
//
// The uplink is the one interface that carries the panel like the single interface of the CLU: Ethernet or the Wi-Fi
// station.  Input: the settings `net_uplink` / `ap_mode`, the links the board has, the link states, the time since the
// net task started and whether the settings came from NVS.  Output: which links run, which one is the uplink (the
// default route), whether the access point runs and whether the panel is in service mode.
//
// Rules:
//  - `auto` is decided once at boot: Ethernet when the PHY reports a link within Timing::auto_eth_wait_ms, else Wi-Fi;
//    no failover at run time.  `eth` / `wifi` are fixed (a board without that link uses the other one).
//  - `fallback`: the AP after Timing::ap_fallback_ms without the uplink (from the start, a settings change or a lost
//    link), and at once while the Wi-Fi uplink has no network configured; it goes off Timing::ap_grace_ms after the
//    uplink came up, also while a client is associated (an open AP must not be held on by any device).  While the product has no admin password (Input::admin_set false,
//    op. 2026-11-02) the AP runs at once and stays on, also with the uplink up; the grace time then starts when both
//    the admin password is set and the uplink is up.
//  - `service` (Ethernet boards): service mode only at boot, when the settings are factory ones (not from NVS) and
//    Ethernet has no IPv4 address Timing::service_eth_wait_ms after the net task started; decided once, never
//    entered later.  Service mode: AP on, Ethernet stays on, the CLU subsystem, plugins and MQTT are not started.
//  - `off`: no AP.
//  - Manual request (Input::ap_requested, service screen button, operator decision 2026-10-15): with `fallback` or
//    `service` the AP runs at once while the uplink is down; the grace rule above turns it off after the uplink came
//    up; then the request is done (ap_request_done()).  Ignored with `off`.
//  - A board without the Wi-Fi feature (Input::board_ap false, operator 2026-10-16) never runs the
//    AP: service mode is still decided as above (CLU, plugins and MQTT wait for an Ethernet address and a save),
//    only without the AP; the manual request and the crash escalation's AP-only mode do nothing there.
//  - The start of CLU, plugins and MQTT waits for the service decision (panel_start.h); saving the network
//    settings in service mode restarts the panel (restart_on_save()).  The plugins (with MQTT) start first and
//    the CLU subsystem after them (Z-515): their fixed state is taken before the Lua heap takes what
//    internal RAM is left.
//
// Planner holds the decisions taken so far; one instance, used only by the net task.

#include <cstddef>
#include <cstdint>

namespace net_uplink
{

// Setting `net_uplink`.
enum class Uplink : uint8_t
{
  Auto,
  Eth,
  Wifi,
};

// Setting `ap_mode`.
enum class ApMode : uint8_t
{
  Fallback,
  Service,
  Off,
};

// One network link of the panel (API names: link_name()).
enum class Link : uint8_t
{
  None,
  WifiSta,
  WifiAp,
  Eth,
};

// State of one link (API names: link_state_name()).  NoIp: the link is up (PHY link, station associated) without an
// IPv4 address.
enum class LinkState : uint8_t
{
  Unused,
  Down,
  Connecting,
  NoIp,
  Up,
};

// Fault of a link shown on the dashboard (API names: link_fault_name()).  PhyNotFound: the Ethernet driver did not
// start (no answer from the PHY on MDIO, or the EMAC refused the pins).
enum class LinkFault : uint8_t
{
  None,
  PhyNotFound,
};

// Text of the setting (`auto|eth|wifi`) to its value; false for another text.
bool parse_uplink(const char *text, Uplink &out);
// Text of the setting (`fallback|service|off`) to its value; false for another text.
bool parse_ap_mode(const char *text, ApMode &out);
// API name of a link: "none", "wifi_sta", "wifi_ap", "eth".
const char *link_name(Link link);
// API name of a link state: "unused", "down", "connecting", "no_ip", "up".
const char *link_state_name(LinkState state);
// API name of a link fault: "none", "phy_not_found".
const char *link_fault_name(LinkFault fault);

// State of the Ethernet link from the driver: Unused before the driver started, Down without a PHY link (no cable),
// NoIp with a link and no IPv4 address (DHCP not answering), Up with an address.
LinkState eth_link_state(bool started, bool link_up, bool has_ip);

// Network mode of the status (/api/status net.mode, 0.5.9 adds Eth): Off with the network off; with the Ethernet
// uplink (an Ethernet board, decided by the uplink the board spec offers) Eth while it has an address, else Ap while
// the AP runs, else Connecting; with the Wi-Fi uplink Sta while the station is up, else Ap while the AP runs, else
// Connecting.  So a board without Wi-Fi never reports a Wi-Fi state.
enum class NetMode : uint8_t
{
  Off = 0,
  Connecting,
  Sta,
  Ap, // AP only, or AP + client attempts
  Eth,
};

// Inputs of net_mode(): the network off, the uplink is Ethernet, the Ethernet link has an address, the Wi-Fi station
// is up, the access point runs.
struct ModeInput
{
  bool off = false;
  bool eth_uplink = false;
  bool eth_has_ip = false;
  bool sta_up = false;
  bool ap_active = false;
};

// Network mode of the status by the rules of NetMode.
NetMode net_mode(const ModeInput &in);
// API name of a network mode: "off", "connecting", "sta", "ap", "eth".
const char *net_mode_name(NetMode mode);

// Times of the rules (from cfg:: in the firmware).
struct Timing
{
  uint32_t auto_eth_wait_ms = 0;    // `auto`: wait for the Ethernet PHY link at boot
  uint32_t ap_fallback_ms = 0;      // `fallback`: AP after this long without the uplink
  uint32_t ap_grace_ms = 0;         // `fallback`: AP off this long after the uplink came up and the admin password
                                    // was set, associated AP clients included
  uint32_t service_eth_wait_ms = 0; // `service`: wait for an Ethernet IPv4 address at boot
};

// One pass of input.
struct Input
{
  Uplink uplink = Uplink::Wifi;
  ApMode ap_mode = ApMode::Fallback;
  bool board_eth = false;  // the board has an Ethernet link
  bool board_wifi = false; // the board has a Wi-Fi station
  bool board_ap = true;     // the board has the Wi-Fi radio of the configuration AP (feature `wifi`)
  LinkState eth = LinkState::Unused;
  bool eth_has_ip = false;
  LinkState sta = LinkState::Unused;
  bool sta_configured = false; // a Wi-Fi network (SSID) is set
  uint32_t now_ms = 0; // since the net task started
  bool loaded_from_nvs = false;
  bool ap_requested = false; // manual AP start (service screen button) pending, see ap_request_done()
  // The product's admin password is set (net::admin_set()).  False keeps the `fallback` AP on (op. 2026-11-02);
  // the default true leaves the rules as they were for a product that does not tie the AP to its setup.
  bool admin_set = true;
  // A Wi-Fi setup trial runs (since 0.31.0, docs/contract.md section 26): the AP stays on (unless `off`) so the client
  // that started it can read the result, also once the trial's station link is up.
  bool ap_hold = false;
};

// Wanted state after one pass.
struct Actions
{
  bool decided = false;     // the uplink is chosen (`auto` waits for Ethernet first)
  bool service_decided = false; // service mode is decided (at once on every board but `service` with factory settings)
  Link uplink = Link::None; // Eth or WifiSta once decided: the default route
  bool uplink_up = false;   // the uplink has an address
  bool run_eth = false;
  bool run_sta = false;
  bool run_ap = false;
  bool service_mode = false;
};

// Decisions of the net task; see the rules above.  Net task only.
class Planner
{
public:
  explicit Planner(const Timing &timing) : timing_(timing) {}

  // New settings: the uplink gets the full fallback time again (the uplink choice and service mode stay).
  void restart_offline(uint32_t now_ms);
  // One pass: takes the decisions due at `in.now_ms` and returns the wanted state.
  Actions step(const Input &in);

private:
  // Chooses the uplink once (Actions::decided); `auto` waits for the Ethernet PHY.
  void decide_uplink(const Input &in);
  // Decides service mode once (only `service` on an Ethernet board).
  void decide_service(const Input &in);
  // Follows uplink up/down for the fallback time and the start of the grace time (`ready`: uplink up and, in
  // `fallback`, the admin password set).
  void track_uplink(bool up, bool ready, uint32_t now_ms);
  // Whether the AP runs after this pass.
  bool want_ap(const Input &in, bool up) const;

  Timing timing_;
  bool decided_ = false;
  Link uplink_ = Link::None;
  bool service_decided_ = false;
  bool service_ = false;
  bool ap_on_ = false;
  bool was_up_ = false;
  bool was_ready_ = false;
  uint32_t offline_since_ms_ = 0;
  uint32_t ready_since_ms_ = 0;
};

// True when a change of `net_uplink` or `ap_mode` needs a restart (either differs from the value at boot).
bool restart_needed(Uplink boot_uplink, ApMode boot_ap, Uplink now_uplink, ApMode now_ap);
// True when a saved settings change restarts the panel: `net_uplink` / `ap_mode` changed (restart_needed()), or any
// save of the network or address group (`network_saved`) while the panel is in service mode (that save ends it).
bool restart_on_save(bool service_mode, bool network_saved, bool uplink_changed);

// What the net task does with a saved address change (NS-2).
enum class AddressApply : uint8_t
{
  Covered,  // an Object Manager bind already put the saved address on the interface (nothing to do)
  ApplyNow, // the uplink has an address: apply the new one at once
  Pending,  // offline: apply it when the uplink gets connected
};
// Decision for a saved address change: `om_covers` (the last OM bind is the saved address) wins, then `has_ip`.
AddressApply address_apply(bool om_covers, bool has_ip);

// True when a manual AP request (`Input::ap_requested`) has ended and the net task clears it: the pass with the
// request no longer runs the AP (the uplink came back and the grace time passed, or `ap_mode` is `off`).
bool ap_request_done(bool requested, const Actions &a);

// Actions of the access-point-only mode of the crash-loop escalation (web server crashed repeatedly): no Ethernet, no
// station, no uplink, the AP always on; the decisions count as taken (the start of CLU and the plugins does not
// wait) and service mode is not entered.  A board without the AP radio (`board_ap` false) keeps `a` unchanged: taking
// its uplink down would leave the panel unreachable.
Actions ap_only(const Actions &a, bool board_ap = true);

// What the Ethernet driver does with a start that has not succeeded yet.
enum class EthRetry : uint8_t
{
  Try,    // call ETH.begin() now
  Wait,   // a failed attempt was less than `gap_ms` ago
  GiveUp, // `max_attempts` attempts failed: PhyNotFound is final until a restart
};

// Ethernet start decision: `failures` failed attempts so far, the last one at `last_fail_ms` (wrap-safe against
// `now_ms`).  The first attempt is immediate; later ones wait `gap_ms`; after `max_attempts` failures it gives up.
EthRetry eth_retry(uint8_t failures, uint32_t last_fail_ms, uint32_t now_ms, uint8_t max_attempts, uint32_t gap_ms);

// Ethernet events the net task logs: bits of the result of EthLog::step().
constexpr uint8_t kEthLinkUp = 1u << 0;    // PHY link came up
constexpr uint8_t kEthLinkDown = 1u << 1;  // PHY link went down
constexpr uint8_t kEthGotIp = 1u << 2;     // the interface got an IPv4 address (DHCP lease)
constexpr uint8_t kEthLostIp = 1u << 3;    // the interface lost its address
constexpr uint8_t kEthNoAddress = 1u << 4; // still no address: "waiting for DHCP"

// Which Ethernet events to log, state changes only: link up / down, address got / lost, and while there is no
// address "waiting for DHCP" when that state begins (driver start, link change, lost address) and again every
// `repeat_ms` at most.  A driver that is not running (`started` false) resets the tracker and reports nothing.
// Net task only.
class EthLog
{
public:
  // One pass with the driver state at `now_ms` (wrap-safe); returns the event bits to log.
  uint8_t step(bool started, bool link, bool has_ip, uint32_t now_ms, uint32_t repeat_ms);

private:
  bool link_ = false;
  bool ip_ = false;
  bool waiting_ = false;
  uint32_t wait_logged_ms_ = 0;
};

// WPA2 needs a passphrase of at least 8 characters: a shorter admin password leaves the configuration AP open.
constexpr std::size_t kApPassMin = 8;

// The passphrase of the configuration AP for `admin_pass`: the admin password itself when it has at least kApPassMin
// characters, nullptr (open AP) otherwise or for nullptr.
const char *ap_passphrase(const char *admin_pass);

// What an admin password change does to a running configuration AP (A2-01, Z-861; D-18 amended op. 2026-11-20).
enum class Rekey : uint8_t
{
  None,  // AP stopped or passphrase unchanged: nothing (a stopped AP reads the new password at its next start)
  Now,   // restart the running AP at once so it never stays keyed with the old password (password change)
  Defer, // first key on an open AP (first setup): the AP stays open until its next start, so the setup client is
         // not dropped in the middle of the setup (op. 2026-11-20)
};

// The Rekey action for the running AP (`ap_on`) when the admin password goes from `old_pass` to `new_pass`, compared
// by their AP passphrases (ap_passphrase): open before and keyed now = Defer, any other difference = Now.
Rekey ap_rekey(bool ap_on, const char *old_pass, const char *new_pass);

} // namespace net_uplink
