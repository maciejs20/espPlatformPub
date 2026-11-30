// Tests of lib/net/net_socket_budget: worst-case socket sum of the LITE plan (KC868-A8, operator 2026-10-15: 11 sockets
// with logging off, 12 with logging on, Modbus TCP reserve 4, total 16) and of the PSRAM boards on the 48-socket SDK
// (Z-877: total 47), the web client limit during the TFTP window, the TFTP open condition and the telnet listener rule.
// Run: pio test -e native -f native/net/test_socket_budget

#include <unity.h>

#include "socket_budget.h"

namespace
{
// The LITE plan (KC868-A8; same numbers as cfg:: in app_config.h on that board).
constexpr socket_budget::Plan kPlan{2, 3, 2, 1, 1, 1, 1, 1, 3, 4};
constexpr socket_budget::Plan kNoModbus{2, 3, 2, 1, 1, 1, 1, 1, 3, 0};
// The plan of the PSRAM boards on the 48-socket SDK (Z-877, 0.5.49): web 2 + 6 (5 in the TFTP window), TCP 2001
// listener + 30, Modbus TCP 4.
constexpr socket_budget::Plan kPlan48{2, 6, 5, 1, 1, 1, 1, 1, 31, 4};
} // namespace

// A product with no shell, no reserve and a socket of its own for the portal client.
constexpr socket_budget::Plan kOwnPortal{2, 6, 5, 1, 0, 0, 0, 0, 3, 0, 1};

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Without Modbus: 11 sockets with logging off, 12 with logging on; the TFTP window adds none (it borrows a web one).
void test_steady_use_without_modbus()
{
  TEST_ASSERT_EQUAL_UINT(11u, socket_budget::worst_case(kNoModbus, false, false));
  TEST_ASSERT_EQUAL_UINT(12u, socket_budget::worst_case(kNoModbus, true, false));
  TEST_ASSERT_EQUAL_UINT(11u, socket_budget::worst_case(kNoModbus, false, true));
  TEST_ASSERT_EQUAL_UINT(12u, socket_budget::worst_case(kNoModbus, true, true));
}

// With the Modbus reserve the worst case is exactly 16 and fits; one socket more does not.
void test_worst_case_fits_16()
{
  TEST_ASSERT_EQUAL_UINT(16u, socket_budget::worst_case_all(kPlan));
  TEST_ASSERT_TRUE(socket_budget::fits(kPlan, 16));
  TEST_ASSERT_FALSE(socket_budget::fits(kPlan, 15));
  socket_budget::Plan more = kPlan;
  more.reserve = 5;
  TEST_ASSERT_FALSE(socket_budget::fits(more, 16));
  more = kPlan;
  more.http_clients_tftp = 3;
  TEST_ASSERT_EQUAL_UINT(17u, socket_budget::worst_case(more, true, true));
  TEST_ASSERT_FALSE(socket_budget::fits(more, 16));
}

// PSRAM boards (Z-877): the worst case is 47 in every logging and TFTP state; it fits 48 and 47, not 46; one socket
// more fits 48 exactly, two more (49) do not.
void test_worst_case_fits_48()
{
  TEST_ASSERT_EQUAL_UINT(47u, socket_budget::worst_case_all(kPlan48));
  TEST_ASSERT_EQUAL_UINT(47u, socket_budget::worst_case(kPlan48, true, true));
  TEST_ASSERT_EQUAL_UINT(47u, socket_budget::worst_case(kPlan48, true, false));
  TEST_ASSERT_EQUAL_UINT(46u, socket_budget::worst_case(kPlan48, false, false));
  TEST_ASSERT_TRUE(socket_budget::fits(kPlan48, 48));
  TEST_ASSERT_TRUE(socket_budget::fits(kPlan48, 47));
  TEST_ASSERT_FALSE(socket_budget::fits(kPlan48, 46));
  socket_budget::Plan more = kPlan48;
  more.reserve = 5;
  TEST_ASSERT_EQUAL_UINT(48u, socket_budget::worst_case_all(more));
  TEST_ASSERT_TRUE(socket_budget::fits(more, 48));
  more.reserve = 6;
  TEST_ASSERT_EQUAL_UINT(49u, socket_budget::worst_case_all(more));
  TEST_ASSERT_FALSE(socket_budget::fits(more, 48));
}

