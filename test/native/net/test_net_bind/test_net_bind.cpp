// Tests of lib/net/net_bind: IPIF_bind address check, fallback address sequence, ARP probe steps (static: one try,
// fallback: up to 256) and the station link state while a shell unbind is in force (F-103).

#include <unity.h>

#include <cstdint>

#include "net_bind.h"

using net_bind::ProbeAction;

namespace
{
constexpr std::uint32_t kMask24 = 0xFFFFFF00u;
constexpr std::uint32_t kIp10 = 0xC0A8010Au; // 192.168.1.10
} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Host part 0 and broadcast are refused (0x1505), a non-contiguous mask too (0x1506); /32 has no valid host.
void test_host_bindable()
{
  TEST_ASSERT_TRUE(net_bind::host_bindable(kIp10, kMask24));
  TEST_ASSERT_TRUE(net_bind::host_bindable(0xC0A80101u, kMask24));
  TEST_ASSERT_TRUE(net_bind::host_bindable(0xC0A801FEu, kMask24));
  TEST_ASSERT_FALSE(net_bind::host_bindable(0xC0A80100u, kMask24));
  TEST_ASSERT_FALSE(net_bind::host_bindable(0xC0A801FFu, kMask24));
  TEST_ASSERT_FALSE(net_bind::host_bindable(kIp10, 0xFF00FF00u));
  TEST_ASSERT_FALSE(net_bind::host_bindable(kIp10, 0xFFFFFFFFu));
  TEST_ASSERT_FALSE(net_bind::host_bindable(0xC0A80101u, 0xFFFFFFFEu));
  TEST_ASSERT_TRUE(net_bind::host_bindable(kIp10, 0u));
}

// Next address: host part + 1, wrapping inside the network.
void test_next_fallback()
{
  TEST_ASSERT_EQUAL_HEX32(0xC0A8010Bu, net_bind::next_fallback(kIp10, kMask24));
  TEST_ASSERT_EQUAL_HEX32(0xC0A80100u, net_bind::next_fallback(0xC0A801FFu, kMask24));
  TEST_ASSERT_EQUAL_HEX32(0xC0A80000u, net_bind::next_fallback(0xC0A801FFu, 0xFFFFFE00u));
}

// A free address: Send, None before 500 ms, Check at exactly 500 ms, Bind on no answer.
void test_probe_free_binds_after_wait()
{
  net_bind::Probe p;
  TEST_ASSERT_FALSE(p.active());
  p.start(kIp10, kMask24, net_bind::kStaticTries);
  TEST_ASSERT_TRUE(p.active());
  TEST_ASSERT_EQUAL(ProbeAction::Send, p.step(1000));
  TEST_ASSERT_EQUAL(ProbeAction::None, p.verdict(false));
  TEST_ASSERT_EQUAL(ProbeAction::None, p.step(1499));
  TEST_ASSERT_EQUAL(ProbeAction::Check, p.step(1500));
  TEST_ASSERT_EQUAL(ProbeAction::None, p.step(1600));
  TEST_ASSERT_EQUAL(ProbeAction::Bind, p.verdict(false));
  TEST_ASSERT_FALSE(p.active());
  TEST_ASSERT_EQUAL_HEX32(kIp10, p.address());
  TEST_ASSERT_EQUAL(1, p.tried());
  TEST_ASSERT_EQUAL(ProbeAction::None, p.step(5000));
}

// The wait works across the millisecond counter wrap.
void test_probe_wait_wraps()
{
  net_bind::Probe p;
  p.start(kIp10, kMask24, 1);
  TEST_ASSERT_EQUAL(ProbeAction::Send, p.step(0xFFFFFF00u));
  TEST_ASSERT_EQUAL(ProbeAction::None, p.step(0x00000010u));
  TEST_ASSERT_EQUAL(ProbeAction::Check, p.step(0x000000F4u));
}

// Static bind: an address in use fails after the one try, the address unchanged.
void test_probe_static_in_use_fails()
{
  net_bind::Probe p;
  p.start(kIp10, kMask24, net_bind::kStaticTries);
  p.step(0);
  p.step(500);
  TEST_ASSERT_EQUAL(ProbeAction::Fail, p.verdict(true));
  TEST_ASSERT_FALSE(p.active());
}

// Static bind of a broadcast address fails without a request.
void test_probe_static_invalid_fails_without_send()
{
  net_bind::Probe p;
  p.start(0xC0A801FFu, kMask24, net_bind::kStaticTries);
  TEST_ASSERT_EQUAL(ProbeAction::Fail, p.step(0));
  TEST_ASSERT_FALSE(p.active());
}

// Fallback: an address in use moves to the next one, which is probed again.
void test_probe_fallback_moves_to_next()
{
  net_bind::Probe p;
  p.start(kIp10, kMask24, net_bind::kFallbackTries);
  p.step(0);
  p.step(500);
  TEST_ASSERT_EQUAL(ProbeAction::None, p.verdict(true));
  TEST_ASSERT_TRUE(p.active());
  TEST_ASSERT_EQUAL(ProbeAction::Send, p.step(750));
  TEST_ASSERT_EQUAL_HEX32(0xC0A8010Bu, p.address());
  TEST_ASSERT_EQUAL(ProbeAction::Check, p.step(1250));
  TEST_ASSERT_EQUAL(ProbeAction::Bind, p.verdict(false));
  TEST_ASSERT_EQUAL_HEX32(0xC0A8010Bu, p.address());
  TEST_ASSERT_EQUAL(2, p.tried());
}

