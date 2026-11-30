// Tests of lib/net/net_ap_log: reason texts, outcome, line formats and the Collapser of the AP client log.
// Run: pio test -e native -f native/net/test_net_ap_log

#include <unity.h>

#include <cstring>

#include "net_ap_log.h"

using namespace ap_log;

namespace
{

constexpr uint32_t kW = kRepeatWindowMs;

// Returns an event of `kind` from the client whose last MAC byte is `last`.
Event ev(Kind kind, uint8_t last, uint16_t reason = 0)
{
  Event e;
  e.kind = kind;
  const uint8_t mac[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, last};
  std::memcpy(e.mac, mac, sizeof mac);
  e.aid = 1;
  e.reason = reason;
  return e;
}

// Returns the formatted text of line `i` of `ls`.
const char *text(const Lines &ls, uint8_t i)
{
  static char buf[kLineCap];
  format_line(ls.items[i], buf, sizeof buf);
  return buf;
}

// Returns the formatted text of a single line.
const char *line_text(const Event &e, uint16_t repeats = 0, uint32_t span = 0)
{
  Line l;
  l.event = e;
  l.repeats = repeats;
  l.span_ms = span;
  static char buf[kLineCap];
  format_line(l, buf, sizeof buf);
  return buf;
}

} // namespace

// Unity hook: nothing to set up (every test builds its own Collapser).
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// Known reason codes give their exact text.
void test_reason_text_known()
{
  TEST_ASSERT_EQUAL_STRING("authentication expired", reason_text(2));
  TEST_ASSERT_EQUAL_STRING("client left", reason_text(8));
  TEST_ASSERT_EQUAL_STRING("4-way handshake timeout, wrong password?", reason_text(15));
  TEST_ASSERT_EQUAL_STRING("handshake timeout, wrong password?", reason_text(204));
}

// Unknown codes give "unknown reason".
void test_reason_text_unknown()
{
  TEST_ASSERT_EQUAL_STRING("unknown reason", reason_text(0));
  TEST_ASSERT_EQUAL_STRING("unknown reason", reason_text(99));
  TEST_ASSERT_EQUAL_STRING("unknown reason", reason_text(65535));
}

// Every reason text fits kReasonTextMax with its NUL.
void test_reason_text_fits()
{
  for (uint16_t r = 0; r <= 300; ++r)
  {
    TEST_ASSERT_TRUE(std::strlen(reason_text(r)) < kReasonTextMax);
  }
}

// 3, 8, 36 are leave reasons; 2 and 15 are not.
void test_leave_reasons()
{
  TEST_ASSERT_TRUE(is_leave_reason(3));
  TEST_ASSERT_TRUE(is_leave_reason(8));
  TEST_ASSERT_TRUE(is_leave_reason(36));
  TEST_ASSERT_FALSE(is_leave_reason(2));
  TEST_ASSERT_FALSE(is_leave_reason(15));
}

// Outcome per kind and reason.
void test_outcome_per_kind()
{
  TEST_ASSERT_TRUE(outcome(ev(Kind::Connected, 1)) == Outcome::Ok);
  TEST_ASSERT_TRUE(outcome(ev(Kind::IpAssigned, 1)) == Outcome::Ok);
  TEST_ASSERT_TRUE(outcome(ev(Kind::Disconnected, 1, 8)) == Outcome::Ok);
  TEST_ASSERT_TRUE(outcome(ev(Kind::Disconnected, 1, 15)) == Outcome::Failed);
  TEST_ASSERT_TRUE(outcome(ev(Kind::WrongPassword, 1)) == Outcome::Failed);
}

// A line is a warning exactly when its event failed.
void test_is_warning()
{
  Line l;
  l.event = ev(Kind::WrongPassword, 1);
  TEST_ASSERT_TRUE(is_warning(l));
  l.event = ev(Kind::Connected, 1);
  TEST_ASSERT_FALSE(is_warning(l));
}

// Connected line.
void test_format_connected_exact()
{
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 connected (aid 1, RSSI ?)", line_text(ev(Kind::Connected, 1)));
}

// Address line.
void test_format_ip_exact()
{
  Event e = ev(Kind::IpAssigned, 1);
  const uint8_t ip[4] = {192, 168, 4, 2};
  std::memcpy(e.ip, ip, sizeof ip);
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 got IP 192.168.4.2 (RSSI ?)", line_text(e));
}