// The TFTP window borrows its socket from the web clients: 6 -> 5, 3 -> 2, none left when it would take every one.
void test_http_clients_during_tftp()
{
  TEST_ASSERT_EQUAL_UINT8(5, socket_budget::http_clients_during_tftp(6, 1));
  TEST_ASSERT_EQUAL_UINT8(2, socket_budget::http_clients_during_tftp(3, 1));
  TEST_ASSERT_EQUAL_UINT8(1, socket_budget::http_clients_during_tftp(2, 1));
  TEST_ASSERT_EQUAL_UINT8(0, socket_budget::http_clients_during_tftp(1, 1));
  TEST_ASSERT_EQUAL_UINT8(0, socket_budget::http_clients_during_tftp(0, 1));
  TEST_ASSERT_EQUAL_UINT8(6, socket_budget::http_clients_during_tftp(6, 0));
}

// PSRAM boards: 6 web clients without the TFTP window and 5 with it.
void test_http_client_limit_48()
{
  TEST_ASSERT_EQUAL_UINT8(6, socket_budget::http_client_limit(kPlan48, false));
  TEST_ASSERT_EQUAL_UINT8(5, socket_budget::http_client_limit(kPlan48, true));
}

// The web server serves 3 clients without the TFTP window and 2 with it.
void test_http_client_limit()
{
  TEST_ASSERT_EQUAL_UINT8(3, socket_budget::http_client_limit(kPlan, false));
  TEST_ASSERT_EQUAL_UINT8(2, socket_budget::http_client_limit(kPlan, true));
}

// A new web session is kept up to the limit (counted with itself) and refused above it.
void test_http_session_allowed()
{
  TEST_ASSERT_TRUE(socket_budget::http_session_allowed(1, 2));
  TEST_ASSERT_TRUE(socket_budget::http_session_allowed(2, 2));
  TEST_ASSERT_FALSE(socket_budget::http_session_allowed(3, 2));
  TEST_ASSERT_TRUE(socket_budget::http_session_allowed(3, 3));
}

// Sessions to close: none at or below the limit, the excess above it.
void test_http_sessions_to_close()
{
  TEST_ASSERT_EQUAL_UINT8(0, socket_budget::http_sessions_to_close(0, 2));
  TEST_ASSERT_EQUAL_UINT8(0, socket_budget::http_sessions_to_close(2, 2));
  TEST_ASSERT_EQUAL_UINT8(1, socket_budget::http_sessions_to_close(3, 2));
  TEST_ASSERT_EQUAL_UINT8(0, socket_budget::http_sessions_to_close(3, 3));
}

// TFTP opens only in the window and only once the web server is within its TFTP limit.
void test_tftp_may_open()
{
  TEST_ASSERT_FALSE(socket_budget::tftp_may_open(false, 0, 2));
  TEST_ASSERT_TRUE(socket_budget::tftp_may_open(true, 0, 2));
  TEST_ASSERT_TRUE(socket_budget::tftp_may_open(true, 2, 2));
  TEST_ASSERT_FALSE(socket_budget::tftp_may_open(true, 3, 2));
}

// A telnet listener is open only while its service is on and no client is connected.
void test_telnet_listener_wanted()
{
  TEST_ASSERT_TRUE(socket_budget::telnet_listener_wanted(true, false));
  TEST_ASSERT_FALSE(socket_budget::telnet_listener_wanted(true, true));
  TEST_ASSERT_FALSE(socket_budget::telnet_listener_wanted(false, false));
  TEST_ASSERT_FALSE(socket_budget::telnet_listener_wanted(false, true));
}

// `sendto` borrows a free socket of the Modbus TCP reserve: allowed below the reserve, refused at it.
void test_shell_udp_allowed()
{
  TEST_ASSERT_TRUE(socket_budget::shell_udp_allowed(0, 4));
  TEST_ASSERT_TRUE(socket_budget::shell_udp_allowed(3, 4));
  TEST_ASSERT_FALSE(socket_budget::shell_udp_allowed(4, 4));
  TEST_ASSERT_FALSE(socket_budget::shell_udp_allowed(0, 0));
}

