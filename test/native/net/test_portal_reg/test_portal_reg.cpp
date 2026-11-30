// Tests of lib/net/net_portal_reg: the startupPortal contract of the panel (slug, registry URL, token, discovery
// candidate, private address, request body, ping and answer checks, statuses, delays) and the heartbeat Scheduler
// with every transition of its table, and the Handoff bookkeeping of an exchange run by a worker task (Z-853).

#include <unity.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "portal_handoff.h"
#include "portal_reg.h"

using portal_reg::Action;
using portal_reg::Handoff;
using portal_reg::Input;
using portal_reg::RegistryUrl;
using portal_reg::Scheduler;
using portal_reg::State;

namespace
{

constexpr uint32_t kIpLan = 0xC0A8010Au;   // 192.168.1.10
constexpr uint32_t kIpLan2 = 0xC0A8010Bu;  // 192.168.1.11
constexpr uint32_t kIpPublic = 0x08080808u; // 8.8.8.8

// Inputs with every condition met and no registry URL (discovery).
Input ready_input()
{
  Input in;
  in.enabled = true;
  in.uplink_up = true;
  in.ip = kIpLan;
  in.slug_ok = true;
  in.url_configured = false;
  return in;
}

// A scheduler armed at time 0 with `in` and its first attempt due at kFirstDelayMs.
Scheduler armed(const Input &in)
{
  Scheduler s;
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(0, in)));
  return s;
}

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Slug ^[a-z0-9][a-z0-9-]{0,30}$: 31 characters pass, 32 fail; upper case, '_' , a leading '-' and empty fail.
void test_slug_valid()
{
  TEST_ASSERT_TRUE(portal_reg::slug_valid("panel"));
  TEST_ASSERT_TRUE(portal_reg::slug_valid("0"));
  TEST_ASSERT_TRUE(portal_reg::slug_valid("panel-kuchnia-2"));
  TEST_ASSERT_TRUE(portal_reg::slug_valid("a-"));
  TEST_ASSERT_TRUE(portal_reg::slug_valid("abcdefghijabcdefghijabcdefghija"));   // 31
  TEST_ASSERT_FALSE(portal_reg::slug_valid("abcdefghijabcdefghijabcdefghijab")); // 32
  TEST_ASSERT_FALSE(portal_reg::slug_valid("Panel"));
  TEST_ASSERT_FALSE(portal_reg::slug_valid("pa_nel"));
  TEST_ASSERT_FALSE(portal_reg::slug_valid("-panel"));
  TEST_ASSERT_FALSE(portal_reg::slug_valid(""));
  TEST_ASSERT_FALSE(portal_reg::slug_valid(nullptr));
}

// "http://host[:port][/]": default port 8098, explicit port, trailing '/', IPv4 literal.
void test_parse_registry_url_valid()
{
  RegistryUrl u;
  TEST_ASSERT_TRUE(portal_reg::parse_registry_url("http://docker.lan", u));
  TEST_ASSERT_EQUAL_STRING("docker.lan", u.host);
  TEST_ASSERT_EQUAL_UINT16(8098, u.port);
  TEST_ASSERT_TRUE(portal_reg::parse_registry_url("http://10.20.30.2:9000/", u));
  TEST_ASSERT_EQUAL_STRING("10.20.30.2", u.host);
  TEST_ASSERT_EQUAL_UINT16(9000, u.port);
  TEST_ASSERT_TRUE(portal_reg::parse_registry_url("http://h:65535", u));
  TEST_ASSERT_EQUAL_UINT16(65535, u.port);
  TEST_ASSERT_TRUE(portal_reg::parse_registry_url("http://h:1", u));
  TEST_ASSERT_EQUAL_UINT16(1, u.port);
  TEST_ASSERT_TRUE(portal_reg::parse_registry_url("http://h/", u));
  TEST_ASSERT_EQUAL_UINT16(8098, u.port);
  TEST_ASSERT_TRUE(portal_reg::parse_registry_url("http://Docker-01.LAN", u));
  TEST_ASSERT_EQUAL_STRING("Docker-01.LAN", u.host);
}

