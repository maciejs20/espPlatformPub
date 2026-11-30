// Tests of lib/web/web_ws_push: the client table and its cap, the handshake verdict and close codes, the origin rule,
// liveness (ping and timeout), push due, client frames, the server frame header, the cap relation to the web client
// limit and the log-once flags of the WebSocket status push (operator 2026-11-02).
// Run: pio test -e native -f native/web/test_ws_push

#include <unity.h>

#include <cstdint>

#include "ws_push_rules.h"

using ws_push::Client;
using ws_push::ClientTable;
using ws_push::Event;
using ws_push::EventLog;
using ws_push::Handshake;
using ws_push::Liveness;

namespace
{

// Places of the table under test, freed by setUp().
Client s_places[3];

} // namespace

// Every place free again.
void setUp()
{
  for (Client &c : s_places)
  {
    c = Client{};
  }
}

// Nothing to remove.
void tearDown()
{
}

// The cap: below it a client is added, at it the next is refused and the table is unchanged.
void test_table_add_up_to_the_cap()
{
  ClientTable t(s_places, 2);
  TEST_ASSERT_EQUAL_UINT8(2, t.capacity());
  TEST_ASSERT_TRUE(t.add(50, 100));
  TEST_ASSERT_EQUAL_UINT8(1, t.count());
  TEST_ASSERT_TRUE(t.add(51, 200));
  TEST_ASSERT_EQUAL_UINT8(2, t.count());
  TEST_ASSERT_FALSE(t.add(52, 300));
  TEST_ASSERT_EQUAL_UINT8(2, t.count());
  TEST_ASSERT_NULL(t.find(52));
  TEST_ASSERT_EQUAL_INT(-1, s_places[2].fd);
}

// A negative socket and a second entry for one socket are refused.
void test_table_refuses_bad_and_duplicate_fd()
{
  ClientTable t(s_places, 3);
  TEST_ASSERT_FALSE(t.add(-1, 100));
  TEST_ASSERT_TRUE(t.add(50, 100));
  TEST_ASSERT_FALSE(t.add(50, 200));
  TEST_ASSERT_EQUAL_UINT8(1, t.count());
  TEST_ASSERT_EQUAL_UINT32(100, t.find(50)->seen_ms);
}

// A removed client frees its place for the next one; removing an unknown one changes nothing.
void test_table_remove_frees_the_place()
{
  ClientTable t(s_places, 2);
  TEST_ASSERT_TRUE(t.add(50, 100));
  TEST_ASSERT_TRUE(t.add(51, 100));
  TEST_ASSERT_FALSE(t.remove(52));
  TEST_ASSERT_EQUAL_UINT8(2, t.count());
  TEST_ASSERT_TRUE(t.remove(50));
  TEST_ASSERT_EQUAL_UINT8(1, t.count());
  TEST_ASSERT_NULL(t.find(50));
  TEST_ASSERT_FALSE(t.remove(50));
  TEST_ASSERT_TRUE(t.add(52, 300));
  TEST_ASSERT_EQUAL_INT(52, s_places[0].fd);
  TEST_ASSERT_EQUAL_UINT8(2, t.count());
}

// A new client starts seen at its handshake, not pinged.
void test_table_add_sets_the_times()
{
  ClientTable t(s_places, 1);
  TEST_ASSERT_TRUE(t.add(50, 1234));
  const Client &c = s_places[0];
  TEST_ASSERT_EQUAL_UINT32(1234, c.seen_ms);
  TEST_ASSERT_EQUAL_UINT32(1234, c.ping_ms);
  TEST_ASSERT_FALSE(c.pinged);
}

// A frame from the client moves its time and answers its ping; an unknown client is not added.
void test_table_seen()
{
  ClientTable t(s_places, 2);
  TEST_ASSERT_TRUE(t.add(50, 100));
  ws_push::note_ping(*t.find(50), 500);
  TEST_ASSERT_TRUE(t.seen(50, 700));
  TEST_ASSERT_EQUAL_UINT32(700, t.find(50)->seen_ms);
  TEST_ASSERT_FALSE(t.find(50)->pinged);
  TEST_ASSERT_FALSE(t.seen(51, 700));
  TEST_ASSERT_EQUAL_UINT8(1, t.count());
}

// A table without places refuses every client.
void test_table_without_places()
{
  ClientTable none(nullptr, 4);
  TEST_ASSERT_EQUAL_UINT8(0, none.capacity());
  TEST_ASSERT_FALSE(none.add(50, 0));
  ClientTable zero(s_places, 0);
  TEST_ASSERT_FALSE(zero.add(50, 0));
}