// The startupPortal client borrows a reserve socket while Modbus TCP and a port 24 `sendto` socket leave one free.
void test_portal_socket_allowed()
{
  TEST_ASSERT_TRUE(socket_budget::portal_socket_allowed(0, 0, 1, 4));
  TEST_ASSERT_TRUE(socket_budget::portal_socket_allowed(0, 1, 1, 4)); // the shell listener only: no extra
  TEST_ASSERT_TRUE(socket_budget::portal_socket_allowed(3, 1, 1, 4));
  TEST_ASSERT_FALSE(socket_budget::portal_socket_allowed(4, 0, 1, 4));
  TEST_ASSERT_TRUE(socket_budget::portal_socket_allowed(2, 2, 1, 4)); // sendto open: 2 + 1 < 4
  TEST_ASSERT_FALSE(socket_budget::portal_socket_allowed(3, 2, 1, 4)); // 3 + 1 = 4: none free
  TEST_ASSERT_FALSE(socket_budget::portal_socket_allowed(0, 0, 1, 0));
}


// Z-584: the new session takes the slot of the oldest idle other session; a busy one or the new one itself is never
// chosen; none left -> -1; the age is wrap-safe.
void test_lru_idle_session()
{
  using socket_budget::HttpSession;
  const HttpSession a[] = {{50, 1000, false}, {51, 400, false}, {52, 100, true}, {53, 50, false}};
  TEST_ASSERT_EQUAL_INT(51, socket_budget::lru_idle_session(a, 4, 53, 2000));
  TEST_ASSERT_EQUAL_INT(53, socket_budget::lru_idle_session(a, 4, 54, 2000));
  const HttpSession busy[] = {{50, 1000, true}, {51, 400, true}, {52, 0, false}};
  TEST_ASSERT_EQUAL_INT(-1, socket_budget::lru_idle_session(busy, 3, 52, 2000));
  TEST_ASSERT_EQUAL_INT(-1, socket_budget::lru_idle_session(nullptr, 0, 52, 2000));
  const HttpSession empty[] = {{-1, 0, false}, {60, 5, false}};
  TEST_ASSERT_EQUAL_INT(-1, socket_budget::lru_idle_session(empty, 2, 60, 10));
  // 4294967000 is older than 100 at now 200 (it was 496 ms before the wrap).
  const HttpSession wrap[] = {{70, 100, false}, {71, 4294967000u, false}};
  TEST_ASSERT_EQUAL_INT(71, socket_budget::lru_idle_session(wrap, 2, 99, 200));
  // A tie: the first one.
  const HttpSession tie[] = {{80, 10, false}, {81, 10, false}};
  TEST_ASSERT_EQUAL_INT(80, socket_budget::lru_idle_session(tie, 2, 99, 20));
}

// Status push (operator 2026-11-02): a WebSocket session is never the LRU choice, even when it is the oldest idle
// one; the next oldest plain session is taken, and with only WebSocket sessions left none is.
void test_lru_skips_websocket_sessions()
{
  using socket_budget::HttpSession;
  const HttpSession a[] = {{50, 10, false}, {51, 400, false}, {52, 100, false}, {53, 50, false}};
  const bool ws_oldest[] = {true, false, false, false};
  TEST_ASSERT_EQUAL_INT(52, socket_budget::lru_idle_session_of(a, ws_oldest, 4, 53, 2000));
  const bool ws_two[] = {true, false, true, false};
  TEST_ASSERT_EQUAL_INT(51, socket_budget::lru_idle_session_of(a, ws_two, 4, 53, 2000));
  const bool ws_all_but_new[] = {true, true, true, false};
  TEST_ASSERT_EQUAL_INT(-1, socket_budget::lru_idle_session_of(a, ws_all_but_new, 4, 53, 2000));
}

// Without WebSocket flags (nullptr or all false) the choice equals the plain LRU one.
void test_lru_of_without_websockets_equals_plain()
{
  using socket_budget::HttpSession;
  const HttpSession a[] = {{50, 1000, false}, {51, 400, false}, {52, 100, true}, {53, 50, false}};
  const bool none[] = {false, false, false, false};
  TEST_ASSERT_EQUAL_INT(51, socket_budget::lru_idle_session_of(a, nullptr, 4, 53, 2000));
  TEST_ASSERT_EQUAL_INT(51, socket_budget::lru_idle_session_of(a, none, 4, 53, 2000));
  TEST_ASSERT_EQUAL_INT(socket_budget::lru_idle_session(a, 4, 54, 2000),
                        socket_budget::lru_idle_session_of(a, none, 4, 54, 2000));
}