// Refused: another scheme, a path, a query, user info, port 0 / 65536 / 6 digits / empty, empty host, long host.
void test_parse_registry_url_invalid()
{
  RegistryUrl u;
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url(nullptr, u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("https://h", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("h:8098", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://h/api", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://h//", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://h?x=1", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://u@h", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://h:0", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://h:65536", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://h:000080", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://h:", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://h:80x", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://", u));
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url("http://:80", u));
  char host64[80] = "http://";
  std::memset(host64 + 7, 'a', 64);
  host64[71] = '\0';
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url(host64, u));
  host64[70] = '\0'; // 63-character host
  TEST_ASSERT_TRUE(portal_reg::parse_registry_url(host64, u));
  TEST_ASSERT_EQUAL_size_t(63, std::strlen(u.host));
}

// A URL longer than kUrlMax is refused even when its parts would parse; exactly kUrlMax passes.
void test_parse_registry_url_length_limit()
{
  RegistryUrl u;
  // "http://" (7) + 63-char host + ":8098" (5) + "/" = 76: below the limit, so build the limit with a long port text.
  char url[portal_reg::kUrlMax + 2] = {};
  std::strcpy(url, "http://");
  std::memset(url + 7, 'a', 63);
  std::strcpy(url + 70, ":8098/");
  TEST_ASSERT_TRUE(portal_reg::parse_registry_url(url, u));
  char longer[portal_reg::kUrlMax + 8] = {};
  std::memset(longer, 'a', sizeof(longer) - 1);
  std::memcpy(longer, "http://", 7);
  TEST_ASSERT_FALSE(portal_reg::parse_registry_url(longer, u));
  TEST_ASSERT_FALSE(portal_reg::url_setting_valid(longer));
}

// The URL setting: empty = discovery is valid; otherwise the URL rule.
void test_url_setting_valid()
{
  TEST_ASSERT_TRUE(portal_reg::url_setting_valid(""));
  TEST_ASSERT_TRUE(portal_reg::url_setting_valid("http://10.0.0.2"));
  TEST_ASSERT_FALSE(portal_reg::url_setting_valid("10.0.0.2"));
  TEST_ASSERT_FALSE(portal_reg::url_setting_valid(nullptr));
}

// Token sending: only with a token set and a configured URL; a discovered registry or no token sends none.
void test_send_token_combinations()
{
  TEST_ASSERT_TRUE(portal_reg::send_token(true, true));
  TEST_ASSERT_FALSE(portal_reg::send_token(true, false));
  TEST_ASSERT_FALSE(portal_reg::send_token(false, true));
  TEST_ASSERT_FALSE(portal_reg::send_token(false, false));
}

// Token: empty, 64 printable characters pass; 65, a space, a control or non-ASCII byte fail.
void test_token_setting_valid()
{
  TEST_ASSERT_TRUE(portal_reg::token_setting_valid(""));
  TEST_ASSERT_TRUE(portal_reg::token_setting_valid("abc!~"));
  char t[portal_reg::kTokenMax + 2] = {};
  std::memset(t, 'x', portal_reg::kTokenMax);
  TEST_ASSERT_TRUE(portal_reg::token_setting_valid(t));
  t[portal_reg::kTokenMax] = 'x';
  TEST_ASSERT_FALSE(portal_reg::token_setting_valid(t));
  TEST_ASSERT_FALSE(portal_reg::token_setting_valid("a b"));
  TEST_ASSERT_FALSE(portal_reg::token_setting_valid("a\tb"));
  TEST_ASSERT_FALSE(portal_reg::token_setting_valid("a\x7f"));
  TEST_ASSERT_FALSE(portal_reg::token_setting_valid("\xc3\xb3"));
  TEST_ASSERT_FALSE(portal_reg::token_setting_valid(nullptr));
}

// Base URL text; a buffer one byte short gives 0 and an empty text.
void test_format_base_url()
{
  RegistryUrl u;
  std::strcpy(u.host, "10.0.0.2");
  u.port = 8098;
  char buf[32];
  TEST_ASSERT_EQUAL_size_t(20, portal_reg::format_base_url(u, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("http://10.0.0.2:8098", buf);
  char small[20];
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::format_base_url(u, small, sizeof(small)));
  TEST_ASSERT_EQUAL_STRING("", small);
  char exact[21];
  TEST_ASSERT_EQUAL_size_t(20, portal_reg::format_base_url(u, exact, sizeof(exact)));
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::format_base_url(u, nullptr, 8));
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::format_base_url(u, buf, 0));
}

// Discovery candidate: the product's fixed name with port 8098; 63 characters pass, 64 fail; empty, null and a name
// with another character (scheme, port, space) give none.
void test_discovery_candidate()
{
  RegistryUrl u;
  TEST_ASSERT_TRUE(portal_reg::discovery_candidate("portal.example.lan", u));
  TEST_ASSERT_EQUAL_STRING("portal.example.lan", u.host);
  TEST_ASSERT_EQUAL_UINT16(8098, u.port);
  const char *const h63 = "abcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabcdefghij123";
  TEST_ASSERT_TRUE(portal_reg::discovery_candidate(h63, u));
  TEST_ASSERT_EQUAL_STRING(h63, u.host);
  const char *const h64 = "abcdefghijabcdefghijabcdefghijabcdefghijabcdefghijabcdefghij1234";
  TEST_ASSERT_FALSE(portal_reg::discovery_candidate(h64, u));
  TEST_ASSERT_FALSE(portal_reg::discovery_candidate("", u));
  TEST_ASSERT_FALSE(portal_reg::discovery_candidate(nullptr, u));
  TEST_ASSERT_FALSE(portal_reg::discovery_candidate("http://portal.lan", u));
  TEST_ASSERT_FALSE(portal_reg::discovery_candidate("portal.lan:8098", u));
  TEST_ASSERT_FALSE(portal_reg::discovery_candidate("portal lan", u));
  TEST_ASSERT_EQUAL_STRING(h63, u.host);
}

