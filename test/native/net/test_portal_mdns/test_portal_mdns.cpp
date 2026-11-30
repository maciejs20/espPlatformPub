// Tests of lib/net/net_portal_reg portal_mdns.h: the startupPortal mDNS query bytes and the answer check on the
// portal's real answer (portal_mdns_answers.h next to this file) and on damaged copies of it.
// Run: pio test -e native -f native/net/test_portal_mdns

#include <unity.h>

#include <array>
#include <cstdint>
#include <cstring>

#include "portal_mdns_answers.h"
#include "portal_mdns.h"

using portal_reg::RegistryUrl;

namespace
{

constexpr uint32_t kSource = 0x0A000009u;   // 10.0.0.9, sender of the answer
constexpr uint32_t kLoopback = 0x7F000001u; // 127.0.0.1

// Copy of the legacy answer the tests may damage.
using Legacy = std::array<uint8_t, sizeof fixtures::kPortalLegacyAnswer>;

// A fresh copy of the legacy answer.
Legacy legacy()
{
  Legacy m{};
  std::memcpy(m.data(), fixtures::kPortalLegacyAnswer, m.size());
  return m;
}

// parse_mdns_answer() on `m` from `source`, `out` preset to a marker so an unchanged result is visible.
bool parse(const uint8_t *m, size_t len, uint32_t source, RegistryUrl &out)
{
  std::strcpy(out.host, "unchanged");
  out.port = 1;
  return portal_reg::parse_mdns_answer(m, len, source, out);
}

// Writes `port` big-endian into the SRV port of `m`.
void set_port(Legacy &m, uint16_t port)
{
  m[fixtures::kLegacySrvPortAt] = static_cast<uint8_t>(port >> 8);
  m[fixtures::kLegacySrvPortAt + 1] = static_cast<uint8_t>(port & 0xffu);
}

} // namespace

// Unity hook: nothing to set up (every test builds its own message).
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// The query: header id 0 with one question, "_startup-portal._tcp.local" as labels, type PTR, class IN - exactly the
// bytes of the Node agent's buildMdnsQuery().
void test_query_bytes()
{
  static constexpr uint8_t kExpected[] = {
      0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x5f, 0x73,
      0x74, 0x61, 0x72, 0x74, 0x75, 0x70, 0x2d, 0x70, 0x6f, 0x72, 0x74, 0x61, 0x6c, 0x04, 0x5f,
      0x74, 0x63, 0x70, 0x05, 0x6c, 0x6f, 0x63, 0x61, 0x6c, 0x00, 0x00, 0x0c, 0x00, 0x01,
  };
  static_assert(sizeof kExpected == portal_reg::kMdnsQueryBytes);
  uint8_t buf[portal_reg::kMdnsQueryBytes + 4];
  std::memset(buf, 0xee, sizeof buf);
  TEST_ASSERT_EQUAL_size_t(portal_reg::kMdnsQueryBytes, portal_reg::build_mdns_query(buf, sizeof buf));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kExpected, buf, sizeof kExpected);
  TEST_ASSERT_EQUAL_HEX8(0xee, buf[portal_reg::kMdnsQueryBytes]);
}

// The query needs exactly kMdnsQueryBytes: one less or a null buffer gives 0, the exact size fits.
void test_query_buffer_limits()
{
  uint8_t buf[portal_reg::kMdnsQueryBytes];
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::build_mdns_query(buf, sizeof buf - 1));
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::build_mdns_query(nullptr, sizeof buf));
  TEST_ASSERT_EQUAL_size_t(portal_reg::kMdnsQueryBytes, portal_reg::build_mdns_query(buf, sizeof buf));
}

// RFC 1918 at its edges passes; loopback, public, link-local and the neighbours of 172.16/12 fail.
void test_address_valid()
{
  TEST_ASSERT_TRUE(portal_reg::mdns_address_valid(0x0A000000u));  // 10.0.0.0
  TEST_ASSERT_TRUE(portal_reg::mdns_address_valid(0x0AFFFFFFu));  // 10.255.255.255
  TEST_ASSERT_TRUE(portal_reg::mdns_address_valid(0xAC100000u));  // 172.16.0.0
  TEST_ASSERT_TRUE(portal_reg::mdns_address_valid(0xAC1FFFFFu));  // 172.31.255.255
  TEST_ASSERT_TRUE(portal_reg::mdns_address_valid(0xC0A80000u));  // 192.168.0.0
  TEST_ASSERT_FALSE(portal_reg::mdns_address_valid(0xAC0FFFFFu)); // 172.15.255.255
  TEST_ASSERT_FALSE(portal_reg::mdns_address_valid(0xAC200000u)); // 172.32.0.0
  TEST_ASSERT_FALSE(portal_reg::mdns_address_valid(kLoopback));
  TEST_ASSERT_FALSE(portal_reg::mdns_address_valid(0x0B000001u)); // 11.0.0.1
  TEST_ASSERT_FALSE(portal_reg::mdns_address_valid(0xA9FE0001u)); // 169.254.0.1
  TEST_ASSERT_FALSE(portal_reg::mdns_address_valid(0));
}

// The portal's own legacy answer (uncompressed, SRV and A in the additional section): the A record address and the
// SRV port, not the sender's address.
void test_legacy_answer()
{
  RegistryUrl out;
  TEST_ASSERT_TRUE(parse(fixtures::kPortalLegacyAnswer, sizeof fixtures::kPortalLegacyAnswer, kSource, out));
  TEST_ASSERT_EQUAL_STRING("10.0.0.5", out.host);
  TEST_ASSERT_EQUAL_UINT16(8098, out.port);
}