// Status push: a WebSocket session is never overdue, idle or busy, at and far above both limits; a plain one keeps
// the limits of session_overdue() (one below and at the idle limit).
void test_websocket_session_never_overdue()
{
  socket_budget::HttpSession s{5, 1000, false};
  TEST_ASSERT_FALSE(socket_budget::session_overdue(s, true, 1060, 60, 600));
  TEST_ASSERT_FALSE(socket_budget::session_overdue(s, true, 1000000, 60, 600));
  s.busy = true;
  TEST_ASSERT_FALSE(socket_budget::session_overdue(s, true, 1600, 60, 600));
  s.busy = false;
  TEST_ASSERT_FALSE(socket_budget::session_overdue(s, false, 1059, 60, 600));
  TEST_ASSERT_TRUE(socket_budget::session_overdue(s, false, 1060, 60, 600));
}

// Status push: the sessions closed for a smaller limit skip the WebSocket ones, keep the list order and stop at the
// excess; 0 excess, an empty list and only WebSocket sessions close none.
void test_sessions_to_trim_skip_websockets()
{
  const int fds[] = {50, 51, 52, 53};
  const int ws[] = {50, 52};
  int out[4] = {-1, -1, -1, -1};
  TEST_ASSERT_EQUAL_UINT(1u, socket_budget::sessions_to_trim(fds, 4, ws, 2, 1, out));
  TEST_ASSERT_EQUAL_INT(51, out[0]);
  TEST_ASSERT_EQUAL_UINT(2u, socket_budget::sessions_to_trim(fds, 4, ws, 2, 2, out));
  TEST_ASSERT_EQUAL_INT(51, out[0]);
  TEST_ASSERT_EQUAL_INT(53, out[1]);
  TEST_ASSERT_EQUAL_UINT(2u, socket_budget::sessions_to_trim(fds, 4, ws, 2, 3, out));
  TEST_ASSERT_EQUAL_UINT(0u, socket_budget::sessions_to_trim(fds, 4, ws, 2, 0, out));
  TEST_ASSERT_EQUAL_UINT(0u, socket_budget::sessions_to_trim(nullptr, 0, ws, 2, 2, out));
  const int all_ws[] = {50, 51, 52, 53};
  TEST_ASSERT_EQUAL_UINT(0u, socket_budget::sessions_to_trim(fds, 4, all_ws, 4, 2, out));
  TEST_ASSERT_EQUAL_UINT(3u, socket_budget::sessions_to_trim(fds, 4, nullptr, 0, 3, out));
  TEST_ASSERT_EQUAL_INT(50, out[0]);
  TEST_ASSERT_EQUAL_INT(52, out[2]);
}

// A session is overdue at its limit, not one below, by phase; a free entry never; across the clock wrap (Z-894).
void test_session_overdue_limits()
{
  socket_budget::HttpSession s{5, 1000, false};
  TEST_ASSERT_FALSE(socket_budget::session_overdue(s, 1059, 60, 600));
  TEST_ASSERT_TRUE(socket_budget::session_overdue(s, 1060, 60, 600));
  s.busy = true;
  TEST_ASSERT_FALSE(socket_budget::session_overdue(s, 1599, 60, 600));
  TEST_ASSERT_TRUE(socket_budget::session_overdue(s, 1600, 60, 600));
  s.busy = false;
  s.last_ms = 0xFFFFFFF0u;
  TEST_ASSERT_FALSE(socket_budget::session_overdue(s, 10, 60, 600));
  TEST_ASSERT_TRUE(socket_budget::session_overdue(s, 44, 60, 600));
  s.fd = -1;
  TEST_ASSERT_FALSE(socket_budget::session_overdue(s, 44, 60, 600));
}

