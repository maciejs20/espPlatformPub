#pragma once

// Detector of an unstable Ethernet PHY link (Z-747, known limitation of the KC868-A8: after an EN reset the LAN8720
// keeps losing its link with rising receive symbol errors until the board is power-cycled).  It watches the register
// read the net task makes at every link change: a loss with energy on the line and a symbol error counter (SECR) above
// the previous read counts; `losses` counted losses within `window_ms` mark the link unstable, once and for the rest
// of the boot (only a power cycle clears the state, so nothing resets the mark).  It takes no action on the PHY.
// The net task drives it (src/net/link/eth_rmii.cpp); the limits come from app_config.h.
//
// Pure logic, no hardware; one object is used by one task only.  Times are millis() values compared wrap-safe.

#include <cstdint>

#include "net_phy.h"

namespace net_phy
{

// Most counted losses one window can need (bound of FlapLimits::losses and of the stored loss times).
constexpr std::uint8_t kMaxLosses = 8;

// Limits of the detector.
struct FlapLimits
{
  std::uint8_t losses;     // counted losses that mark the link unstable (1 ... kMaxLosses)
  std::uint32_t window_ms; // ... when the first and the last of them are at most this far apart
};

// True when `l` can work: 1 ... kMaxLosses losses and a window above zero.
constexpr bool limits_valid(const FlapLimits &l)
{
  return l.losses >= 1 && l.losses <= kMaxLosses && l.window_ms > 0;
}

// True when a register read at a link loss counts: energy on the line (link_hint() Up, ParallelFault or
// SignalNoLink: a flapping link, not an unplugged cable, a power-down or a remote fault) and SECR above `prev_secr`,
// the value of the previous read.
bool counts_as_bad_loss(const std::uint16_t (&regs)[kRegCount], std::uint16_t prev_secr);

// Loss watch of one PHY (see the file comment).
class FlapWatch
{
public:
  constexpr explicit FlapWatch(const FlapLimits &limits) : lim_(limits) {}

  // A register read at a link change (`down`: the link was lost) at `now`.  Returns true exactly once: when a counted
  // loss completes `losses` within the window.  A read with the link up only moves the SECR baseline; after the mark
  // every read is ignored.
  bool on_link_change(const std::uint16_t (&regs)[kRegCount], bool down, std::uint32_t now);

  // True after the link was marked unstable (until the next boot).
  bool unstable() const { return unstable_; }

private:
  // Adds a counted loss at `now`; true when the last `losses` of them are within the window.
  bool add_loss(std::uint32_t now);

  FlapLimits lim_;
  std::uint32_t loss_ms_[kMaxLosses] = {}; // times of the counted losses, oldest first
  std::uint8_t loss_count_ = 0;            // entries of loss_ms_ in use (at most lim_.losses)
  std::uint16_t secr_ = 0;                 // SECR of the previous read (0 at boot: the driver start soft-resets)
  bool unstable_ = false;
};

} // namespace net_phy
