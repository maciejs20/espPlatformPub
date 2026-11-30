// Tests of lib/net/net_phy phy_flap (Z-747): which link loss counts (real register reads of the 0.5.10 flap logs),
// the sliding window and its bound, the mark raised exactly once and kept, the SECR baseline from link up reads, the
// limits check and the wrap of the millisecond clock.

#include <unity.h>

#include <cstdint>

#include "phy_flap.h"

using net_phy::FlapLimits;
using net_phy::FlapWatch;

namespace
{

// Limits of the tests: 3 losses within 60 s.
constexpr FlapLimits kLim{3, 60000};

// One register read; defaults: the 0.5.10 flap log line "BMCR 3100 BMSR 7809 ANLPAR c1e1 MCSR 0002 ISFR 0098 PSCSR
// 0040 (-) SECR 1 - signal without link" (z747-0.5.10-flap.log, 9.865 s).
struct Regs
{
  std::uint16_t r[net_phy::kRegCount] = {};
  explicit Regs(std::uint16_t secr = 1)
  {
    r[net_phy::kBmcr] = 0x3100;
    r[net_phy::kBmsr] = 0x7809;
    r[net_phy::kAnlpar] = 0xc1e1;
    r[net_phy::kMcsr] = 0x0002;
    r[net_phy::kIsfr] = 0x0098;
    r[net_phy::kPscsr] = 0x0040;
    r[net_phy::kSecr] = secr;
  }
};

// Read of the flap log line at 17.872 s: link bit set ("up") and SECR 4.
Regs up_read(std::uint16_t secr)
{
  Regs g(secr);
  g.r[net_phy::kBmsr] = 0x782d;
  g.r[net_phy::kAnlpar] = 0x41e1;
  g.r[net_phy::kIsfr] = 0x00c8;
  g.r[net_phy::kPscsr] = 0x1058;
  return g;
}

// Feeds `n` counted losses (SECR rising by one each) at `t0`, `t0 + gap`, ...; returns how many calls returned true.
int feed_losses(FlapWatch &w, std::uint16_t &secr, std::uint32_t t0, std::uint32_t gap, int n)
{
  int marks = 0;
  for (int i = 0; i < n; ++i)
  {
    marks += w.on_link_change(Regs(++secr).r, true, t0 + static_cast<std::uint32_t>(i) * gap) ? 1 : 0;
  }
  return marks;
}

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// Losses of the flap log count (signal without link, and the "up" read with SECR rising); an unplugged cable (no
// energy), a power-down, an unchanged or lower SECR do not; a parallel detection fault with a rise does.
void test_bad_loss_classification()
{
  TEST_ASSERT_TRUE(net_phy::counts_as_bad_loss(Regs(1).r, 0));
  TEST_ASSERT_TRUE(net_phy::counts_as_bad_loss(up_read(4).r, 3));
  TEST_ASSERT_FALSE(net_phy::counts_as_bad_loss(Regs(3).r, 3));
  TEST_ASSERT_FALSE(net_phy::counts_as_bad_loss(Regs(2).r, 3));
  Regs no_energy(5);
  no_energy.r[net_phy::kMcsr] = 0x0000;
  TEST_ASSERT_FALSE(net_phy::counts_as_bad_loss(no_energy.r, 0));
  Regs pd(5);
  pd.r[net_phy::kBmcr] = 0x3900;
  TEST_ASSERT_FALSE(net_phy::counts_as_bad_loss(pd.r, 0));
  Regs parallel(5);
  parallel.r[net_phy::kIsfr] = 0x0004;
  TEST_ASSERT_TRUE(net_phy::counts_as_bad_loss(parallel.r, 0));
}

// Limits: 1 ... kMaxLosses losses, window above zero.
void test_limits_valid()
{
  TEST_ASSERT_TRUE(net_phy::limits_valid(kLim));
  FlapLimits l = kLim;
  l.losses = 0;
  TEST_ASSERT_FALSE(net_phy::limits_valid(l));
  l.losses = 1;
  TEST_ASSERT_TRUE(net_phy::limits_valid(l));
  l.losses = net_phy::kMaxLosses;
  TEST_ASSERT_TRUE(net_phy::limits_valid(l));
  l.losses = net_phy::kMaxLosses + 1;
  TEST_ASSERT_FALSE(net_phy::limits_valid(l));
  l = kLim;
  l.window_ms = 0;
  TEST_ASSERT_FALSE(net_phy::limits_valid(l));
}

// Window: the third loss exactly 60 s after the first marks, 60.001 s does not; the window slides (the next loss
// counts with the two before it).
void test_window_bound_and_slide()
{
  FlapWatch exact(kLim);
  std::uint16_t secr = 0;
  TEST_ASSERT_EQUAL_INT(0, feed_losses(exact, secr, 0, 30000, 2));
  TEST_ASSERT_TRUE(exact.on_link_change(Regs(++secr).r, true, 60000));
  TEST_ASSERT_TRUE(exact.unstable());

  FlapWatch late(kLim);
  secr = 0;
  feed_losses(late, secr, 0, 10000, 2);
  TEST_ASSERT_FALSE(late.on_link_change(Regs(++secr).r, true, 60001));
  TEST_ASSERT_FALSE(late.unstable());
  TEST_ASSERT_TRUE(late.on_link_change(Regs(++secr).r, true, 65000));
}

// The flap log order: down (SECR 1), up (SECR 3), down "up" read (SECR 4), up (SECR 8), down (SECR 9) - the third
// counted loss marks the link.
void test_flap_log_sequence()
{
  FlapWatch w(kLim);
  TEST_ASSERT_FALSE(w.on_link_change(Regs(1).r, true, 9865));
  TEST_ASSERT_FALSE(w.on_link_change(up_read(3).r, false, 15869));
  TEST_ASSERT_FALSE(w.on_link_change(up_read(4).r, true, 17872));
  TEST_ASSERT_FALSE(w.on_link_change(Regs(8).r, false, 23875));
  TEST_ASSERT_TRUE(w.on_link_change(Regs(9).r, true, 25880));
}

// The power-on log: one loss with the link back ("up" read, SECR 0) never marks, however often it repeats.
void test_healthy_losses_do_not_mark()
{
  FlapWatch w(kLim);
  for (std::uint32_t t = 0; t < 10; ++t)
  {
    TEST_ASSERT_FALSE(w.on_link_change(up_read(0).r, true, 9762 + t * 1000));
  }
  TEST_ASSERT_FALSE(w.unstable());
}

// A read with the link up only moves the baseline: losses with the same SECR as the up read do not count; a link up
// read never marks.
void test_baseline_from_up_read()
{
  FlapWatch w(kLim);
  for (int i = 0; i < 5; ++i)
  {
    TEST_ASSERT_FALSE(w.on_link_change(Regs(static_cast<std::uint16_t>(10 + i)).r, false, 1000));
  }
  w.on_link_change(up_read(20).r, false, 2000);
  w.on_link_change(Regs(20).r, true, 2100);
  w.on_link_change(Regs(20).r, true, 2200);
  TEST_ASSERT_FALSE(w.on_link_change(Regs(20).r, true, 2300));
  TEST_ASSERT_FALSE(w.unstable());
}

// The mark is raised once and kept: later counted losses return false and unstable() stays true.
void test_mark_once_and_kept()
{
  FlapWatch w(kLim);
  std::uint16_t secr = 0;
  TEST_ASSERT_EQUAL_INT(1, feed_losses(w, secr, 0, 1000, 3));
  TEST_ASSERT_EQUAL_INT(0, feed_losses(w, secr, 5000, 1000, 6));
  TEST_ASSERT_FALSE(w.on_link_change(up_read(0).r, false, 20000));
  TEST_ASSERT_TRUE(w.unstable());
}

// A single loss marks when losses is 1.
void test_single_loss_limit()
{
  FlapWatch w(FlapLimits{1, 60000});
  TEST_ASSERT_TRUE(w.on_link_change(Regs(1).r, true, 0));
}

// Times across the wrap of the 32-bit millisecond clock: the window is measured as a difference.
void test_clock_wrap()
{
  FlapWatch w(kLim);
  constexpr std::uint32_t kT0 = 0xFFFFFFC0u;
  std::uint16_t secr = 0;
  TEST_ASSERT_EQUAL_INT(1, feed_losses(w, secr, kT0, 30000, 3));
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_bad_loss_classification);
  RUN_TEST(test_limits_valid);
  RUN_TEST(test_window_bound_and_slide);
  RUN_TEST(test_flap_log_sequence);
  RUN_TEST(test_healthy_losses_do_not_mark);
  RUN_TEST(test_baseline_from_up_read);
  RUN_TEST(test_mark_once_and_kept);
  RUN_TEST(test_single_loss_limit);
  RUN_TEST(test_clock_wrap);
  return UNITY_END();
}