// The verdict: switch off first, then the origin, then the cap below, at and above it.
void test_handshake_verdicts()
{
  TEST_ASSERT_EQUAL(Handshake::Accept, ws_push::handshake(true, true, 0, 2));
  TEST_ASSERT_EQUAL(Handshake::Accept, ws_push::handshake(true, true, 1, 2));
  TEST_ASSERT_EQUAL(Handshake::Full, ws_push::handshake(true, true, 2, 2));
  TEST_ASSERT_EQUAL(Handshake::Full, ws_push::handshake(true, true, 3, 2));
  TEST_ASSERT_EQUAL(Handshake::CrossOrigin, ws_push::handshake(true, false, 0, 2));
  TEST_ASSERT_EQUAL(Handshake::CrossOrigin, ws_push::handshake(true, false, 2, 2));
  TEST_ASSERT_EQUAL(Handshake::Disabled, ws_push::handshake(false, false, 2, 2));
  TEST_ASSERT_EQUAL(Handshake::Disabled, ws_push::handshake(false, true, 0, 2));
}

// One close code per refusal, none for an accepted client.
void test_close_codes()
{
  TEST_ASSERT_EQUAL_UINT16(0, ws_push::close_code(Handshake::Accept));
  TEST_ASSERT_EQUAL_UINT16(1001, ws_push::close_code(Handshake::Disabled));
  TEST_ASSERT_EQUAL_UINT16(1008, ws_push::close_code(Handshake::CrossOrigin));
  TEST_ASSERT_EQUAL_UINT16(1013, ws_push::close_code(Handshake::Full));
}

// The page's own origin passes in both schemes and any case; a missing, empty, "null", foreign or other-port one and
// a cross-site fetch mark are refused, and so is a missing Host.
void test_origin_rule()
{
  TEST_ASSERT_TRUE(ws_push::origin_allowed("http://10.0.0.5", "10.0.0.5", nullptr));
  TEST_ASSERT_TRUE(ws_push::origin_allowed("https://device.local", "DEVICE.local", "same-origin"));
  TEST_ASSERT_TRUE(ws_push::origin_allowed("http://10.0.0.5:8080", "10.0.0.5:8080", nullptr));
  TEST_ASSERT_FALSE(ws_push::origin_allowed(nullptr, "10.0.0.5", nullptr));
  TEST_ASSERT_FALSE(ws_push::origin_allowed("", "10.0.0.5", nullptr));
  TEST_ASSERT_FALSE(ws_push::origin_allowed("null", "10.0.0.5", nullptr));
  TEST_ASSERT_FALSE(ws_push::origin_allowed("http://evil.example", "10.0.0.5", nullptr));
  TEST_ASSERT_FALSE(ws_push::origin_allowed("http://10.0.0.5:8080", "10.0.0.5", nullptr));
  TEST_ASSERT_FALSE(ws_push::origin_allowed("http://10.0.0.5", "10.0.0.5", "cross-site"));
  TEST_ASSERT_FALSE(ws_push::origin_allowed("http://10.0.0.5", nullptr, nullptr));
}

// Liveness: alive one below the ping time, ping at it, no second ping within a period, again a period later; drop at
// the timeout, not one below it, also when a ping would be due.
void test_liveness_ping_and_timeout()
{
  Client c{50, 1000, 1000, false};
  TEST_ASSERT_EQUAL(Liveness::Alive, ws_push::liveness(c, 1999, 1000, 3000));
  TEST_ASSERT_EQUAL(Liveness::Ping, ws_push::liveness(c, 2000, 1000, 3000));
  ws_push::note_ping(c, 2000);
  TEST_ASSERT_EQUAL(Liveness::Alive, ws_push::liveness(c, 2999, 1000, 3000));
  TEST_ASSERT_EQUAL(Liveness::Ping, ws_push::liveness(c, 3000, 1000, 3000));
  ws_push::note_ping(c, 3000);
  TEST_ASSERT_EQUAL(Liveness::Alive, ws_push::liveness(c, 3999, 1000, 3000));
  TEST_ASSERT_EQUAL(Liveness::Drop, ws_push::liveness(c, 4000, 1000, 3000));
  Client quiet{51, 0, 0, false};
  TEST_ASSERT_EQUAL(Liveness::Drop, ws_push::liveness(quiet, 3000, 1000, 3000));
}

