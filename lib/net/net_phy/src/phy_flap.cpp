// Detector of an unstable Ethernet PHY link (phy_flap.h, Z-747): which loss counts and the sliding window.  Times
// compared as unsigned differences (wrap-safe).

#include "phy_flap.h"

namespace net_phy
{

// Energy on the line and a symbol error counter above the previous read.
bool counts_as_bad_loss(const std::uint16_t (&regs)[kRegCount], std::uint16_t prev_secr)
{
  const LinkHint h = link_hint(regs);
  const bool energy = h == LinkHint::Up || h == LinkHint::ParallelFault || h == LinkHint::SignalNoLink;
  return energy && regs[kSecr] > prev_secr;
}

// Appends `now` (dropping the oldest when full) and checks the span of the last `losses` entries.
bool FlapWatch::add_loss(std::uint32_t now)
{
  if (loss_count_ == lim_.losses)
  {
    for (std::uint8_t i = 1; i < loss_count_; ++i)
    {
      loss_ms_[i - 1] = loss_ms_[i];
    }
    --loss_count_;
  }
  loss_ms_[loss_count_++] = now;
  return loss_count_ == lim_.losses && now - loss_ms_[0] <= lim_.window_ms;
}

// Moves the SECR baseline on every read until the mark; a counted loss that completes the window sets it once.
bool FlapWatch::on_link_change(const std::uint16_t (&regs)[kRegCount], bool down, std::uint32_t now)
{
  if (unstable_)
  {
    return false;
  }
  const bool bad = down && counts_as_bad_loss(regs, secr_);
  secr_ = regs[kSecr];
  if (!bad || !add_loss(now))
  {
    return false;
  }
  unstable_ = true;
  return true;
}

} // namespace net_phy