// Only a body above the small limit makes a refusal shut the read side; a body at the limit is purged (Z-894).
void test_refuse_shuts_read_limit()
{
  TEST_ASSERT_FALSE(socket_budget::refuse_shuts_read(0, 4096));
  TEST_ASSERT_FALSE(socket_budget::refuse_shuts_read(4096, 4096));
  TEST_ASSERT_TRUE(socket_budget::refuse_shuts_read(4097, 4096));
}

// Runs the tests.
// The portal's own socket counts in the worst case; a plan that leaves the field out has none.
void test_own_portal_socket_counts_in_the_worst_case()
{
  TEST_ASSERT_EQUAL_UINT(13u, socket_budget::worst_case_all(kOwnPortal));
  socket_budget::Plan none = kOwnPortal;
  none.portal = 0;
  TEST_ASSERT_EQUAL_UINT(12u, socket_budget::worst_case_all(none));
  TEST_ASSERT_EQUAL_UINT8(0, kPlan48.portal);
}

// A socket of its own: allowed whatever the other counts say.
void test_portal_own_socket_always_allowed()
{
  TEST_ASSERT_TRUE(socket_budget::portal_socket_allowed(kOwnPortal, 0, 0));
  TEST_ASSERT_TRUE(socket_budget::portal_socket_allowed(kOwnPortal, 9, 9));
}

// No own socket: the borrowed rule with the plan's reserve and shell size, below, at and above the reserve.
void test_portal_borrows_under_the_plan()
{
  TEST_ASSERT_TRUE(socket_budget::portal_socket_allowed(kPlan48, 3, 1));
  TEST_ASSERT_FALSE(socket_budget::portal_socket_allowed(kPlan48, 4, 1));
  TEST_ASSERT_FALSE(socket_budget::portal_socket_allowed(kPlan48, 3, 2));
  TEST_ASSERT_TRUE(socket_budget::portal_socket_allowed(kPlan48, 2, 2));
}

// The plan has a way to a socket with a reserve or an own one; with neither the check fails.
void test_portal_socket_planned()
{
  TEST_ASSERT_TRUE(socket_budget::portal_socket_planned(kPlan48));
  TEST_ASSERT_TRUE(socket_budget::portal_socket_planned(kOwnPortal));
  socket_budget::Plan none = kOwnPortal;
  none.portal = 0;
  TEST_ASSERT_FALSE(socket_budget::portal_socket_planned(none));
}

// Equal names only: longer, shorter, other and empty ones differ.
void test_same_name()
{
  TEST_ASSERT_TRUE(socket_budget::same_name("Reserve", "Reserve"));
  TEST_ASSERT_TRUE(socket_budget::same_name("", ""));
  TEST_ASSERT_FALSE(socket_budget::same_name("Res", "Reserve"));
  TEST_ASSERT_FALSE(socket_budget::same_name("Reserve", "Res"));
  TEST_ASSERT_FALSE(socket_budget::same_name("Reservf", "Reserve"));
  TEST_ASSERT_FALSE(socket_budget::same_name("", "Reserve"));
}

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_session_overdue_limits);
  RUN_TEST(test_refuse_shuts_read_limit);
  RUN_TEST(test_steady_use_without_modbus);
  RUN_TEST(test_worst_case_fits_16);
  RUN_TEST(test_worst_case_fits_48);
  RUN_TEST(test_http_clients_during_tftp);
  RUN_TEST(test_http_client_limit_48);
  RUN_TEST(test_http_client_limit);
  RUN_TEST(test_http_session_allowed);
  RUN_TEST(test_http_sessions_to_close);
  RUN_TEST(test_lru_idle_session);
  RUN_TEST(test_lru_skips_websocket_sessions);
  RUN_TEST(test_lru_of_without_websockets_equals_plain);
  RUN_TEST(test_websocket_session_never_overdue);
  RUN_TEST(test_sessions_to_trim_skip_websockets);
  RUN_TEST(test_tftp_may_open);
  RUN_TEST(test_telnet_listener_wanted);
  RUN_TEST(test_shell_udp_allowed);
  RUN_TEST(test_portal_socket_allowed);
  RUN_TEST(test_own_portal_socket_counts_in_the_worst_case);
  RUN_TEST(test_portal_own_socket_always_allowed);
  RUN_TEST(test_portal_borrows_under_the_plan);
  RUN_TEST(test_portal_socket_planned);
  RUN_TEST(test_same_name);
  return UNITY_END();
}
