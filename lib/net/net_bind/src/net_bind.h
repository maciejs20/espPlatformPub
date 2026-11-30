#pragma once

// Decisions of a binding of the port 24 shell (`ipconfig staticip`, the `dhcp` fallback address, `unbind`) made like
// the CLU RTCS stack (dump 5.13.02, F-103), without hardware:
//  - which address/mask pair the interface accepts at all (IPIF_bind),
//  - the steps of the ARP probe before a bind (RTCS_if_probe_and_bind) and the next address the fallback tries
//    (ipcfg_bind_autoip_internal_actual),
//  - whether the station counts as connected while a shell unbind is in force,
//  - whether saved settings repeat the address an Object Manager `req_set_clu_ip` already bound.
// Addresses are in host order (first octet in the top byte).
//
// Threads: no shared state; a Probe belongs to the one task that steps it (the net task in firmware).

#include <cstdint>

namespace net_bind
{

// RTCS_if_probe_and_bind waits this long between the ARP request (IPIF_bind) and the check of the ARP cache
// (IPIF_bind_finish): `_time_delay(500)` at dump 0x851ca.
constexpr std::uint32_t kProbeWaitMs = 500;
// ipcfg_bind_autoip_internal_actual tries this many addresses, the given one included (R6 = 0x100, dump 0x8365c).
constexpr std::uint16_t kFallbackTries = 256;
// ipcfg_bind_staticip_internal probes its one address once.
constexpr std::uint16_t kStaticTries = 1;

// IPIF_bind (dump 0xef806..0xef824): true when the interface accepts `ip` with `mask`: the mask is contiguous
// (else RTCS 0x1506) and the host part is neither all zeros nor all ones (else 0x1505).
bool host_bindable(std::uint32_t ip, std::uint32_t mask);

// The address the fallback tries after `ip` failed (dump 0x836a0..0x836b6): the host part plus one, wrapped inside
// the network, `(ip & mask) | ((ip + 1) & ~mask)`.
std::uint32_t next_fallback(std::uint32_t ip, std::uint32_t mask);

// What the caller does after Probe::step() or Probe::verdict().
enum class ProbeAction : std::uint8_t
{
  None,  // nothing this pass
  Send,  // send an ARP request for address()
  Check, // look address() up in the ARP cache, then call verdict()
  Bind,  // nobody answered: bind address() (with the mask and gateway of the request)
  Fail,  // every try failed: the interface stays unbound (IPCFG 0x1d04)
};

// ARP probe of one bind, stepped by the caller every pass (no blocking wait): validity check, ARP request, wait
// kProbeWaitMs, cache check; an address in use or refused by IPIF_bind moves to next_fallback() while tries remain.
class Probe
{
public:
  // Starts a probe of `ip`/`mask` with `tries` addresses (kStaticTries or kFallbackTries); `tries` 0 fails at once.
  void start(std::uint32_t ip, std::uint32_t mask, std::uint16_t tries);
  // Ends a running probe without a result (the binding was dropped or Wi-Fi went off).
  void cancel();
  // One pass at `now` (ms, wrapping): Send when a request is due, Check when the wait is over, Fail when no try
  // remains, else None.
  ProbeAction step(std::uint32_t now);
  // Result of the cache check after Check: free -> Bind; in use -> the next address (None) or Fail without tries.
  // None when no check is due.
  ProbeAction verdict(bool in_use);
  // True from start() until Bind, Fail or cancel().
  bool active() const
  {
    return phase_ != Phase::Idle;
  }
  // The address being probed (after Bind: the one to bind).
  std::uint32_t address() const
  {
    return ip_;
  }
  // The mask of the probe.
  std::uint32_t mask() const
  {
    return mask_;
  }
  // Number of addresses tried so far, the current one included.
  std::uint16_t tried() const
  {
    return tried_;
  }

private:
  enum class Phase : std::uint8_t
  {
    Idle,
    Next,    // the current address is to be checked and probed
    Wait,    // the request went out at sent_
    Verdict, // the wait is over, the cache check result is due
  };
  // Moves to the next address and counts the failed try.
  void advance();

  std::uint32_t ip_ = 0;
  std::uint32_t mask_ = 0;
  std::uint32_t sent_ = 0;
  std::uint16_t left_ = 0;
  std::uint16_t tried_ = 0;
  Phase phase_ = Phase::Idle;
};

// Whether the station counts as connected for the configuration AP and the connection retries: an address
// (`got_ip`, Arduino WL_CONNECTED), or a Wi-Fi association while a shell `ipconfig unbind` is in force (the CLU
// stays unbound until a restart; the missing address is not a lost connection).
bool sta_link_up(bool got_ip, bool associated, bool unbind_in_force);

// Whether a link that reads up (`link_up`, sta_link_up) counts as a new connection: only after a station connect event
// that came after the last connect start (Z-591).  `connect_events` counts the station connect events,
// `events_at_begin` is that count taken right before the last WiFi.begin(); equal = no connect since then, so the
// status bits still describe the association that the new start dropped.  Counter wraps are harmless (only equality).
bool sta_connect_counts(bool link_up, std::uint32_t connect_events, std::uint32_t events_at_begin);

// Address bound by an Object Manager `req_set_clu_ip` (ip, mask, gateway; host order).
struct OmBound
{
  bool valid = false;
  std::uint32_t ip = 0;
  std::uint32_t mask = 0;
  std::uint32_t gw = 0;
};

// True when the saved settings that follow an OM bind (static `eff_ip`/`eff_mask`/`eff_gw`, not DHCP) are the address
// that bind already put on the interface: the net task then does not bind it a second time (R18 - the CLU binds once
// and only writes its parameters afterwards).
bool om_bind_covers(const OmBound &bound, bool eff_dhcp, std::uint32_t eff_ip, std::uint32_t eff_mask,
                    std::uint32_t eff_gw);

} // namespace net_bind