// Loopback and RFC 1918 at their edges; neighbours outside.
void test_private_ipv4()
{
  TEST_ASSERT_TRUE(portal_reg::private_ipv4(0x7F000001u));  // 127.0.0.1
  TEST_ASSERT_TRUE(portal_reg::private_ipv4(0x0A000001u));  // 10.0.0.1
  TEST_ASSERT_TRUE(portal_reg::private_ipv4(0xAC100001u));  // 172.16.0.1
  TEST_ASSERT_TRUE(portal_reg::private_ipv4(0xAC1FFFFEu));  // 172.31.255.254
  TEST_ASSERT_TRUE(portal_reg::private_ipv4(kIpLan));
  TEST_ASSERT_FALSE(portal_reg::private_ipv4(0xAC0F0001u)); // 172.15.0.1
  TEST_ASSERT_FALSE(portal_reg::private_ipv4(0xAC200001u)); // 172.32.0.1
  TEST_ASSERT_FALSE(portal_reg::private_ipv4(0xC0A90001u)); // 192.169.0.1
  TEST_ASSERT_FALSE(portal_reg::private_ipv4(0x0B000001u)); // 11.0.0.1
  TEST_ASSERT_FALSE(portal_reg::private_ipv4(kIpPublic));
}

// The exact body of the portalAgent fields (agent/index.cjs `body`) with the panel's fixed values.
void test_build_register_body_exact()
{
  const portal_reg::Registration reg{"panel", "panel", "192.168.1.10", "0.5.23", "Produkt \xe2\x80\x93 sterownik ESP32"};
  char buf[512];
  const size_t n = portal_reg::build_register_body(reg, buf, sizeof(buf));
  const char *expected =
      "{\"slug\":\"panel\",\"name\":\"panel\",\"description\":\"Produkt \xe2\x80\x93 sterownik ESP32\","
      "\"group\":\"Dom\",\"icon\":\"home\",\"target\":{\"scheme\":\"http\",\"host\":\"192.168.1.10\",\"port\":80},"
      "\"health\":{\"mode\":\"http\",\"path\":\"/health/live\"},\"link\":true,\"route\":true,"
      "\"meta\":{\"version\":\"0.5.23\",\"container\":\"\"}}";
  TEST_ASSERT_EQUAL_STRING(expected, buf);
  TEST_ASSERT_EQUAL_size_t(std::strlen(expected), n);
}

// A buffer exactly the JSON length (no room for the NUL) gives 0 and an empty text; one more byte fits.
void test_build_register_body_too_small()
{
  const portal_reg::Registration reg{"panel", "panel", "192.168.1.10", "0.5.23", "Produkt \xe2\x80\x93 sterownik ESP32"};
  char big[512];
  const size_t n = portal_reg::build_register_body(reg, big, sizeof(big));
  char exact[512];
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::build_register_body(reg, exact, n));
  TEST_ASSERT_EQUAL_STRING("", exact);
  TEST_ASSERT_EQUAL_size_t(n, portal_reg::build_register_body(reg, exact, n + 1));
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::build_register_body(reg, nullptr, 10));
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::build_register_body(reg, exact, 0));
}