// Normal leave line.
void test_format_left_exact()
{
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 left (reason 8: client left, last RSSI ?)",
                           line_text(ev(Kind::Disconnected, 1, 8)));
}

// Failed disconnect line.
void test_format_dropped_exact()
{
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 dropped (reason 15: 4-way handshake timeout, wrong password?, "
                           "last RSSI ?)",
                           line_text(ev(Kind::Disconnected, 1, 15)));
}

// Wrong password line.
void test_format_wrong_password_exact()
{
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 rejected: wrong password (last RSSI ?)",
                           line_text(ev(Kind::WrongPassword, 1)));
}

// Summary tail.
void test_format_summary_exact()
{
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 rejected: wrong password (last RSSI ?) (+5 repeats in 42 s)",
                           line_text(ev(Kind::WrongPassword, 1), 5, 42999));
}

// A buffer below kLineCap is refused and left empty.
void test_format_cap_too_small()
{
  char buf[kLineCap - 1];
  buf[0] = 'x';
  Line l;
  l.event = ev(Kind::Connected, 1);
  TEST_ASSERT_FALSE(format_line(l, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("", buf);
}

// The longest line fits kLineCap without truncation.
void test_format_longest_fits()
{
  Event e = ev(Kind::Disconnected, 1, 15);
  e.rssi = -128;
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 dropped (reason 15: 4-way handshake timeout, wrong password?, "
                           "last RSSI -128 dBm) (+65535 repeats in 4294967 s)",
                           line_text(e, 65535, 0xFFFFFFFFU));
}

// The first event of a run is logged at once.
void test_first_event_logged_at_once()
{
  Collapser c;
  const Lines ls = c.on_event(ev(Kind::WrongPassword, 1), 100);
  TEST_ASSERT_EQUAL_UINT8(1, ls.count);
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 rejected: wrong password (last RSSI ?)", text(ls, 0));
}

// A repeat within the window gives no line.
void test_repeat_in_window_suppressed()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0);
  TEST_ASSERT_EQUAL_UINT8(0, c.on_event(ev(Kind::WrongPassword, 1), 5000).count);
}

// A tick before the window ends gives nothing.
void test_tick_before_window_nothing()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0);
  c.on_event(ev(Kind::WrongPassword, 1), 5000);
  TEST_ASSERT_EQUAL_UINT8(0, c.on_tick(kW - 1).count);
}

// A tick at the window end gives the summary.
void test_tick_at_window_emits_summary()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0);
  c.on_event(ev(Kind::WrongPassword, 1), 5000);
  c.on_event(ev(Kind::WrongPassword, 1), 10000);
  const Lines ls = c.on_tick(kW);
  TEST_ASSERT_EQUAL_UINT8(1, ls.count);
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 rejected: wrong password (last RSSI ?)"
                           " (+2 repeats in 10 s)", text(ls, 0));
}

// A quiet window frees the slot: the next equal event is logged again.
void test_tick_quiet_window_frees_slot()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0);
  TEST_ASSERT_EQUAL_UINT8(0, c.on_tick(kW).count);
  TEST_ASSERT_EQUAL_UINT8(1, c.on_event(ev(Kind::WrongPassword, 1), kW + 1).count);
}

// After a summary the run goes on: repeats in the next window are collapsed again.
void test_summary_continues_run()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0);
  c.on_event(ev(Kind::WrongPassword, 1), 1000);
  c.on_tick(kW);
  TEST_ASSERT_EQUAL_UINT8(0, c.on_event(ev(Kind::WrongPassword, 1), kW + 1000).count);
  const Lines ls = c.on_tick(2 * kW);
  TEST_ASSERT_EQUAL_UINT8(1, ls.count);
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 rejected: wrong password (last RSSI ?)"
                           " (+1 repeats in 1 s)", text(ls, 0));
}

// 3x wrong password then a connect: the summary, then the connect line.
void test_outcome_change_flushes_summary()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0);
  c.on_event(ev(Kind::WrongPassword, 1), 3000);
  c.on_event(ev(Kind::WrongPassword, 1), 6000);
  const Lines ls = c.on_event(ev(Kind::Connected, 1), 9000);
  TEST_ASSERT_EQUAL_UINT8(2, ls.count);
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 rejected: wrong password (last RSSI ?)"
                           " (+2 repeats in 6 s)", text(ls, 0));
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 connected (aid 1, RSSI ?)", text(ls, 1));
}

