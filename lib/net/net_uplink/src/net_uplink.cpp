// Network uplink decisions (net_uplink.h): setting texts, API names and the Planner rules.  Pure logic.

#include "net_uplink.h"

#include <cstring>

namespace net_uplink
{

// Text of `net_uplink` to its value; false for another text.
bool parse_uplink(const char *text, Uplink &out)
{
  if (text == nullptr)
  {
    return false;
  }
  if (std::strcmp(text, "auto") == 0)
  {
    out = Uplink::Auto;
  }
  else if (std::strcmp(text, "eth") == 0)
  {
    out = Uplink::Eth;
  }
  else if (std::strcmp(text, "wifi") == 0)
  {
    out = Uplink::Wifi;
  }
  else
  {
    return false;
  }
  return true;
}

// Text of `ap_mode` to its value; false for another text.
bool parse_ap_mode(const char *text, ApMode &out)
{
  if (text == nullptr)
  {
    return false;
  }
  if (std::strcmp(text, "fallback") == 0)
  {
    out = ApMode::Fallback;
  }
  else if (std::strcmp(text, "service") == 0)
  {
    out = ApMode::Service;
  }
  else if (std::strcmp(text, "off") == 0)
  {
    out = ApMode::Off;
  }
  else
  {
    return false;
  }
  return true;
}

// API name of a link.
const char *link_name(Link link)
{
  switch (link)
  {
  case Link::None: return "none";
  case Link::WifiSta: return "wifi_sta";
  case Link::WifiAp: return "wifi_ap";
  case Link::Eth: return "eth";
  }
  return "none";
}

// API name of a link state.
const char *link_state_name(LinkState state)
{
  switch (state)
  {
  case LinkState::Unused: return "unused";
  case LinkState::Down: return "down";
  case LinkState::Connecting: return "connecting";
  case LinkState::NoIp: return "no_ip";
  case LinkState::Up: return "up";
  }
  return "unused";
}

// API name of a link fault.
const char *link_fault_name(LinkFault fault)
{
  switch (fault)
  {
  case LinkFault::None: return "none";
  case LinkFault::PhyNotFound: return "phy_not_found";
  }
  return "none";
}

// Ethernet link state from the driver flags.
LinkState eth_link_state(bool started, bool link_up, bool has_ip)
{
  if (!started)
  {
    return LinkState::Unused;
  }
  if (!link_up)
  {
    return LinkState::Down;
  }
  return has_ip ? LinkState::Up : LinkState::NoIp;
}

// Network mode of the status: the Ethernet uplink by its address, the Wi-Fi uplink by its station; the AP and then
// Connecting otherwise (NetMode).
NetMode net_mode(const ModeInput &in)
{
  if (in.off)
  {
    return NetMode::Off;
  }
  const bool up = in.eth_uplink ? in.eth_has_ip : in.sta_up;
  if (up)
  {
    return in.eth_uplink ? NetMode::Eth : NetMode::Sta;
  }
  return in.ap_active ? NetMode::Ap : NetMode::Connecting;
}

// API name of a network mode.
const char *net_mode_name(NetMode mode)
{
  switch (mode)
  {
  case NetMode::Off:
    return "off";
  case NetMode::Connecting:
    return "connecting";
  case NetMode::Sta:
    return "sta";
  case NetMode::Ap:
    return "ap";
  case NetMode::Eth:
    return "eth";
  }
  return "?";
}

// Starts the fallback time again from `now_ms` (settings change).
void Planner::restart_offline(uint32_t now_ms)
{
  offline_since_ms_ = now_ms;
}

// Chooses the uplink once.  A board with one link always uses it; a fixed setting takes its link.
void Planner::decide_uplink(const Input &in)
{
  if (decided_)
  {
    return;
  }
  if (!in.board_eth)
  {
    uplink_ = Link::WifiSta;
  }
  else if (!in.board_wifi || in.uplink == Uplink::Eth)
  {
    uplink_ = Link::Eth;
  }
  else if (in.uplink == Uplink::Wifi)
  {
    uplink_ = Link::WifiSta;
  }
  // `auto` with both links: Ethernet when the PHY reports a link (with or without an address) within the wait.
  else if (in.eth == LinkState::NoIp || in.eth == LinkState::Up)
  {
    uplink_ = Link::Eth;
  }
  else if (in.now_ms >= timing_.auto_eth_wait_ms)
  {
    uplink_ = Link::WifiSta;
  }
  else
  {
    return;
  }
  decided_ = true;
}

// Decides service mode once: `service` on an Ethernet board, factory settings and no Ethernet address by the wait.
void Planner::decide_service(const Input &in)
{
  if (service_decided_)
  {
    return;
  }
  if (in.ap_mode != ApMode::Service || !in.board_eth || in.loaded_from_nvs || in.eth_has_ip)
  {
    service_decided_ = true;
    return;
  }
  if (in.now_ms >= timing_.service_eth_wait_ms)
  {
    service_decided_ = true;
    service_ = true;
  }
}

// Follows the uplink: the start of the grace time when it became ready (up, and in `fallback` with the admin password
// set), and the start of the offline time when the uplink is lost.
void Planner::track_uplink(bool up, bool ready, uint32_t now_ms)
{
  if (ready && !was_ready_)
  {
    ready_since_ms_ = now_ms;
  }
  if (!up && was_up_)
  {
    offline_since_ms_ = now_ms;
  }
  was_up_ = up;
  was_ready_ = ready;
}

namespace
{

// The AP stays on whatever the uplink does: a Wi-Fi setup trial holds it (its client reads the result on the AP,
// op. 2026-11-20), or `fallback` without the admin password (op. 2026-11-02: the open configuration AP stays until the
// device is set up).  `off` is checked before.
bool ap_kept(const Input &in)
{
  return in.ap_hold || (in.ap_mode == ApMode::Fallback && !in.admin_set);
}

} // namespace

// Whether the AP runs: always in service mode, never with `off`; `fallback` after the offline time or while the Wi-Fi
// uplink has no network or while the admin password is not set, off after the grace time once the uplink is up, the
// admin password is set and no client uses the AP.
bool Planner::want_ap(const Input &in, bool up) const
{
  if (service_)
  {
    return true;
  }
  if (in.ap_mode == ApMode::Off)
  {
    return false;
  }
  if (ap_kept(in))
  {
    return true;
  }
  if (in.ap_mode == ApMode::Fallback && decided_ && uplink_ == Link::WifiSta && !in.sta_configured)
  {
    return true;
  }
  if (up)
  {
    // The grace rule also ends an AP started by request (ap_on_ is only ever true in `service` by request).
    // Associated clients do not extend it: the open AP must end at the grace time (op. 2026-11-02).
    return ap_on_ && in.now_ms - ready_since_ms_ <= timing_.ap_grace_ms;
  }
  if (in.ap_requested)
  {
    return true; // operator decision 2026-10-15: manual start from the service screen, no fallback wait
  }
  if (in.ap_mode != ApMode::Fallback)
  {
    return false;
  }
  return ap_on_ || in.now_ms - offline_since_ms_ > timing_.ap_fallback_ms;
}

// One pass of the rules.
Actions Planner::step(const Input &in)
{
  decide_uplink(in);
  decide_service(in);
  Actions a;
  a.decided = decided_;
  a.service_decided = service_decided_;
  a.uplink = decided_ ? uplink_ : Link::None;
  const LinkState uplink_state = uplink_ == Link::Eth ? in.eth : in.sta;
  a.uplink_up = decided_ && uplink_state == LinkState::Up;
  const bool ready = a.uplink_up && (in.admin_set || in.ap_mode != ApMode::Fallback);
  track_uplink(a.uplink_up, ready, in.now_ms);
  a.service_mode = service_;
  a.run_eth = in.board_eth && (!decided_ || uplink_ == Link::Eth || service_);
  a.run_sta = decided_ && uplink_ == Link::WifiSta;
  // Without the AP radio the AP never runs; service mode still keeps the CLU subsystem off (decide_service).
  ap_on_ = in.board_ap && want_ap(in, a.uplink_up);
  a.run_ap = ap_on_;
  return a;
}

// True when either setting differs from its value at boot.
bool restart_needed(Uplink boot_uplink, ApMode boot_ap, Uplink now_uplink, ApMode now_ap)
{
  return boot_uplink != now_uplink || boot_ap != now_ap;
}

// Restart after a save: a changed uplink setting always, any network save while in service mode.
bool restart_on_save(bool service_mode, bool network_saved, bool uplink_changed)
{
  return uplink_changed || (service_mode && network_saved);
}

// OM bind first (the CLU binds once and only writes its parameters, R18), then online / offline.
AddressApply address_apply(bool om_covers, bool has_ip)
{
  if (om_covers)
  {
    return AddressApply::Covered;
  }
  return has_ip ? AddressApply::ApplyNow : AddressApply::Pending;
}

// A manual AP request ends when its pass does not run the AP.
bool ap_request_done(bool requested, const Actions &a)
{
  return requested && !a.run_ap;
}

// The planner's actions with every uplink link off and the AP on.
Actions ap_only(const Actions &a, bool board_ap)
{
  if (!board_ap)
  {
    return a;
  }
  Actions out = a;
  out.decided = true;
  out.service_decided = true;
  out.service_mode = false;
  out.uplink = Link::None;
  out.uplink_up = false;
  out.run_eth = false;
  out.run_sta = false;
  out.run_ap = true;
  return out;
}

// Ethernet start retry decision.
EthRetry eth_retry(uint8_t failures, uint32_t last_fail_ms, uint32_t now_ms, uint8_t max_attempts, uint32_t gap_ms)
{
  if (failures >= max_attempts)
  {
    return EthRetry::GiveUp;
  }
  if (failures == 0)
  {
    return EthRetry::Try;
  }
  return now_ms - last_fail_ms >= gap_ms ? EthRetry::Try : EthRetry::Wait;
}

// Ethernet log events of one pass.
uint8_t EthLog::step(bool started, bool link, bool has_ip, uint32_t now_ms, uint32_t repeat_ms)
{
  if (!started)
  {
    *this = EthLog{};
    return 0;
  }
  uint8_t ev = 0;
  if (link != link_)
  {
    ev |= link ? kEthLinkUp : kEthLinkDown;
    link_ = link;
  }
  if (has_ip != ip_)
  {
    ev |= has_ip ? kEthGotIp : kEthLostIp;
    ip_ = has_ip;
  }
  if (has_ip)
  {
    waiting_ = false;
    return ev;
  }
  // The wait line again on every change of the link or the address, else at most every repeat_ms.
  const bool changed = (ev & (kEthLinkUp | kEthLinkDown | kEthLostIp)) != 0;
  if (!waiting_ || changed || now_ms - wait_logged_ms_ >= repeat_ms)
  {
    ev |= kEthNoAddress;
    waiting_ = true;
    wait_logged_ms_ = now_ms;
  }
  return ev;
}

// AP passphrase of an admin password.
const char *ap_passphrase(const char *admin_pass)
{
  return admin_pass != nullptr && std::strlen(admin_pass) >= kApPassMin ? admin_pass : nullptr;
}

// Restart of the running AP after an admin password change.
Rekey ap_rekey(bool ap_on, const char *old_pass, const char *new_pass)
{
  if (!ap_on)
  {
    return Rekey::None;
  }
  const char *was = ap_passphrase(old_pass);
  const char *now = ap_passphrase(new_pass);
  if (was == nullptr)
  {
    return now == nullptr ? Rekey::None : Rekey::Defer;
  }
  if (now == nullptr)
  {
    return Rekey::Now;
  }
  return std::strcmp(was, now) != 0 ? Rekey::Now : Rekey::None;
}

} // namespace net_uplink
