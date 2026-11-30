// Tests of lib/web/web_ap_diag: exact web lines of configuration-AP clients and the per-client line budget.
// Run: pio test -e native -f native/web/test_web_ap_diag

#include <unity.h>

#include <cstring>
#include <string>

#include "web_ap_diag.h"

using namespace ap_diag;

namespace
{

constexpr std::uint8_t kIp2[4] = {192, 168, 4, 2};
char s_buf[kLineCap];

// Returns a client address 192.168.4.<last>.
Peer peer(std::uint8_t last, std::uint16_t port)
{
  Peer p;
  const std::uint8_t ip[4] = {192, 168, 4, last};
  std::memcpy(p.ip, ip, sizeof ip);
  p.port = port;
  return p;
}

// Returns the address bytes 192.168.4.<last> in a static array slot `slot` (0-7).
const std::uint8_t (&ip_of(std::uint8_t last, int slot))[4]
{
  static std::uint8_t ips[8][4];
  const std::uint8_t ip[4] = {192, 168, 4, last};
  std::memcpy(ips[slot], ip, sizeof ip);
  return ips[slot];
}

// Formats a request line of 192.168.4.2 with `path` and `host`.
const char *request(const char *path, const char *host, captive::HostVerdict v)
{
  format_request(kIp2, "GET", path, std::strlen(path), host, v, s_buf, sizeof s_buf);
  return s_buf;
}

} // namespace