// Alternating failures of one client collapse in their own runs.
void test_alternating_failures_collapse()
{
  Collapser c;
  TEST_ASSERT_EQUAL_UINT8(1, c.on_event(ev(Kind::WrongPassword, 1), 0).count);
  TEST_ASSERT_EQUAL_UINT8(1, c.on_event(ev(Kind::Disconnected, 1, 15), 100).count);
  for (uint32_t t = 3000; t < 30000; t += 3000)
  {
    TEST_ASSERT_EQUAL_UINT8(0, c.on_event(ev(Kind::WrongPassword, 1), t).count);
    TEST_ASSERT_EQUAL_UINT8(0, c.on_event(ev(Kind::Disconnected, 1, 15), t + 100).count);
  }
}

// Another client has its own run.
void test_other_mac_independent()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0);
  const Lines ls = c.on_event(ev(Kind::WrongPassword, 2), 10);
  TEST_ASSERT_EQUAL_UINT8(1, ls.count);
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:02 rejected: wrong password (last RSSI ?)", text(ls, 0));
}

// A different address is not a repeat.
void test_different_ip_not_repeat()
{
  Collapser c;
  Event a = ev(Kind::IpAssigned, 1);
  a.ip[3] = 2;
  Event b = a;
  b.ip[3] = 3;
  c.on_event(a, 0);
  TEST_ASSERT_EQUAL_UINT8(1, c.on_event(b, 10).count);
}

// With every slot used the least recent one is evicted (its summary first).
void test_eviction_least_recent()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 0), 0);
  c.on_event(ev(Kind::WrongPassword, 0), 1000);
  for (uint8_t i = 1; i < kSlots; ++i)
  {
    c.on_event(ev(Kind::WrongPassword, i), 2000U + i);
  }
  const Lines ls = c.on_event(ev(Kind::WrongPassword, kSlots), 3000);
  TEST_ASSERT_EQUAL_UINT8(2, ls.count);
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:00 rejected: wrong password (last RSSI ?)"
                           " (+1 repeats in 1 s)", text(ls, 0));
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:08 rejected: wrong password (last RSSI ?)", text(ls, 1));
  // Client 1 (next least recent) is still followed: its repeat is suppressed.
  TEST_ASSERT_EQUAL_UINT8(0, c.on_event(ev(Kind::WrongPassword, 1), 3100).count);
}

// Flush gives the summaries and clears every slot.
void test_flush_emits_and_clears()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0);
  c.on_event(ev(Kind::WrongPassword, 1), 2000);
  c.on_event(ev(Kind::Connected, 2), 2000);
  const Lines ls = c.flush();
  TEST_ASSERT_EQUAL_UINT8(1, ls.count);
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 rejected: wrong password (last RSSI ?)"
                           " (+1 repeats in 2 s)", text(ls, 0));
  TEST_ASSERT_EQUAL_UINT8(0, c.flush().count);
  TEST_ASSERT_EQUAL_UINT8(1, c.on_event(ev(Kind::Connected, 2), 2100).count);
}

// The window works across a millis wrap.
void test_millis_wrap()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0xFFFFFFF0U);
  TEST_ASSERT_EQUAL_UINT8(0, c.on_event(ev(Kind::WrongPassword, 1), 0x10U).count);
  TEST_ASSERT_EQUAL_UINT8(0, c.on_tick(0xFFFFFFF0U + kW - 1).count);
  const Lines ls = c.on_tick(0xFFFFFFF0U + kW);
  TEST_ASSERT_EQUAL_UINT8(1, ls.count);
  TEST_ASSERT_EQUAL_UINT16(1, ls.items[0].repeats);
  TEST_ASSERT_EQUAL_UINT32(0x20U, ls.items[0].span_ms);
}

// The repeat count saturates at 65535.
void test_repeats_saturate()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0);
  for (uint32_t i = 0; i < 70000; ++i)
  {
    c.on_event(ev(Kind::WrongPassword, 1), 1);
  }
  const Lines ls = c.flush();
  TEST_ASSERT_EQUAL_UINT8(1, ls.count);
  TEST_ASSERT_EQUAL_UINT16(65535, ls.items[0].repeats);
}

