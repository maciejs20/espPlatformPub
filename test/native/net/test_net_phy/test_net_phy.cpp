// Tests of lib/net/net_phy (Z-724): the PHY state named from one read of the LAN8720A registers (each state with its
// own bit, the order when several are set, the link bit first), the resolved speed text and the register text with
// its buffer bound (the longest text fits kRegsTextCap exactly, one byte less refuses and leaves it empty).

#include <unity.h>

#include <cstdint>
#include <cstring>

#include "net_phy.h"

using net_phy::LinkHint;

namespace
{

// Registers of a PHY that lost the link with a signal on the cable: auto-negotiation enabled (BMCR 0x1000), BMSR
// without link (0x7809: abilities, extended capability), ENERGYON set.
struct Regs
{
  std::uint16_t r[net_phy::kRegCount] = {};
  Regs()
  {
    r[net_phy::kBmcr] = 0x1000;
    r[net_phy::kBmsr] = 0x7809;
    r[net_phy::kMcsr] = 0x0002;
  }
};

// Enum to int for the assertions.
int hi(LinkHint h)
{
  return static_cast<int>(h);
}

} // namespace

// A register read is repeated once after a busy MDIO bus, never after another refusal or a second busy (Z-1024).
void test_retry_read()
{
  TEST_ASSERT_TRUE(net_phy::retry_read(true, 1));
  TEST_ASSERT_FALSE(net_phy::retry_read(true, 2));
  TEST_ASSERT_FALSE(net_phy::retry_read(true, 3));
  TEST_ASSERT_FALSE(net_phy::retry_read(false, 1));
  TEST_ASSERT_FALSE(net_phy::retry_read(false, 2));
}

// A request is answered by a read finished at or after it, also across the counter wrap (Z-1024).
void test_request_answered()
{
  TEST_ASSERT_TRUE(net_phy::request_answered(5, 5));
  TEST_ASSERT_TRUE(net_phy::request_answered(6, 5));
  TEST_ASSERT_FALSE(net_phy::request_answered(4, 5));
  TEST_ASSERT_FALSE(net_phy::request_answered(0, 5));
  TEST_ASSERT_TRUE(net_phy::request_answered(1, 0xFFFFFFFFu));
  TEST_ASSERT_FALSE(net_phy::request_answered(0xFFFFFFFFu, 1));
}

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// The link bit set: up, whatever else the registers hold.
void test_link_bit_wins()
{
  Regs g;
  g.r[net_phy::kBmsr] = 0x782d;
  g.r[net_phy::kMcsr] = 0;
  g.r[net_phy::kBmcr] = 0x1800;
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::Up), hi(net_phy::link_hint(g.r)));
}

// Each forced state of the control register, and their order: reset before power-down before isolate before
// loopback.
void test_forced_states()
{
  Regs g;
  g.r[net_phy::kBmcr] = 0x1000 | (1u << 15) | (1u << 11);
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::Reset), hi(net_phy::link_hint(g.r)));
  g.r[net_phy::kBmcr] = 0x1000 | (1u << 11) | (1u << 10);
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::PowerDown), hi(net_phy::link_hint(g.r)));
  g.r[net_phy::kBmcr] = 0x1000 | (1u << 10) | (1u << 14);
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::Isolated), hi(net_phy::link_hint(g.r)));
  g.r[net_phy::kBmcr] = 0x1000 | (1u << 14);
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::Loopback), hi(net_phy::link_hint(g.r)));
  g.r[net_phy::kBmcr] = 0x1000;
  g.r[net_phy::kMcsr] = 0x0002 | (1u << 9);
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::Loopback), hi(net_phy::link_hint(g.r)));
}

// A remote fault from the PHY's own status or from the partner's page; it comes before the energy check.
void test_remote_fault()
{
  Regs g;
  g.r[net_phy::kBmsr] = 0x7809 | (1u << 4);
  g.r[net_phy::kMcsr] = 0;
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::RemoteFault), hi(net_phy::link_hint(g.r)));
  g.r[net_phy::kBmsr] = 0x7809;
  g.r[net_phy::kAnlpar] = 0x2000;
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::RemoteFault), hi(net_phy::link_hint(g.r)));
}

// No energy on the line before a parallel detection fault; with energy the fault, else a signal without a link.
void test_energy_and_parallel_fault()
{
  Regs g;
  g.r[net_phy::kMcsr] = 0;
  g.r[net_phy::kIsfr] = 1u << 2;
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::NoEnergy), hi(net_phy::link_hint(g.r)));
  g.r[net_phy::kMcsr] = 0x0002;
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::ParallelFault), hi(net_phy::link_hint(g.r)));
  g.r[net_phy::kIsfr] = 0x00d0;
  TEST_ASSERT_EQUAL_INT(hi(LinkHint::SignalNoLink), hi(net_phy::link_hint(g.r)));
}