// Unity hook: clears the line buffer.
void setUp()
{
  s_buf[0] = '\0';
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// The connect line.
void test_connected_line()
{
  TEST_ASSERT_TRUE(format_connected(peer(2, 51234), 54, 1, 6, s_buf, sizeof s_buf));
  TEST_ASSERT_EQUAL_STRING("AP web: 192.168.4.2:51234 connected (fd 54, clients 1 of 6)", s_buf);
}

// The refusal line.
void test_refused_line()
{
  TEST_ASSERT_TRUE(format_refused(peer(2, 51234), 6, s_buf, sizeof s_buf));
  TEST_ASSERT_EQUAL_STRING("AP web: 192.168.4.2:51234 refused: no free web session (limit 6)", s_buf);
}

// The request line with each verdict.
void test_request_line_verdicts()
{
  TEST_ASSERT_EQUAL_STRING("AP web: 192.168.4.2 GET /hotspot-detect.html host captive.apple.com -> redirect",
                           request("/hotspot-detect.html", "captive.apple.com", captive::HostVerdict::Redirect));
  TEST_ASSERT_EQUAL_STRING("AP web: 192.168.4.2 GET / host 192.168.4.1 -> allow",
                           request("/", "192.168.4.1", captive::HostVerdict::Allow));
  TEST_ASSERT_EQUAL_STRING("AP web: 192.168.4.2 GET / host evil.example -> refuse",
                           request("/", "evil.example", captive::HostVerdict::Refuse));
}

// A missing Host shows as "-".
void test_request_line_no_host()
{
  TEST_ASSERT_EQUAL_STRING("AP web: 192.168.4.2 GET / host - -> refuse",
                           request("/", nullptr, captive::HostVerdict::Refuse));
}

// The path length given by the caller is honoured (the query is not part of it).
void test_request_path_len_excludes_query()
{
  const char *uri = "/x?token=1";
  format_request(kIp2, "POST", uri, 2, "a", captive::HostVerdict::Allow, s_buf, sizeof s_buf);
  TEST_ASSERT_EQUAL_STRING("AP web: 192.168.4.2 POST /x host a -> allow", s_buf);
}

// Path and host are cut at 64 characters; 63 and 64 stay whole.
void test_request_truncation()
{
  const std::string p63 = "/" + std::string(62, 'p');
  const std::string p64 = "/" + std::string(63, 'p');
  const std::string p65 = "/" + std::string(64, 'p');
  const std::string h64(64, 'h');
  const std::string h65(65, 'h');
  const std::string tail = " host a -> allow";
  TEST_ASSERT_EQUAL_STRING(("AP web: 192.168.4.2 GET " + p63 + tail).c_str(),
                           request(p63.c_str(), "a", captive::HostVerdict::Allow));
  TEST_ASSERT_EQUAL_STRING(("AP web: 192.168.4.2 GET " + p64 + tail).c_str(),
                           request(p64.c_str(), "a", captive::HostVerdict::Allow));
  TEST_ASSERT_EQUAL_STRING(("AP web: 192.168.4.2 GET " + p64 + tail).c_str(),
                           request(p65.c_str(), "a", captive::HostVerdict::Allow));
  TEST_ASSERT_EQUAL_STRING(("AP web: 192.168.4.2 GET / host " + h64 + " -> allow").c_str(),
                           request("/", h64.c_str(), captive::HostVerdict::Allow));
  TEST_ASSERT_EQUAL_STRING(("AP web: 192.168.4.2 GET / host " + h64 + " -> allow").c_str(),
                           request("/", h65.c_str(), captive::HostVerdict::Allow));
}

// The longest request line (longest method, full path and host, longest verdict) fits kLineCap.
void test_request_longest_fits()
{
  const std::uint8_t ip[4] = {255, 255, 255, 255};
  const std::string p(80, 'p');
  const std::string h(80, 'h');
  TEST_ASSERT_TRUE(format_request(ip, "UNSUBSCRIBE", p.c_str(), p.size(), h.c_str(), captive::HostVerdict::Redirect,
                                  s_buf, sizeof s_buf));
}

// The suppression line.
void test_suppressed_line()
{
  TEST_ASSERT_TRUE(format_suppressed(kIp2, s_buf, sizeof s_buf));
  TEST_ASSERT_EQUAL_STRING("AP web: 192.168.4.2 further lines suppressed until the AP restarts", s_buf);
}

// A too small buffer gives false and an empty text, for every formatter.
void test_too_small_buffer()
{
  char small[10] = "x";
  TEST_ASSERT_FALSE(format_connected(peer(2, 1), 1, 1, 6, small, sizeof small));
  TEST_ASSERT_EQUAL_STRING("", small);
  TEST_ASSERT_FALSE(format_refused(peer(2, 1), 6, small, sizeof small));
  TEST_ASSERT_EQUAL_STRING("", small);
  TEST_ASSERT_FALSE(format_request(kIp2, "GET", "/", 1, "a", captive::HostVerdict::Allow, small, sizeof small));
  TEST_ASSERT_EQUAL_STRING("", small);
  TEST_ASSERT_FALSE(format_suppressed(kIp2, small, sizeof small));
  TEST_ASSERT_EQUAL_STRING("", small);
  TEST_ASSERT_FALSE(format_suppressed(kIp2, nullptr, 0));
}

// Below and at the budget lines are logged, the first above gives the suppression line, the rest are dropped.
void test_budget_boundary()
{
  Budget b;
  b.sync_run(1);
  for (int i = 0; i < kApWebLinesPerClient; ++i)
  {
    TEST_ASSERT_EQUAL(Decision::Log, b.take(kIp2));
  }
  TEST_ASSERT_EQUAL(Decision::Suppressed, b.take(kIp2));
  TEST_ASSERT_EQUAL(Decision::Drop, b.take(kIp2));
  TEST_ASSERT_EQUAL(Decision::Drop, b.take(kIp2));
}

// Each client address has its own budget.
void test_budget_per_client()
{
  Budget b;
  b.sync_run(1);
  for (int i = 0; i < kApWebLinesPerClient; ++i)
  {
    b.take(kIp2);
  }
  TEST_ASSERT_EQUAL(Decision::Log, b.take(ip_of(3, 0)));
  TEST_ASSERT_EQUAL(Decision::Suppressed, b.take(kIp2));
}

// A fifth address replaces the oldest followed one, whose budget then starts anew; the others keep theirs.
void test_client_table_replaces_oldest()
{
  Budget b;
  b.sync_run(1);
  for (std::uint8_t c = 0; c < kClients; ++c)
  {
    for (int i = 0; i < kApWebLinesPerClient; ++i)
    {
      b.take(ip_of(static_cast<std::uint8_t>(10 + c), c));
    }
  }
  TEST_ASSERT_EQUAL(Decision::Log, b.take(ip_of(20, 4)));     // replaces .10
  TEST_ASSERT_EQUAL(Decision::Suppressed, b.take(ip_of(11, 5))); // .11 kept its count
  TEST_ASSERT_EQUAL(Decision::Log, b.take(ip_of(10, 6)));     // .10 anew, replaces .11
  TEST_ASSERT_EQUAL(Decision::Log, b.take(ip_of(11, 7)));     // .11 anew
}

// A new AP run resets every budget; the same run does not, also on the second call.
void test_reset_at_ap_start()
{
  Budget b;
  b.sync_run(3);
  for (int i = 0; i <= kApWebLinesPerClient; ++i)
  {
    b.take(kIp2);
  }
  b.sync_run(3);
  TEST_ASSERT_EQUAL(Decision::Drop, b.take(kIp2));
  b.sync_run(4);
  TEST_ASSERT_EQUAL(Decision::Log, b.take(kIp2));
  b.sync_run(4);
  TEST_ASSERT_EQUAL(Decision::Log, b.take(kIp2));
}

// The first sync of a fresh Budget with run 0 counts as a start too.
void test_first_sync_run_zero()
{
  Budget b;
  b.take(kIp2);
  b.sync_run(0);
  for (int i = 0; i < kApWebLinesPerClient; ++i)
  {
    TEST_ASSERT_EQUAL(Decision::Log, b.take(kIp2));
  }
  TEST_ASSERT_EQUAL(Decision::Suppressed, b.take(kIp2));
}

// Runs every test.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_connected_line);
  RUN_TEST(test_refused_line);
  RUN_TEST(test_request_line_verdicts);
  RUN_TEST(test_request_line_no_host);
  RUN_TEST(test_request_path_len_excludes_query);
  RUN_TEST(test_request_truncation);
  RUN_TEST(test_request_longest_fits);
  RUN_TEST(test_suppressed_line);
  RUN_TEST(test_too_small_buffer);
  RUN_TEST(test_budget_boundary);
  RUN_TEST(test_budget_per_client);
  RUN_TEST(test_client_table_replaces_oldest);
  RUN_TEST(test_reset_at_ap_start);
  RUN_TEST(test_first_sync_run_zero);
  return UNITY_END();
}