// The window passed without a tick: the summary, and the run goes on with this event counted.
void test_same_key_window_passed_without_tick()
{
  Collapser c;
  c.on_event(ev(Kind::WrongPassword, 1), 0);
  c.on_event(ev(Kind::WrongPassword, 1), 4000);
  Lines ls = c.on_event(ev(Kind::WrongPassword, 1), kW + 5000);
  TEST_ASSERT_EQUAL_UINT8(1, ls.count);
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 rejected: wrong password (last RSSI ?)"
                           " (+1 repeats in 4 s)", text(ls, 0));
  ls = c.flush();
  TEST_ASSERT_EQUAL_UINT8(1, ls.count);
  TEST_ASSERT_EQUAL_UINT16(1, ls.items[0].repeats);
  // Without repeats a passed window starts a new run: the event is logged again.
  Collapser d;
  d.on_event(ev(Kind::WrongPassword, 1), 0);
  TEST_ASSERT_EQUAL_UINT8(1, d.on_event(ev(Kind::WrongPassword, 1), kW).count);
}

// Known signal: the current reading on connect and address, the last one on drop and wrong password.
void test_format_rssi_known()
{
  Event e = ev(Kind::Connected, 1);
  e.rssi = -48;
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 connected (aid 1, RSSI -48 dBm)", line_text(e));
  e = ev(Kind::IpAssigned, 1);
  const uint8_t ip[4] = {192, 168, 4, 2};
  std::memcpy(e.ip, ip, sizeof ip);
  e.rssi = -5;
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 got IP 192.168.4.2 (RSSI -5 dBm)", line_text(e));
  e = ev(Kind::Disconnected, 1, 2);
  e.rssi = -71;
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 dropped (reason 2: authentication expired, last RSSI -71 dBm)",
                           line_text(e));
  e = ev(Kind::WrongPassword, 1);
  e.rssi = -90;
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 rejected: wrong password (last RSSI -90 dBm)", line_text(e));
}

// A summary shows the signal of the run's first event, the rest of the line unchanged.
void test_summary_rssi_of_first_event()
{
  Collapser c;
  Event first = ev(Kind::WrongPassword, 1);
  first.rssi = -60;
  Event later = first;
  later.rssi = -75;
  c.on_event(first, 0);
  TEST_ASSERT_EQUAL_UINT8(0, c.on_event(later, 1000).count);
  const Lines ls = c.flush();
  TEST_ASSERT_EQUAL_UINT8(1, ls.count);
  TEST_ASSERT_EQUAL_STRING("AP client AA:BB:CC:DD:EE:01 rejected: wrong password (last RSSI -60 dBm)"
                           " (+1 repeats in 1 s)",
                           text(ls, 0));
}

// The table keeps the last reading per MAC, ignores "unknown", and clear() forgets everything.
void test_rssi_table_last_value()
{
  RssiTable t;
  const uint8_t a[6] = {1, 2, 3, 4, 5, 6};
  const uint8_t b[6] = {1, 2, 3, 4, 5, 7};
  TEST_ASSERT_EQUAL_INT8(kRssiUnknown, t.get(a));
  t.put(a, -48);
  t.put(b, -60);
  t.put(a, -71);
  t.put(a, kRssiUnknown);
  TEST_ASSERT_EQUAL_INT8(-71, t.get(a));
  TEST_ASSERT_EQUAL_INT8(-60, t.get(b));
  t.clear();
  TEST_ASSERT_EQUAL_INT8(kRssiUnknown, t.get(a));
  TEST_ASSERT_EQUAL_INT8(kRssiUnknown, t.get(b));
}

// A full table replaces the oldest written entry.
void test_rssi_table_replaces_oldest()
{
  RssiTable t;
  uint8_t mac[6] = {9, 9, 9, 9, 9, 0};
  for (uint8_t i = 0; i < kSlots; ++i)
  {
    mac[5] = i;
    t.put(mac, static_cast<int8_t>(-40 - i));
  }
  mac[5] = 0;
  t.put(mac, -30); // client 0 written again: client 1 is now the oldest
  mac[5] = 100;
  t.put(mac, -99);
  TEST_ASSERT_EQUAL_INT8(-99, t.get(mac));
  mac[5] = 1;
  TEST_ASSERT_EQUAL_INT8(kRssiUnknown, t.get(mac));
  mac[5] = 0;
  TEST_ASSERT_EQUAL_INT8(-30, t.get(mac));
  mac[5] = 2;
  TEST_ASSERT_EQUAL_INT8(-42, t.get(mac));
}