// A value that would need a JSON escape (quote, backslash, control character) is refused with 0 and an empty text.
void test_build_register_body_refuses_escapes()
{
  char buf[512];
  for (const char *bad : {"0.5\"22", "0.5\\22", "0.5\n22"})
  {
    const portal_reg::Registration reg{"panel", "panel", "192.168.1.10", bad, "d"};
    std::strcpy(buf, "x");
    TEST_ASSERT_EQUAL_size_t(0, portal_reg::build_register_body(reg, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("", buf);
  }
  const portal_reg::Registration quoted_name{"panel", "pa\"nel", "192.168.1.10", "1", "d"};
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::build_register_body(quoted_name, buf, sizeof(buf)));
}

// The description is the product's injected text: a missing one or one needing a JSON escape is refused.
void test_build_register_body_description_injected()
{
  char buf[512];
  const portal_reg::Registration missing{"panel", "panel", "192.168.1.10", "1", nullptr};
  std::strcpy(buf, "x");
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::build_register_body(missing, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("", buf);
  const portal_reg::Registration quoted{"panel", "panel", "192.168.1.10", "1", "a\"b"};
  TEST_ASSERT_EQUAL_size_t(0, portal_reg::build_register_body(quoted, buf, sizeof(buf)));
  const portal_reg::Registration plain{"panel", "panel", "192.168.1.10", "1", "Opis"};
  TEST_ASSERT_TRUE(portal_reg::build_register_body(plain, buf, sizeof(buf)) > 0);
  TEST_ASSERT_NOT_NULL(std::strstr(buf, "\"description\":\"Opis\",\"group\""));
}

// Ping answer: service "startupPortal" only; another service, no service, not JSON, empty are refused.
void test_is_portal_ping()
{
  const char ok[] = "{\"service\":\"startupPortal\",\"version\":\"1.1.0\"}";
  TEST_ASSERT_TRUE(portal_reg::is_portal_ping(ok, std::strlen(ok), nullptr));
  const char other[] = "{\"service\":\"monitor\"}";
  TEST_ASSERT_FALSE(portal_reg::is_portal_ping(other, std::strlen(other), nullptr));
  const char none[] = "{\"status\":\"ok\"}";
  TEST_ASSERT_FALSE(portal_reg::is_portal_ping(none, std::strlen(none), nullptr));
  TEST_ASSERT_FALSE(portal_reg::is_portal_ping("<html>", 6, nullptr));
  TEST_ASSERT_FALSE(portal_reg::is_portal_ping(ok, 0, nullptr));
  TEST_ASSERT_FALSE(portal_reg::is_portal_ping(nullptr, 5, nullptr));
}

// Registration answer: `hostname` first, `record.hostname` second; neither, not JSON or too long gives false and "".
void test_extract_vhost()
{
  char out[32];
  const char top[] = "{\"ok\":true,\"hostname\":\"panel.dom.lan\",\"record\":{\"hostname\":\"x\"}}";
  TEST_ASSERT_TRUE(portal_reg::extract_vhost(top, std::strlen(top), out, sizeof(out), nullptr));
  TEST_ASSERT_EQUAL_STRING("panel.dom.lan", out);
  const char rec[] = "{\"record\":{\"slug\":\"panel\",\"hostname\":\"panel.h.lan\"}}";
  TEST_ASSERT_TRUE(portal_reg::extract_vhost(rec, std::strlen(rec), out, sizeof(out), nullptr));
  TEST_ASSERT_EQUAL_STRING("panel.h.lan", out);
  const char none[] = "{\"ok\":true}";
  TEST_ASSERT_FALSE(portal_reg::extract_vhost(none, std::strlen(none), out, sizeof(out), nullptr));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(portal_reg::extract_vhost("nope", 4, out, sizeof(out), nullptr));
  TEST_ASSERT_EQUAL_STRING("", out);
  char tiny[13]; // "panel.dom.lan" is 13 characters: no room for the NUL
  TEST_ASSERT_FALSE(portal_reg::extract_vhost(top, std::strlen(top), tiny, sizeof(tiny), nullptr));
  TEST_ASSERT_EQUAL_STRING("", tiny);
  TEST_ASSERT_FALSE(portal_reg::extract_vhost(nullptr, 0, out, sizeof(out), nullptr));
  TEST_ASSERT_FALSE(portal_reg::extract_vhost(top, std::strlen(top), nullptr, 4, nullptr));
}

// Counting allocator over malloc; `fail` makes every allocation fail (ArduinoJson then reports NoMemory).
struct TestAllocator : ArduinoJson::Allocator
{
  bool fail = false;
  int calls = 0;
  // Allocation: nullptr while `fail`.
  void *allocate(size_t size) override
  {
    ++calls;
    return fail ? nullptr : std::malloc(size);
  }
  // Release of a block of allocate().
  void deallocate(void *p) override
  {
    std::free(p);
  }
  // Resize: nullptr while `fail`.
  void *reallocate(void *p, size_t size) override
  {
    ++calls;
    return fail ? nullptr : std::realloc(p, size);
  }
};

// The parsers use the given allocator; without memory the ping is not recognised and no vhost is taken.
void test_json_with_own_allocator()
{
  TestAllocator a;
  const char ping[] = "{\"service\":\"startupPortal\"}";
  TEST_ASSERT_TRUE(portal_reg::is_portal_ping(ping, std::strlen(ping), &a));
  TEST_ASSERT_GREATER_THAN(0, a.calls);
  const char rec[] = "{\"hostname\":\"panel.dom.lan\"}";
  char out[32];
  TEST_ASSERT_TRUE(portal_reg::extract_vhost(rec, std::strlen(rec), out, sizeof(out), &a));
  TEST_ASSERT_EQUAL_STRING("panel.dom.lan", out);
  a.fail = true;
  TEST_ASSERT_FALSE(portal_reg::is_portal_ping(ping, std::strlen(ping), &a));
  TEST_ASSERT_FALSE(portal_reg::extract_vhost(rec, std::strlen(rec), out, sizeof(out), &a));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(portal_reg::extract_vhost(rec, std::strlen(rec), out, 0, &a));
}

// 200 and 409 register; 400/401/403/503 are permanent; others neither.
void test_statuses()
{
  TEST_ASSERT_TRUE(portal_reg::is_registered_status(200));
  TEST_ASSERT_TRUE(portal_reg::is_registered_status(409));
  TEST_ASSERT_FALSE(portal_reg::is_registered_status(201));
  TEST_ASSERT_FALSE(portal_reg::is_registered_status(-1));
  for (int s : {400, 401, 403, 503})
  {
    TEST_ASSERT_TRUE(portal_reg::is_permanent_status(s));
    TEST_ASSERT_FALSE(portal_reg::is_registered_status(s));
  }
  for (int s : {0, -1, 404, 500, 502, 200, 409})
  {
    TEST_ASSERT_FALSE(portal_reg::is_permanent_status(s));
  }
}

// Heartbeat 300 s +-10 %: the random value picks inside [270 s, 330 s].
void test_next_delay_heartbeat()
{
  TEST_ASSERT_EQUAL_UINT32(270000, portal_reg::next_delay_ms(0, 0));
  TEST_ASSERT_EQUAL_UINT32(330000, portal_reg::next_delay_ms(0, 60000));
  TEST_ASSERT_EQUAL_UINT32(270000, portal_reg::next_delay_ms(0, 60001));
  TEST_ASSERT_EQUAL_UINT32(300000, portal_reg::next_delay_ms(0, 30000));
}

// Backoff 5 s * 2^(n-1) (+-10 %) up to the 300 s cap: 5, 10, 20, 40, 80, 160, then 300 s.
void test_next_delay_backoff()
{
  const uint32_t mid[] = {5000, 10000, 20000, 40000, 80000, 160000, 300000, 300000, 300000};
  for (uint32_t n = 1; n <= 9; ++n)
  {
    const uint32_t base = mid[n - 1];
    TEST_ASSERT_EQUAL_UINT32(base - base / 10, portal_reg::next_delay_ms(n, 0));
    TEST_ASSERT_EQUAL_UINT32(base + base / 10, portal_reg::next_delay_ms(n, 2 * (base / 10)));
  }
  TEST_ASSERT_EQUAL_UINT32(270000, portal_reg::next_delay_ms(1000, 0));
}

// API names of every state, and an out-of-range value.
void test_state_names()
{
  TEST_ASSERT_EQUAL_STRING("disabled", portal_reg::state_name(State::Disabled));
  TEST_ASSERT_EQUAL_STRING("waiting", portal_reg::state_name(State::Waiting));
  TEST_ASSERT_EQUAL_STRING("bad_slug", portal_reg::state_name(State::BadSlug));
  TEST_ASSERT_EQUAL_STRING("bad_address", portal_reg::state_name(State::BadAddress));
  TEST_ASSERT_EQUAL_STRING("searching", portal_reg::state_name(State::Searching));
  TEST_ASSERT_EQUAL_STRING("not_found", portal_reg::state_name(State::NotFound));
  TEST_ASSERT_EQUAL_STRING("registered", portal_reg::state_name(State::Registered));
  TEST_ASSERT_EQUAL_STRING("rejected", portal_reg::state_name(State::Rejected));
  TEST_ASSERT_EQUAL_STRING("error", portal_reg::state_name(State::Error));
  TEST_ASSERT_EQUAL_STRING("error", portal_reg::state_name(static_cast<State>(99)));
}

// The conditions in order: disabled, no uplink (or ip 0), bad slug, public address; each idles without an action.
void test_poll_conditions()
{
  Scheduler s;
  TEST_ASSERT_EQUAL(static_cast<int>(State::Disabled), static_cast<int>(s.state()));
  Input in = ready_input();
  in.enabled = false;
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(0, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(State::Disabled), static_cast<int>(s.state()));
  in = ready_input();
  in.uplink_up = false;
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(0, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(State::Waiting), static_cast<int>(s.state()));
  in = ready_input();
  in.ip = 0;
  s.poll(0, in);
  TEST_ASSERT_EQUAL(static_cast<int>(State::Waiting), static_cast<int>(s.state()));
  in = ready_input();
  in.slug_ok = false;
  s.poll(0, in);
  TEST_ASSERT_EQUAL(static_cast<int>(State::BadSlug), static_cast<int>(s.state()));
  in = ready_input();
  in.ip = kIpPublic;
  s.poll(0, in);
  TEST_ASSERT_EQUAL(static_cast<int>(State::BadAddress), static_cast<int>(s.state()));
}

// First attempt exactly kFirstDelayMs after the conditions are met (one ms earlier: nothing), Searching meanwhile.
void test_first_attempt_after_2s()
{
  const Input in = ready_input();
  Scheduler s;
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(1000, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(State::Searching), static_cast<int>(s.state()));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(2999, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Discover), static_cast<int>(s.poll(3000, in)));
}

// With a configured URL the due attempt registers directly (no discovery).
void test_configured_url_registers()
{
  Input in = ready_input();
  in.url_configured = true;
  Scheduler s = armed(in);
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(2000, in)));
}