// A compressed answer with the question echoed, the A record before the SRV record and the cache-flush bit set.
void test_compressed_answer()
{
  RegistryUrl out;
  TEST_ASSERT_TRUE(parse(fixtures::kCompressedAnswer, sizeof fixtures::kCompressedAnswer, kSource, out));
  TEST_ASSERT_EQUAL_STRING("10.0.0.5", out.host);
  TEST_ASSERT_EQUAL_UINT16(8098, out.port);
}

// Without an A record of the SRV target (its owner renamed) the sender's address is used; a loopback sender then
// fails.
void test_no_a_record_uses_source()
{
  Legacy m = legacy();
  m[fixtures::kLegacyAOwnerAt + 1] = 'x';
  RegistryUrl out;
  TEST_ASSERT_TRUE(parse(m.data(), m.size(), kSource, out));
  TEST_ASSERT_EQUAL_STRING("10.0.0.9", out.host);
  TEST_ASSERT_EQUAL_UINT16(8098, out.port);
  TEST_ASSERT_FALSE(parse(m.data(), m.size(), kLoopback, out));
  TEST_ASSERT_EQUAL_STRING("unchanged", out.host);
}

// An A record with a public address is refused even from a private sender; the address is not replaced by the
// sender's.
void test_public_a_record_refused()
{
  Legacy m = legacy();
  m[fixtures::kLegacyAddressAt] = 8;
  RegistryUrl out;
  TEST_ASSERT_FALSE(parse(m.data(), m.size(), kSource, out));
  TEST_ASSERT_EQUAL_STRING("unchanged", out.host);
  TEST_ASSERT_EQUAL_UINT16(1, out.port);
}

// SRV port 0 fails; 1 and 65535 pass.
void test_srv_port_limits()
{
  Legacy m = legacy();
  RegistryUrl out;
  set_port(m, 0);
  TEST_ASSERT_FALSE(parse(m.data(), m.size(), kSource, out));
  set_port(m, 1);
  TEST_ASSERT_TRUE(parse(m.data(), m.size(), kSource, out));
  TEST_ASSERT_EQUAL_UINT16(1, out.port);
  set_port(m, 65535);
  TEST_ASSERT_TRUE(parse(m.data(), m.size(), kSource, out));
  TEST_ASSERT_EQUAL_UINT16(65535, out.port);
}

// A query (QR bit clear) is not an answer.
void test_query_is_not_answer()
{
  Legacy m = legacy();
  m[2] = 0x04;
  RegistryUrl out;
  TEST_ASSERT_FALSE(parse(m.data(), m.size(), kSource, out));
}

// Every truncation of the real answer fails (counts no longer fit), and a null message too.
void test_truncated()
{
  RegistryUrl out;
  for (size_t len = 0; len < sizeof fixtures::kPortalLegacyAnswer; ++len)
  {
    TEST_ASSERT_FALSE_MESSAGE(parse(fixtures::kPortalLegacyAnswer, len, kSource, out), "truncated answer accepted");
  }
  TEST_ASSERT_FALSE(parse(nullptr, sizeof fixtures::kPortalLegacyAnswer, kSource, out));
}

// The SRV record of another service type is not the portal; the service name compares without case.
void test_service_name()
{
  Legacy m = legacy();
  RegistryUrl out;
  // "_startup-portal" -> "_Startup-pOrtal" still matches.
  m[fixtures::kLegacySrvOwnerAt + 7] = 'S';
  m[fixtures::kLegacySrvOwnerAt + 16] = 'O';
  TEST_ASSERT_TRUE(parse(m.data(), m.size(), kSource, out));
  // "_startup-portal" -> "_startup-portax": another service.
  m[fixtures::kLegacySrvOwnerAt + 20] = 'x';
  TEST_ASSERT_FALSE(parse(m.data(), m.size(), kSource, out));
}

// A record name that points at itself (compression loop) fails instead of hanging.
void test_compression_loop()
{
  uint8_t m[sizeof fixtures::kCompressedAnswer];
  std::memcpy(m, fixtures::kCompressedAnswer, sizeof m);
  m[fixtures::kCompressedSrvOwnerAt + 1] = static_cast<uint8_t>(fixtures::kCompressedSrvOwnerAt);
  RegistryUrl out;
  TEST_ASSERT_FALSE(parse(m, sizeof m, kSource, out));
}

// A label longer than 63 bytes (the 0x40 tag) and a name longer than 255 bytes fail.
void test_name_limits()
{
  Legacy m = legacy();
  RegistryUrl out;
  m[fixtures::kLegacySrvOwnerAt] = 0x40;
  TEST_ASSERT_FALSE(parse(m.data(), m.size(), kSource, out));
  // Header (response, one answer) and a name of 5 labels of 63 bytes (320 bytes > 255).
  uint8_t big[12 + 5 * 64 + 1 + 10] = {0x00, 0x00, 0x84, 0x00, 0x00, 0x00, 0x00, 0x01};
  for (size_t i = 0; i < 5; ++i)
  {
    big[12 + i * 64] = 63;
    std::memset(big + 12 + i * 64 + 1, 'a', 63);
  }
  TEST_ASSERT_FALSE(parse(big, sizeof big, kSource, out));
}

// Unity runner.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_query_bytes);
  RUN_TEST(test_query_buffer_limits);
  RUN_TEST(test_address_valid);
  RUN_TEST(test_legacy_answer);
  RUN_TEST(test_compressed_answer);
  RUN_TEST(test_no_a_record_uses_source);
  RUN_TEST(test_public_a_record_refused);
  RUN_TEST(test_srv_port_limits);
  RUN_TEST(test_query_is_not_answer);
  RUN_TEST(test_truncated);
  RUN_TEST(test_service_name);
  RUN_TEST(test_compression_loop);
  RUN_TEST(test_name_limits);
  return UNITY_END();
}