// Two clients: the header and one entry per client.
void test_stats_line_two_clients()
{
  ap_log::Stats st;
  st.clients = 2;
  st.channel = 6;
  st.ps = "none";
  st.heap_free = 61234;
  st.heap_largest = 31744;
  ap_log::StatsClient c[2];
  c[0].mac[0] = 0xAA;
  c[0].mac[5] = 0x01;
  c[0].rssi = -48;
  c[1].mac[5] = 0xFF;
  c[1].rssi = -71;
  char out[ap_log::kStatsCap];
  TEST_ASSERT_TRUE(ap_log::format_stats(st, c, 2, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("AP stats: 2 clients, ch 6, PS none, internal heap 61234 B (largest 31744 B); "
                           "AA:00:00:00:00:01 -48 dBm; 00:00:00:00:00:FF -71 dBm",
                           out);
}

// An unknown RSSI is written as "?".
void test_stats_line_unknown_rssi()
{
  ap_log::Stats st;
  st.clients = 1;
  st.channel = 11;
  st.ps = "min-modem";
  st.heap_free = 1;
  st.heap_largest = 1;
  ap_log::StatsClient c;
  char out[ap_log::kStatsCap];
  TEST_ASSERT_TRUE(ap_log::format_stats(st, &c, 1, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("AP stats: 1 clients, ch 11, PS min-modem, internal heap 1 B (largest 1 B); "
                           "00:00:00:00:00:00 ? dBm",
                           out);
}

// The longest values with ten clients fit the cap; clients that do not fit end as " +<k>"; a short buffer is refused.
void test_stats_line_longest_fits()
{
  ap_log::Stats st;
  st.clients = 255;
  st.channel = 255;
  st.ps = "max-modem";
  st.heap_free = UINT32_MAX;
  st.heap_largest = UINT32_MAX;
  ap_log::StatsClient c[10];
  for (ap_log::StatsClient &x : c)
  {
    x.rssi = -128;
  }
  char out[ap_log::kStatsCap];
  TEST_ASSERT_TRUE(ap_log::format_stats(st, c, 10, out, sizeof out));
  TEST_ASSERT_TRUE(std::strlen(out) < ap_log::kStatsCap);
  TEST_ASSERT_EQUAL_STRING(" +7", out + std::strlen(out) - 3);
  char small[ap_log::kStatsCap - 1];
  TEST_ASSERT_FALSE(ap_log::format_stats(st, c, 10, small, sizeof small));
  TEST_ASSERT_EQUAL_STRING("", small);
}

// Runs every test of this file.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_reason_text_known);
  RUN_TEST(test_reason_text_unknown);
  RUN_TEST(test_reason_text_fits);
  RUN_TEST(test_leave_reasons);
  RUN_TEST(test_outcome_per_kind);
  RUN_TEST(test_is_warning);
  RUN_TEST(test_format_connected_exact);
  RUN_TEST(test_format_ip_exact);
  RUN_TEST(test_format_left_exact);
  RUN_TEST(test_format_dropped_exact);
  RUN_TEST(test_format_wrong_password_exact);
  RUN_TEST(test_format_summary_exact);
  RUN_TEST(test_format_cap_too_small);
  RUN_TEST(test_format_longest_fits);
  RUN_TEST(test_first_event_logged_at_once);
  RUN_TEST(test_repeat_in_window_suppressed);
  RUN_TEST(test_tick_before_window_nothing);
  RUN_TEST(test_tick_at_window_emits_summary);
  RUN_TEST(test_tick_quiet_window_frees_slot);
  RUN_TEST(test_summary_continues_run);
  RUN_TEST(test_outcome_change_flushes_summary);
  RUN_TEST(test_alternating_failures_collapse);
  RUN_TEST(test_other_mac_independent);
  RUN_TEST(test_different_ip_not_repeat);
  RUN_TEST(test_eviction_least_recent);
  RUN_TEST(test_flush_emits_and_clears);
  RUN_TEST(test_millis_wrap);
  RUN_TEST(test_repeats_saturate);
  RUN_TEST(test_same_key_window_passed_without_tick);
  RUN_TEST(test_format_rssi_known);
  RUN_TEST(test_summary_rssi_of_first_event);
  RUN_TEST(test_rssi_table_last_value);
  RUN_TEST(test_rssi_table_replaces_oldest);
  RUN_TEST(test_stats_line_two_clients);
  RUN_TEST(test_stats_line_unknown_rssi);
  RUN_TEST(test_stats_line_longest_fits);
  return UNITY_END();
}