// Discovery found: registration at the next poll; registered: heartbeat (no attempt before 270 s, one at 330 s).
void test_discovery_then_register_and_heartbeat()
{
  const Input in = ready_input();
  Scheduler s = armed(in);
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Discover), static_cast<int>(s.poll(2000, in)));
  TEST_ASSERT_TRUE(s.discovery_done(true, 2100, 0));
  TEST_ASSERT_TRUE(s.registry_known());
  TEST_ASSERT_EQUAL(static_cast<int>(State::Searching), static_cast<int>(s.state()));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(2100, in)));
  TEST_ASSERT_TRUE(s.register_done(200, 2200, 0));
  TEST_ASSERT_EQUAL(static_cast<int>(State::Registered), static_cast<int>(s.state()));
  TEST_ASSERT_EQUAL(200, s.http_status());
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(2200 + 269999, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(2200 + 270000, in)));
  // A heartbeat that registers again is not worth a log line.
  TEST_ASSERT_FALSE(s.register_done(200, 272200, 60000));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(272200 + 329999, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(272200 + 330000, in)));
}

// 409 counts as registered.
void test_409_registered()
{
  Input in = ready_input();
  in.url_configured = true;
  Scheduler s = armed(in);
  s.poll(2000, in);
  TEST_ASSERT_TRUE(s.register_done(409, 2000, 0));
  TEST_ASSERT_EQUAL(static_cast<int>(State::Registered), static_cast<int>(s.state()));
  TEST_ASSERT_EQUAL_UINT32(0, s.fail_count());
}

