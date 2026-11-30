// Implementation of the shell binding decisions (net_bind.h): the IPIF_bind address check, the fallback address
// sequence and the ARP probe steps of RTCS_if_probe_and_bind / ipcfg_bind_autoip_internal_actual (dump 5.13.02).

#include "net_bind.h"

namespace net_bind
{

// IPIF_bind: ~mask + 1 shares no bit with ~mask only for a contiguous mask; the host part must not be 0 or all ones.
bool host_bindable(std::uint32_t ip, std::uint32_t mask)
{
  const std::uint32_t host_bits = ~mask;
  if ((host_bits & (host_bits + 1u)) != 0u)
  {
    return false;
  }
  const std::uint32_t host = ip & host_bits;
  return host != 0u && host != host_bits;
}

// Next host address inside the network of `mask` (wraps from the last host part back to 0).
std::uint32_t next_fallback(std::uint32_t ip, std::uint32_t mask)
{
  return (ip & mask) | ((ip + 1u) & ~mask);
}

// Starts the probe at the first address.
void Probe::start(std::uint32_t ip, std::uint32_t mask, std::uint16_t tries)
{
  ip_ = ip;
  mask_ = mask;
  left_ = tries;
  tried_ = 0;
  sent_ = 0;
  phase_ = Phase::Next;
}

// Drops the probe.
void Probe::cancel()
{
  phase_ = Phase::Idle;
}

// The current address failed: one try fewer, the next address.
void Probe::advance()
{
  ip_ = next_fallback(ip_, mask_);
  --left_;
}

// One pass of the probe.
ProbeAction Probe::step(std::uint32_t now)
{
  switch (phase_)
  {
  case Phase::Idle:
  case Phase::Verdict:
    return ProbeAction::None;
  case Phase::Next:
    // An address IPIF_bind refuses fails at once, without a request or a wait (it still counts as a try).
    while (left_ > 0 && !host_bindable(ip_, mask_))
    {
      ++tried_;
      advance();
    }
    if (left_ == 0)
    {
      phase_ = Phase::Idle;
      return ProbeAction::Fail;
    }
    ++tried_;
    sent_ = now;
    phase_ = Phase::Wait;
    return ProbeAction::Send;
  case Phase::Wait:
    if (now - sent_ < kProbeWaitMs)
    {
      return ProbeAction::None;
    }
    phase_ = Phase::Verdict;
    return ProbeAction::Check;
  }
  return ProbeAction::None;
}

// Result of the ARP cache check.
ProbeAction Probe::verdict(bool in_use)
{
  if (phase_ != Phase::Verdict)
  {
    return ProbeAction::None;
  }
  if (!in_use)
  {
    phase_ = Phase::Idle;
    return ProbeAction::Bind;
  }
  advance();
  if (left_ == 0)
  {
    phase_ = Phase::Idle;
    return ProbeAction::Fail;
  }
  phase_ = Phase::Next;
  return ProbeAction::None;
}

// Connected = an address, or an association while an unbind is in force.
bool sta_link_up(bool got_ip, bool associated, bool unbind_in_force)
{
  return got_ip || (unbind_in_force && associated);
}

// Up and a connect event since the last start.
bool sta_connect_counts(bool link_up, std::uint32_t connect_events, std::uint32_t events_at_begin)
{
  return link_up && connect_events != events_at_begin;
}

// The saved address equals the one the OM bind put on the interface (static, same address, mask and gateway).
bool om_bind_covers(const OmBound &bound, bool eff_dhcp, std::uint32_t eff_ip, std::uint32_t eff_mask,
                    std::uint32_t eff_gw)
{
  return bound.valid && !eff_dhcp && bound.ip == eff_ip && bound.mask == eff_mask && bound.gw == eff_gw;
}

} // namespace net_bind