// Liveness across the clock wrap: the age is a difference, not a comparison.
void test_liveness_wraps()
{
  const Client c{50, 0xFFFFFF00u, 0xFFFFFF00u, false};
  TEST_ASSERT_EQUAL(Liveness::Alive, ws_push::liveness(c, 0x00000010u, 1000, 3000));
  TEST_ASSERT_EQUAL(Liveness::Ping, ws_push::liveness(c, 0x00000300u, 1000, 3000));
}

// Push due: never without clients or with a push queued; at once for a joined client or the first push; else at the
// interval, not one below it, also across the clock wrap.
void test_push_due()
{
  TEST_ASSERT_FALSE(ws_push::push_due(0, false, true, false, 5000, 0, 2000));
  TEST_ASSERT_FALSE(ws_push::push_due(1, true, true, false, 5000, 0, 2000));
  TEST_ASSERT_TRUE(ws_push::push_due(1, false, false, false, 5000, 4999, 2000));
  TEST_ASSERT_TRUE(ws_push::push_due(1, false, true, true, 5000, 4999, 2000));
  TEST_ASSERT_FALSE(ws_push::push_due(2, false, false, true, 6999, 5000, 2000));
  TEST_ASSERT_TRUE(ws_push::push_due(2, false, false, true, 7000, 5000, 2000));
  // 0x5CF and 0x5D0 after 0xFFFFFE00 are 1999 and 2000 ms later.
  TEST_ASSERT_FALSE(ws_push::push_due(1, false, false, true, 0x000005CFu, 0xFFFFFE00u, 2000));
  TEST_ASSERT_TRUE(ws_push::push_due(1, false, false, true, 0x000005D0u, 0xFFFFFE00u, 2000));
}

// Client frames: ping answered, close answered, data, continuation and pong ignored; the size limit below, at and
// above 125 bytes, checked before the opcode.
void test_client_frames()
{
  using ws_push::ClientFrame;
  TEST_ASSERT_EQUAL(ClientFrame::Pong, ws_push::client_frame(ws_push::kOpPing, 4));
  TEST_ASSERT_EQUAL(ClientFrame::Close, ws_push::client_frame(ws_push::kOpClose, 2));
  TEST_ASSERT_EQUAL(ClientFrame::Ignore, ws_push::client_frame(ws_push::kOpText, 0));
  TEST_ASSERT_EQUAL(ClientFrame::Ignore, ws_push::client_frame(ws_push::kOpBinary, 3));
  TEST_ASSERT_EQUAL(ClientFrame::Ignore, ws_push::client_frame(ws_push::kOpContinuation, 3));
  TEST_ASSERT_EQUAL(ClientFrame::Ignore, ws_push::client_frame(ws_push::kOpPong, 4));
  TEST_ASSERT_EQUAL(ClientFrame::Ignore, ws_push::client_frame(ws_push::kOpText, 124));
  TEST_ASSERT_EQUAL(ClientFrame::Ignore, ws_push::client_frame(ws_push::kOpText, 125));
  TEST_ASSERT_EQUAL(ClientFrame::TooBig, ws_push::client_frame(ws_push::kOpText, 126));
  TEST_ASSERT_EQUAL(ClientFrame::TooBig, ws_push::client_frame(ws_push::kOpPing, 126));
}

// Header forms at their boundaries: 125 in 7 bits, 126 and 65535 in 16 bits, 65536 in 64 bits; FIN and the opcode.
void test_frame_header_lengths()
{
  std::uint8_t h[ws_push::kHeaderMax] = {};
  TEST_ASSERT_EQUAL_UINT(2u, ws_push::frame_header(ws_push::kOpText, 0, h));
  TEST_ASSERT_EQUAL_HEX8(0x81, h[0]);
  TEST_ASSERT_EQUAL_HEX8(0x00, h[1]);
  TEST_ASSERT_EQUAL_UINT(2u, ws_push::frame_header(ws_push::kOpText, 125, h));
  TEST_ASSERT_EQUAL_HEX8(125, h[1]);
  TEST_ASSERT_EQUAL_UINT(4u, ws_push::frame_header(ws_push::kOpText, 126, h));
  const std::uint8_t len126[] = {0x81, 126, 0x00, 126};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(len126, h, 4);
  TEST_ASSERT_EQUAL_UINT(4u, ws_push::frame_header(ws_push::kOpText, 0xFFFF, h));
  const std::uint8_t len65535[] = {0x81, 126, 0xFF, 0xFF};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(len65535, h, 4);
  TEST_ASSERT_EQUAL_UINT(10u, ws_push::frame_header(ws_push::kOpText, 0x10000, h));
  const std::uint8_t len65536[] = {0x81, 127, 0, 0, 0, 0, 0, 0x01, 0x00, 0x00};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(len65536, h, 10);
}