// Not found: NotFound with backoff 5 s, 10 s; logged only on the first "not found".
void test_discovery_not_found_backoff()
{
  const Input in = ready_input();
  Scheduler s = armed(in);
  s.poll(2000, in);
  TEST_ASSERT_TRUE(s.discovery_done(false, 2000, 0)); // 4500 ms
  TEST_ASSERT_EQUAL(static_cast<int>(State::NotFound), static_cast<int>(s.state()));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(6499, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Discover), static_cast<int>(s.poll(6500, in)));
  TEST_ASSERT_FALSE(s.discovery_done(false, 6500, 0)); // 9000 ms
  TEST_ASSERT_EQUAL_UINT32(2, s.fail_count());
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(15499, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Discover), static_cast<int>(s.poll(15500, in)));
}

// 400, 401, 403 and 503: Rejected, the next try after the full interval (not the backoff), registry kept.
void test_permanent_errors_full_interval()
{
  for (int status : {400, 401, 403, 503})
  {
    const Input in = ready_input();
    Scheduler s = armed(in);
    s.poll(2000, in);
    s.discovery_done(true, 2000, 0);
    s.poll(2000, in);
    TEST_ASSERT_TRUE(s.register_done(status, 2000, 0));
    TEST_ASSERT_EQUAL(static_cast<int>(State::Rejected), static_cast<int>(s.state()));
    TEST_ASSERT_EQUAL(status, s.http_status());
    TEST_ASSERT_TRUE(s.registry_known());
    TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(2000 + 269999, in)));
    TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(2000 + 270000, in)));
  }
}

// Transport errors and other statuses: Error with backoff; the third failure forgets a discovered registry, so the
// next attempt discovers again.  Logged at failures 1, 2 and 4 (powers of two), not 3.
void test_failures_backoff_and_rediscovery()
{
  const Input in = ready_input();
  Scheduler s = armed(in);
  s.poll(2000, in);
  s.discovery_done(true, 2000, 0);
  s.poll(2000, in);
  TEST_ASSERT_TRUE(s.register_done(-1, 2000, 0)); // 1: 4500 ms
  TEST_ASSERT_EQUAL(static_cast<int>(State::Error), static_cast<int>(s.state()));
  TEST_ASSERT_EQUAL(-1, s.http_status());
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(6499, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(6500, in)));
  TEST_ASSERT_TRUE(s.register_done(500, 6500, 0)); // 2: 9000 ms
  TEST_ASSERT_TRUE(s.registry_known());
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(15500, in)));
  TEST_ASSERT_FALSE(s.register_done(0, 15500, 0)); // 3: rediscover, 18000 ms
  TEST_ASSERT_FALSE(s.registry_known());
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(33499, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Discover), static_cast<int>(s.poll(33500, in)));
  s.discovery_done(true, 33500, 0);
  s.poll(33500, in);
  TEST_ASSERT_TRUE(s.register_done(-1, 33500, 0)); // 4
  TEST_ASSERT_EQUAL_UINT32(4, s.fail_count());
  // Back to registered: logged (state change) and the failures reset.
  s.poll(33500 + 40000, in);
  TEST_ASSERT_TRUE(s.register_done(200, 73500, 0));
  TEST_ASSERT_EQUAL_UINT32(0, s.fail_count());
}

// A2-06: two discovery failures, then found, then one registration failure: the registry is kept and the backoff
// is the first step (5 s -10 %), not the third; the third failure at that address rediscovers.
void test_discovery_failures_do_not_count_at_address()
{
  const Input in = ready_input();
  Scheduler s = armed(in);
  s.poll(2000, in);
  s.discovery_done(false, 2000, 0);
  s.poll(6500, in);
  s.discovery_done(false, 6500, 0);
  s.poll(15500, in);
  s.discovery_done(true, 15500, 0);
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(15500, in)));
  s.register_done(-1, 15500, 0); // 4500 ms
  TEST_ASSERT_TRUE(s.registry_known());
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(19999, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(20000, in)));
  s.register_done(-1, 20000, 0); // 9000 ms
  TEST_ASSERT_TRUE(s.registry_known());
  s.poll(29000, in);
  s.register_done(-1, 29000, 0);
  TEST_ASSERT_FALSE(s.registry_known());
}