// Every state has its own log word.
void test_hint_names()
{
  TEST_ASSERT_EQUAL_STRING("up", net_phy::hint_name(LinkHint::Up));
  TEST_ASSERT_EQUAL_STRING("reset", net_phy::hint_name(LinkHint::Reset));
  TEST_ASSERT_EQUAL_STRING("power-down", net_phy::hint_name(LinkHint::PowerDown));
  TEST_ASSERT_EQUAL_STRING("isolated", net_phy::hint_name(LinkHint::Isolated));
  TEST_ASSERT_EQUAL_STRING("loopback", net_phy::hint_name(LinkHint::Loopback));
  TEST_ASSERT_EQUAL_STRING("remote fault", net_phy::hint_name(LinkHint::RemoteFault));
  TEST_ASSERT_EQUAL_STRING("no energy", net_phy::hint_name(LinkHint::NoEnergy));
  TEST_ASSERT_EQUAL_STRING("parallel detection fault", net_phy::hint_name(LinkHint::ParallelFault));
  TEST_ASSERT_EQUAL_STRING("signal without link", net_phy::hint_name(LinkHint::SignalNoLink));
}

// The four speed indications of PSCSR bits 4:2 and "-" for the others (other bits ignored).
void test_resolved_mode()
{
  TEST_ASSERT_EQUAL_STRING("10 half", net_phy::resolved_mode(0x1 << 2));
  TEST_ASSERT_EQUAL_STRING("10 full", net_phy::resolved_mode(0x5 << 2));
  TEST_ASSERT_EQUAL_STRING("100 half", net_phy::resolved_mode(0x2 << 2));
  TEST_ASSERT_EQUAL_STRING("100 full", net_phy::resolved_mode(0x1058));
  TEST_ASSERT_EQUAL_STRING("-", net_phy::resolved_mode(0));
  TEST_ASSERT_EQUAL_STRING("-", net_phy::resolved_mode(0x7 << 2));
}

// The exact text of a typical read.
void test_format_text()
{
  Regs g;
  g.r[net_phy::kAnlpar] = 0xc5e1;
  g.r[net_phy::kIsfr] = 0x0090;
  g.r[net_phy::kPscsr] = 0x1058;
  g.r[net_phy::kSecr] = 3;
  char out[net_phy::kRegsTextCap];
  TEST_ASSERT_TRUE(net_phy::format_regs(g.r, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("BMCR 1000 BMSR 7809 ANLPAR c5e1 MCSR 0002 ISFR 0090 PSCSR 1058 (100 full) SECR 3", out);
}

// The longest text fits kRegsTextCap exactly; one byte less refuses with an empty text; no buffer refuses.
void test_format_bound()
{
  Regs g;
  for (std::uint16_t &v : g.r)
  {
    v = 0xffff;
  }
  g.r[net_phy::kPscsr] = 0x0018;
  char out[net_phy::kRegsTextCap];
  TEST_ASSERT_TRUE(net_phy::format_regs(g.r, out, sizeof out));
  TEST_ASSERT_EQUAL_size_t(net_phy::kRegsTextCap - 1, std::strlen(out));
  TEST_ASSERT_FALSE(net_phy::format_regs(g.r, out, sizeof out - 1));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(net_phy::format_regs(g.r, nullptr, sizeof out));
}

// Clause-22 registers only on an Ethernet board with an RMII PHY: not on the W5500 (eth_spi, Z-858), not without
// Ethernet.
void test_clause22_readable()
{
  static_assert(net_phy::clause22_readable(true, false));
  TEST_ASSERT_TRUE(net_phy::clause22_readable(true, false));
  TEST_ASSERT_FALSE(net_phy::clause22_readable(true, true));
  TEST_ASSERT_FALSE(net_phy::clause22_readable(false, false));
  TEST_ASSERT_FALSE(net_phy::clause22_readable(false, true));
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_link_bit_wins);
  RUN_TEST(test_forced_states);
  RUN_TEST(test_remote_fault);
  RUN_TEST(test_energy_and_parallel_fault);
  RUN_TEST(test_hint_names);
  RUN_TEST(test_resolved_mode);
  RUN_TEST(test_format_text);
  RUN_TEST(test_format_bound);
  RUN_TEST(test_clause22_readable);
  RUN_TEST(test_retry_read);
  RUN_TEST(test_request_answered);
  return UNITY_END();
}