// Fallback: exactly 256 tries; the 256th in use fails.  In a /24 the wrap passes .255 and .0 without a request.
void test_probe_fallback_256_tries()
{
  net_bind::Probe p;
  p.start(kIp10, kMask24, net_bind::kFallbackTries);
  std::uint32_t now = 0;
  int sends = 0;
  ProbeAction last = ProbeAction::None;
  for (int i = 0; i < 1000 && p.active(); ++i)
  {
    const ProbeAction a = p.step(now);
    if (a == ProbeAction::Send)
    {
      ++sends;
    }
    else if (a == ProbeAction::Check)
    {
      last = p.verdict(true);
    }
    else if (a == ProbeAction::Fail)
    {
      last = a;
    }
    now += 250;
  }
  TEST_ASSERT_EQUAL(ProbeAction::Fail, last);
  TEST_ASSERT_EQUAL(256, p.tried());
  TEST_ASSERT_EQUAL(254, sends);
}

// /32: no address is valid; the fallback fails after 256 tries without a request.
void test_probe_fallback_host_mask_fails()
{
  net_bind::Probe p;
  p.start(kIp10, 0xFFFFFFFFu, net_bind::kFallbackTries);
  TEST_ASSERT_EQUAL(ProbeAction::Fail, p.step(0));
  TEST_ASSERT_EQUAL(256, p.tried());
}

// Zero tries fails at once; cancel() ends a running probe.
void test_probe_zero_tries_and_cancel()
{
  net_bind::Probe p;
  p.start(kIp10, kMask24, 0);
  TEST_ASSERT_EQUAL(ProbeAction::Fail, p.step(0));
  p.start(kIp10, kMask24, 1);
  TEST_ASSERT_EQUAL(ProbeAction::Send, p.step(0));
  p.cancel();
  TEST_ASSERT_FALSE(p.active());
  TEST_ASSERT_EQUAL(ProbeAction::None, p.step(600));
  TEST_ASSERT_EQUAL(ProbeAction::None, p.verdict(false));
}

// Link: an address always counts; an association only while an unbind is in force.
void test_sta_link_up()
{
  TEST_ASSERT_TRUE(net_bind::sta_link_up(true, true, false));
  TEST_ASSERT_TRUE(net_bind::sta_link_up(true, false, true));
  TEST_ASSERT_FALSE(net_bind::sta_link_up(false, true, false));
  TEST_ASSERT_TRUE(net_bind::sta_link_up(false, true, true));
  TEST_ASSERT_FALSE(net_bind::sta_link_up(false, false, true));
  TEST_ASSERT_FALSE(net_bind::sta_link_up(false, false, false));
}

// Z-591: a link that still reads up right after a new connect start (no connect event since) is not a connection;
// after one event it is; a down link never counts; equality only, so a wrapped counter still works.
void test_sta_connect_counts()
{
  TEST_ASSERT_FALSE(net_bind::sta_connect_counts(true, 5, 5));
  TEST_ASSERT_TRUE(net_bind::sta_connect_counts(true, 6, 5));
  TEST_ASSERT_FALSE(net_bind::sta_connect_counts(false, 6, 5));
  TEST_ASSERT_FALSE(net_bind::sta_connect_counts(false, 5, 5));
  TEST_ASSERT_TRUE(net_bind::sta_connect_counts(true, 0, 0xffffffffu));
}

// The OM bind covers the saved address only when it was bound, the settings are static and address, mask and gateway
// all match.
void test_om_bind_covers()
{
  net_bind::OmBound b;
  TEST_ASSERT_FALSE(net_bind::om_bind_covers(b, false, 0, 0, 0));
  b.valid = true;
  b.ip = 0x0a0a0c64u;
  b.mask = 0xffffff00u;
  b.gw = 0x0a0a0c01u;
  TEST_ASSERT_TRUE(net_bind::om_bind_covers(b, false, 0x0a0a0c64u, 0xffffff00u, 0x0a0a0c01u));
  TEST_ASSERT_FALSE(net_bind::om_bind_covers(b, true, 0x0a0a0c64u, 0xffffff00u, 0x0a0a0c01u));
  TEST_ASSERT_FALSE(net_bind::om_bind_covers(b, false, 0x0a0a0c65u, 0xffffff00u, 0x0a0a0c01u));
  TEST_ASSERT_FALSE(net_bind::om_bind_covers(b, false, 0x0a0a0c64u, 0xffff0000u, 0x0a0a0c01u));
  TEST_ASSERT_FALSE(net_bind::om_bind_covers(b, false, 0x0a0a0c64u, 0xffffff00u, 0x0a0a0cfeu));
}

// Unity runner.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_host_bindable);
  RUN_TEST(test_next_fallback);
  RUN_TEST(test_probe_free_binds_after_wait);
  RUN_TEST(test_probe_wait_wraps);
  RUN_TEST(test_probe_static_in_use_fails);
  RUN_TEST(test_probe_static_invalid_fails_without_send);
  RUN_TEST(test_probe_fallback_moves_to_next);
  RUN_TEST(test_probe_fallback_256_tries);
  RUN_TEST(test_probe_fallback_host_mask_fails);
  RUN_TEST(test_probe_zero_tries_and_cancel);
  RUN_TEST(test_sta_link_up);
  RUN_TEST(test_sta_connect_counts);
  RUN_TEST(test_om_bind_covers);
  return UNITY_END();
}