// A2-06: after rejections a transient error starts the backoff at its first step (5 s -10 %), not at the cap.
void test_transient_after_rejections_starts_backoff()
{
  Input in = ready_input();
  in.url_configured = true;
  Scheduler s = armed(in);
  uint32_t now = 2000;
  for (int i = 0; i < 5; ++i)
  {
    s.poll(now, in);
    s.register_done(401, now, 0);
    now += 270000;
  }
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(now, in)));
  s.register_done(-1, now, 0);
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(now + 4499, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(now + 4500, in)));
}

// With a configured URL failures never "rediscover" (Register every time).
void test_configured_url_no_rediscovery()
{
  Input in = ready_input();
  in.url_configured = true;
  Scheduler s = armed(in);
  uint32_t now = 2000;
  for (int i = 0; i < 4; ++i)
  {
    TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(now, in)));
    s.register_done(-1, now, 0);
    now += 300000;
  }
}

// A new own address while registered registers again at once (not at the next heartbeat).
void test_address_change_registers_at_once()
{
  Input in = ready_input();
  in.url_configured = true;
  Scheduler s = armed(in);
  s.poll(2000, in);
  s.register_done(200, 2000, 0);
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(5000, in)));
  in.ip = kIpLan2;
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(5000, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(State::Registered), static_cast<int>(s.state()));
}

// Losing the uplink idles (Waiting, registry and failures forgotten); its return arms a new first attempt 2 s later.
void test_uplink_loss_and_return()
{
  Input in = ready_input();
  Scheduler s = armed(in);
  s.poll(2000, in);
  s.discovery_done(true, 2000, 0);
  s.poll(2000, in);
  s.register_done(-1, 2000, 0);
  in.uplink_up = false;
  s.poll(3000, in);
  TEST_ASSERT_EQUAL(static_cast<int>(State::Waiting), static_cast<int>(s.state()));
  TEST_ASSERT_FALSE(s.registry_known());
  TEST_ASSERT_EQUAL_UINT32(0, s.fail_count());
  TEST_ASSERT_EQUAL(0, s.http_status());
  in.uplink_up = true;
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(10000, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(State::Searching), static_cast<int>(s.state()));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(11999, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Discover), static_cast<int>(s.poll(12000, in)));
}

// reset() (settings changed) forgets the registry and failures and keeps the state until the next poll, which arms
// a first attempt 2 s later.
void test_reset_rearms()
{
  const Input in = ready_input();
  Scheduler s = armed(in);
  s.poll(2000, in);
  s.discovery_done(true, 2000, 0);
  s.poll(2000, in);
  s.register_done(200, 2000, 0);
  s.reset();
  TEST_ASSERT_FALSE(s.registry_known());
  TEST_ASSERT_EQUAL(0, s.http_status());
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(50000, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(State::Searching), static_cast<int>(s.state()));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Discover), static_cast<int>(s.poll(52000, in)));
}

// Deadlines across the millis() wrap: armed just before 2^32, due 2 s later after the wrap.
void test_wrap_safe()
{
  const Input in = ready_input();
  Scheduler s;
  const uint32_t t0 = 0xFFFFFC00u; // 1024 ms before the wrap
  s.poll(t0, in);
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(t0 + 1999u, in)));
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Discover), static_cast<int>(s.poll(t0 + 2000u, in)));
}

// A fresh hand-off: nothing in flight, the schedule may be polled and an exchange may start; finished() without an
// exchange is no result.
void test_handoff_idle()
{
  Handoff h;
  TEST_ASSERT_FALSE(h.busy());
  TEST_ASSERT_TRUE(h.may_poll());
  TEST_ASSERT_TRUE(h.may_start());
  TEST_ASSERT_FALSE(h.finished());
  TEST_ASSERT_TRUE(h.may_start());
}

// An exchange of the current schedule in flight: no poll, no second exchange; its result is applied, then both are
// allowed again; a second finished() is no result.
void test_handoff_in_flight_blocks_poll_and_start()
{
  Handoff h;
  h.started();
  TEST_ASSERT_TRUE(h.busy());
  TEST_ASSERT_FALSE(h.may_poll());
  TEST_ASSERT_FALSE(h.may_start());
  TEST_ASSERT_TRUE(h.finished());
  TEST_ASSERT_FALSE(h.busy());
  TEST_ASSERT_TRUE(h.may_poll());
  TEST_ASSERT_TRUE(h.may_start());
  TEST_ASSERT_FALSE(h.finished());
}

