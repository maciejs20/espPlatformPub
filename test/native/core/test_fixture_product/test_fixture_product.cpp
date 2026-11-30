// Native tests of the fixture product (fixture/): its settings meet the contract, its board meets the concepts and the
// lookups read it.  Run: pio test -e native -f native/core/test_fixture_product

#include <unity.h>

#include <cstdint>
#include <cstring>

#include "board_check.h"
#include "board_types.h"
#include "bsp/boards/fixture_s3/board_spec.h"
#include "settings_contract.h"
#include "settings_model.h"

namespace
{

constexpr const board_model::BoardSpec &kBoard = board_spec::fixture_s3::kBoard;

} // namespace

static_assert(settings_contract::PlatformSettings<settings::Settings>, "the fixture's settings miss a contract field");
static_assert(settings_contract::PortalSettings<settings::Settings>, "the fixture's settings miss a startupPortal field");
static_assert(board_model::PlatformSpec<board_model::BoardSpec>, "the fixture's board misses a field");

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// The pin lookup finds a line of the table and answers 0xFF for a role the table has not.
void test_board_pin_lookup()
{
  TEST_ASSERT_EQUAL_UINT8(10, board_model::pin_of(kBoard, board_model::Role::Eth, board_model::kEthLineSpiCs));
  TEST_ASSERT_EQUAL_UINT8(0xFF, board_model::pin_of(kBoard, board_model::Role::LcdDe));
}

// UART0 pins and no USB console feature: the log console is UART0.
void test_board_console_is_uart0()
{
  TEST_ASSERT_TRUE(board_model::console_of(kBoard) == board_model::Console::Uart0);
}

// An Ethernet interface with the feature on: the Ethernet uplink, no Wi-Fi uplink.
void test_board_net_offer()
{
  const board_model::NetOffer offer = board_model::net_offer(kBoard);
  TEST_ASSERT_TRUE(offer.eth);
  TEST_ASSERT_FALSE(offer.wifi);
  TEST_ASSERT_TRUE(offer.ap_service);
  TEST_ASSERT_FALSE(offer.ap_fallback);
}

// The chip name of the firmware marker.
void test_chip_name()
{
  TEST_ASSERT_EQUAL_STRING("esp32s3", board_model::chip_name(kBoard.chip));
}

// Equal chip ids pass; another one gets the whole refusal.
void test_image_chip_refusal()
{
  TEST_ASSERT_NULL(board_model::image_chip_refusal(9, 9));
  TEST_ASSERT_EQUAL_STRING("obraz dla innego układu", board_model::image_chip_refusal(0, 9));
}

// DHCP mode: no static address in effect.
void test_effective_ip_dhcp()
{
  settings::Settings s;
  std::strcpy(s.ip_addr, "10.0.0.2");
  const settings::EffectiveIp eff = settings::effective_ip(s);
  TEST_ASSERT_TRUE(eff.dhcp);
  TEST_ASSERT_EQUAL_STRING("", eff.addr);
}

// Static mode: the five fields in effect.
void test_effective_ip_static()
{
  settings::Settings s;
  std::strcpy(s.ip_mode, "static");
  std::strcpy(s.ip_addr, "10.0.0.2");
  std::strcpy(s.ip_mask, "255.255.255.0");
  std::strcpy(s.ip_gw, "10.0.0.1");
  std::strcpy(s.ip_dns1, "10.0.0.3");
  std::strcpy(s.ip_dns2, "10.0.0.4");
  const settings::EffectiveIp eff = settings::effective_ip(s);
  TEST_ASSERT_FALSE(eff.dhcp);
  TEST_ASSERT_EQUAL_STRING("10.0.0.2", eff.addr);
  TEST_ASSERT_EQUAL_STRING("255.255.255.0", eff.mask);
  TEST_ASSERT_EQUAL_STRING("10.0.0.1", eff.gw);
  TEST_ASSERT_EQUAL_STRING("10.0.0.3", eff.dns1);
  TEST_ASSERT_EQUAL_STRING("10.0.0.4", eff.dns2);
}

// The network fields are copied, the others stay.
void test_copy_network_fields()
{
  settings::Settings src;
  std::strcpy(src.hostname, "a");
  std::strcpy(src.wifi_ssid, "b");
  std::strcpy(src.ip_dns2, "c");
  std::strcpy(src.ntp_server, "other");
  settings::Settings dst;
  settings::copy_network_fields(dst, src);
  TEST_ASSERT_EQUAL_STRING("a", dst.hostname);
  TEST_ASSERT_EQUAL_STRING("b", dst.wifi_ssid);
  TEST_ASSERT_EQUAL_STRING("c", dst.ip_dns2);
  TEST_ASSERT_EQUAL_STRING("", dst.ntp_server);
}

// An address parses with the first octet on top; the highest octet passes.
void test_parse_ipv4_valid()
{
  uint32_t ip = 0;
  TEST_ASSERT_TRUE(settings::parse_ipv4("1.2.3.255", ip));
  TEST_ASSERT_EQUAL_HEX32(0x010203FF, ip);
}

// Above the limit, too short, a tail, empty and missing are refused and leave the output.
void test_parse_ipv4_invalid()
{
  uint32_t ip = 7;
  TEST_ASSERT_FALSE(settings::parse_ipv4("1.2.3.256", ip));
  TEST_ASSERT_FALSE(settings::parse_ipv4("1.2.3", ip));
  TEST_ASSERT_FALSE(settings::parse_ipv4("1.2.3.4x", ip));
  TEST_ASSERT_FALSE(settings::parse_ipv4("", ip));
  TEST_ASSERT_FALSE(settings::parse_ipv4(nullptr, ip));
  TEST_ASSERT_EQUAL_UINT32(7, ip);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_board_pin_lookup);
  RUN_TEST(test_board_console_is_uart0);
  RUN_TEST(test_board_net_offer);
  RUN_TEST(test_chip_name);
  RUN_TEST(test_image_chip_refusal);
  RUN_TEST(test_effective_ip_dhcp);
  RUN_TEST(test_effective_ip_static);
  RUN_TEST(test_copy_network_fields);
  RUN_TEST(test_parse_ipv4_valid);
  RUN_TEST(test_parse_ipv4_invalid);
  return UNITY_END();
}
