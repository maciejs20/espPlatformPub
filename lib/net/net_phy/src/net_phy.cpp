// Decoding of the Ethernet PHY registers for the link change log (net_phy.h): the state of the PHY after a link loss
// and the register text.  Bit positions from the LAN8720A datasheet, section 4.2 (clause 22 registers 0, 1, 5 and the
// vendor registers 17, 26, 29, 31).

#include "net_phy.h"

#include <cstdio>

namespace net_phy
{
namespace
{

// BMCR bits.
constexpr std::uint16_t kBmcrReset = 1u << 15;
constexpr std::uint16_t kBmcrLoopback = 1u << 14;
constexpr std::uint16_t kBmcrPowerDown = 1u << 11;
constexpr std::uint16_t kBmcrIsolate = 1u << 10;
// BMSR bits (link status latches low until read).
constexpr std::uint16_t kBmsrRemoteFault = 1u << 4;
constexpr std::uint16_t kBmsrLink = 1u << 2;
// ANLPAR: the partner signals a remote fault.
constexpr std::uint16_t kAnlparRemoteFault = 1u << 13;
// MCSR: far loopback and energy on the line (read only).
constexpr std::uint16_t kMcsrFarLoopback = 1u << 9;
constexpr std::uint16_t kMcsrEnergyOn = 1u << 1;
// ISFR: parallel detection fault since the previous read.
constexpr std::uint16_t kIsfrParallelFault = 1u << 2;
// PSCSR speed indication, bits 4:2.
constexpr unsigned kPscsrSpeedShift = 2;
constexpr std::uint16_t kPscsrSpeedMask = 0x7;

// True when every bit of `mask` is set in `value`.
bool has(std::uint16_t value, std::uint16_t mask)
{
  return (value & mask) == mask;
}

// The state the control register forces (reset, power-down, isolate, loopback); Up when none (no forced state).
LinkHint forced_state(const std::uint16_t (&regs)[kRegCount])
{
  const std::uint16_t bmcr = regs[kBmcr];
  if (has(bmcr, kBmcrReset))
  {
    return LinkHint::Reset;
  }
  if (has(bmcr, kBmcrPowerDown))
  {
    return LinkHint::PowerDown;
  }
  if (has(bmcr, kBmcrIsolate))
  {
    return LinkHint::Isolated;
  }
  if (has(bmcr, kBmcrLoopback) || has(regs[kMcsr], kMcsrFarLoopback))
  {
    return LinkHint::Loopback;
  }
  return LinkHint::Up;
}

} // namespace

// A set link bit wins (the link is back); then a state the control register forces, a remote fault, the line without
// energy, a parallel detection fault, else a signal without a link.
LinkHint link_hint(const std::uint16_t (&regs)[kRegCount])
{
  if (has(regs[kBmsr], kBmsrLink))
  {
    return LinkHint::Up;
  }
  const LinkHint forced = forced_state(regs);
  if (forced != LinkHint::Up)
  {
    return forced;
  }
  if (has(regs[kBmsr], kBmsrRemoteFault) || has(regs[kAnlpar], kAnlparRemoteFault))
  {
    return LinkHint::RemoteFault;
  }
  if (!has(regs[kMcsr], kMcsrEnergyOn))
  {
    return LinkHint::NoEnergy;
  }
  if (has(regs[kIsfr], kIsfrParallelFault))
  {
    return LinkHint::ParallelFault;
  }
  return LinkHint::SignalNoLink;
}

// Log word of each state.
const char *hint_name(LinkHint h)
{
  switch (h)
  {
  case LinkHint::Up: return "up";
  case LinkHint::Reset: return "reset";
  case LinkHint::PowerDown: return "power-down";
  case LinkHint::Isolated: return "isolated";
  case LinkHint::Loopback: return "loopback";
  case LinkHint::RemoteFault: return "remote fault";
  case LinkHint::NoEnergy: return "no energy";
  case LinkHint::ParallelFault: return "parallel detection fault";
  case LinkHint::SignalNoLink: return "signal without link";
  }
  return "?";
}

// PSCSR speed indication: 001 10BASE-T half, 101 10BASE-T full, 010 100BASE-TX half, 110 100BASE-TX full.
const char *resolved_mode(std::uint16_t pscsr)
{
  switch ((pscsr >> kPscsrSpeedShift) & kPscsrSpeedMask)
  {
  case 0x1: return "10 half";
  case 0x5: return "10 full";
  case 0x2: return "100 half";
  case 0x6: return "100 full";
  default: return "-";
  }
}

// One snprintf; a result that does not fit leaves `out` empty.
bool format_regs(const std::uint16_t (&regs)[kRegCount], char *out, std::size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  const int n = std::snprintf(out, cap, "BMCR %04x BMSR %04x ANLPAR %04x MCSR %04x ISFR %04x PSCSR %04x (%s) SECR %u",
                              static_cast<unsigned>(regs[kBmcr]), static_cast<unsigned>(regs[kBmsr]),
                              static_cast<unsigned>(regs[kAnlpar]), static_cast<unsigned>(regs[kMcsr]),
                              static_cast<unsigned>(regs[kIsfr]), static_cast<unsigned>(regs[kPscsr]),
                              resolved_mode(regs[kPscsr]), static_cast<unsigned>(regs[kSecr]));
  if (n < 0 || static_cast<std::size_t>(n) >= cap)
  {
    out[0] = '\0';
    return false;
  }
  return true;
}

} // namespace net_phy