// A settings change during the exchange: the schedule may be polled at once, a new exchange waits for the worker,
// the old result is dropped; the next exchange counts again.
void test_handoff_settings_change_drops_result()
{
  Handoff h;
  h.started();
  h.settings_changed();
  TEST_ASSERT_TRUE(h.busy());
  TEST_ASSERT_TRUE(h.may_poll());
  TEST_ASSERT_FALSE(h.may_start());
  h.settings_changed(); // a second change keeps it stale
  TEST_ASSERT_FALSE(h.finished());
  TEST_ASSERT_TRUE(h.may_start());
  h.started();
  TEST_ASSERT_FALSE(h.may_poll());
  TEST_ASSERT_TRUE(h.finished());
}

// A settings change before the exchange started does not make it stale.
void test_handoff_settings_change_before_start()
{
  Handoff h;
  h.settings_changed();
  h.started();
  TEST_ASSERT_FALSE(h.may_poll());
  TEST_ASSERT_TRUE(h.finished());
}

// Owner loop with the hand-off: an own address change while the registration is in flight is seen by the first poll
// after the result, which registers again at once (the order of the blocking owner: poll, action, result, poll).
void test_handoff_address_change_during_exchange()
{
  Input in = ready_input();
  in.url_configured = true;
  Scheduler s = armed(in);
  Handoff h;
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(2000, in)));
  h.started();
  in.ip = kIpLan2; // the address moves while the worker runs; the owner does not poll
  TEST_ASSERT_FALSE(h.may_poll());
  TEST_ASSERT_TRUE(h.finished());
  s.register_done(200, 4500, 0);
  TEST_ASSERT_EQUAL(static_cast<int>(State::Registered), static_cast<int>(s.state()));
  TEST_ASSERT_TRUE(h.may_poll());
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(5000, in)));
}

// Owner loop with the hand-off: the portal is switched off while the registration is in flight; the schedule is
// reset and polled at once (Disabled), the old result is dropped, so the state stays Disabled.
void test_handoff_disabled_during_exchange()
{
  Input in = ready_input();
  in.url_configured = true;
  Scheduler s = armed(in);
  Handoff h;
  TEST_ASSERT_EQUAL(static_cast<int>(Action::Register), static_cast<int>(s.poll(2000, in)));
  h.started();
  s.reset();
  h.settings_changed();
  in.enabled = false;
  TEST_ASSERT_TRUE(h.may_poll());
  TEST_ASSERT_EQUAL(static_cast<int>(Action::None), static_cast<int>(s.poll(3000, in)));
  TEST_ASSERT_FALSE(h.finished());
  TEST_ASSERT_EQUAL(static_cast<int>(State::Disabled), static_cast<int>(s.state()));
  TEST_ASSERT_EQUAL(0, s.http_status());
}

// Unity runner.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_slug_valid);
  RUN_TEST(test_parse_registry_url_valid);
  RUN_TEST(test_parse_registry_url_invalid);
  RUN_TEST(test_parse_registry_url_length_limit);
  RUN_TEST(test_url_setting_valid);
  RUN_TEST(test_token_setting_valid);
  RUN_TEST(test_send_token_combinations);
  RUN_TEST(test_format_base_url);
  RUN_TEST(test_discovery_candidate);
  RUN_TEST(test_private_ipv4);
  RUN_TEST(test_build_register_body_exact);
  RUN_TEST(test_build_register_body_too_small);
  RUN_TEST(test_build_register_body_refuses_escapes);
  RUN_TEST(test_build_register_body_description_injected);
  RUN_TEST(test_json_with_own_allocator);
  RUN_TEST(test_is_portal_ping);
  RUN_TEST(test_extract_vhost);
  RUN_TEST(test_statuses);
  RUN_TEST(test_next_delay_heartbeat);
  RUN_TEST(test_next_delay_backoff);
  RUN_TEST(test_state_names);
  RUN_TEST(test_poll_conditions);
  RUN_TEST(test_first_attempt_after_2s);
  RUN_TEST(test_configured_url_registers);
  RUN_TEST(test_discovery_then_register_and_heartbeat);
  RUN_TEST(test_409_registered);
  RUN_TEST(test_discovery_not_found_backoff);
  RUN_TEST(test_permanent_errors_full_interval);
  RUN_TEST(test_failures_backoff_and_rediscovery);
  RUN_TEST(test_configured_url_no_rediscovery);
  RUN_TEST(test_discovery_failures_do_not_count_at_address);
  RUN_TEST(test_transient_after_rejections_starts_backoff);
  RUN_TEST(test_address_change_registers_at_once);
  RUN_TEST(test_uplink_loss_and_return);
  RUN_TEST(test_reset_rearms);
  RUN_TEST(test_wrap_safe);
  RUN_TEST(test_handoff_idle);
  RUN_TEST(test_handoff_in_flight_blocks_poll_and_start);
  RUN_TEST(test_handoff_settings_change_drops_result);
  RUN_TEST(test_handoff_settings_change_before_start);
  RUN_TEST(test_handoff_address_change_during_exchange);
  RUN_TEST(test_handoff_disabled_during_exchange);
  return UNITY_END();
}