// The control frames the server sends: ping, pong and close with their opcodes.
void test_frame_header_control_opcodes()
{
  std::uint8_t h[ws_push::kHeaderMax] = {};
  TEST_ASSERT_EQUAL_UINT(2u, ws_push::frame_header(ws_push::kOpPing, 0, h));
  TEST_ASSERT_EQUAL_HEX8(0x89, h[0]);
  ws_push::frame_header(ws_push::kOpPong, 4, h);
  TEST_ASSERT_EQUAL_HEX8(0x8A, h[0]);
  TEST_ASSERT_EQUAL_HEX8(4, h[1]);
  ws_push::frame_header(ws_push::kOpClose, 2, h);
  TEST_ASSERT_EQUAL_HEX8(0x88, h[0]);
}

// The cap relation: at least one; two plain sessions under the client limit, one under the file transfer window
// limit; below, at and above each boundary (6 / 5 client sockets: up to 4; 12 / 11: up to 10).
void test_cap_fits()
{
  TEST_ASSERT_FALSE(ws_push::cap_fits(0, 6, 5));
  TEST_ASSERT_TRUE(ws_push::cap_fits(1, 6, 5));
  TEST_ASSERT_TRUE(ws_push::cap_fits(2, 6, 5));
  TEST_ASSERT_TRUE(ws_push::cap_fits(4, 6, 5));
  TEST_ASSERT_FALSE(ws_push::cap_fits(5, 6, 5));
  TEST_ASSERT_FALSE(ws_push::cap_fits(4, 6, 4));
  TEST_ASSERT_TRUE(ws_push::cap_fits(3, 6, 4));
  TEST_ASSERT_TRUE(ws_push::cap_fits(10, 12, 11));
  TEST_ASSERT_FALSE(ws_push::cap_fits(11, 12, 11));
  TEST_ASSERT_FALSE(ws_push::cap_fits(1, 2, 2));
}

// Log once per kind: the second event of a kind is silent, another kind logs; refusals log again after an admitted
// client, drops only after a complete push, and each clear leaves the other group alone.
void test_event_log_once_per_kind()
{
  EventLog log;
  TEST_ASSERT_TRUE(log.first(Event::Full));
  TEST_ASSERT_FALSE(log.first(Event::Full));
  TEST_ASSERT_TRUE(log.first(Event::CrossOrigin));
  TEST_ASSERT_TRUE(log.first(Event::Stalled));
  TEST_ASSERT_FALSE(log.first(Event::Stalled));
  log.clear_refusals();
  TEST_ASSERT_TRUE(log.first(Event::Full));
  TEST_ASSERT_TRUE(log.first(Event::CrossOrigin));
  TEST_ASSERT_FALSE(log.first(Event::Stalled));
  log.clear_drops();
  TEST_ASSERT_TRUE(log.first(Event::Stalled));
  TEST_ASSERT_FALSE(log.first(Event::Full));
}

// Every kind has its own flag and belongs to one clear group.
void test_event_log_groups_cover_every_kind()
{
  EventLog log;
  for (unsigned k = 0; k < static_cast<unsigned>(Event::Count); ++k)
  {
    TEST_ASSERT_TRUE(log.first(static_cast<Event>(k)));
  }
  log.clear_refusals();
  log.clear_drops();
  for (unsigned k = 0; k < static_cast<unsigned>(Event::Count); ++k)
  {
    TEST_ASSERT_TRUE(log.first(static_cast<Event>(k)));
  }
}

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_table_add_up_to_the_cap);
  RUN_TEST(test_table_refuses_bad_and_duplicate_fd);
  RUN_TEST(test_table_remove_frees_the_place);
  RUN_TEST(test_table_add_sets_the_times);
  RUN_TEST(test_table_seen);
  RUN_TEST(test_table_without_places);
  RUN_TEST(test_handshake_verdicts);
  RUN_TEST(test_close_codes);
  RUN_TEST(test_origin_rule);
  RUN_TEST(test_liveness_ping_and_timeout);
  RUN_TEST(test_liveness_wraps);
  RUN_TEST(test_push_due);
  RUN_TEST(test_client_frames);
  RUN_TEST(test_frame_header_lengths);
  RUN_TEST(test_frame_header_control_opcodes);
  RUN_TEST(test_cap_fits);
  RUN_TEST(test_event_log_once_per_kind);
  RUN_TEST(test_event_log_groups_cover_every_kind);
  return UNITY_END();
}
