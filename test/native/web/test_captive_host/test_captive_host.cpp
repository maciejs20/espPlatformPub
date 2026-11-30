// Native tests of lib/web/captive_host: captive portal host recognition and the cross-site request guard.
#include <unity.h>

#include "captive_host.h"

namespace
{

const char *const kOwn[] = {"192.168.4.1", "", nullptr, "clu-panel", "clu-panel.local"};
constexpr size_t kOwnCount = sizeof(kOwn) / sizeof(kOwn[0]);

// Helper: is_own_host() against the panel name list kOwn.
bool own(const char *host)
{
  return captive::is_own_host(host, kOwn, kOwnCount);
}

int s_extra_calls = 0;

// Fake product hook host_allowed_extra: allows every name, counts its calls.
bool extra_yes(const char *)
{
  ++s_extra_calls;
  return true;
}

// Fake product hook host_allowed_extra: allows no name, counts its calls.
bool extra_no(const char *)
{
  ++s_extra_calls;
  return false;
}

} // namespace

// Unity hooks: setUp clears the call count of the fake hooks; the tests share no other state.
void setUp()
{
  s_extra_calls = 0;
}
void tearDown() {}

// Every panel address and name is recognised.
void test_panel_addresses_are_own()
{
  TEST_ASSERT_TRUE(own("192.168.4.1"));
  TEST_ASSERT_TRUE(own("clu-panel"));
  TEST_ASSERT_TRUE(own("clu-panel.local"));
}

// Port, trailing dot and letter case do not change the result.
void test_port_trailing_dot_and_case_are_ignored()
{
  TEST_ASSERT_TRUE(own("192.168.4.1:80"));
  TEST_ASSERT_TRUE(own("Clu-Panel.LOCAL"));
  TEST_ASSERT_TRUE(own("clu-panel.local."));
  TEST_ASSERT_TRUE(own("clu-panel.local.:8080"));
}

// OS connectivity probes are foreign hosts (redirected).
void test_os_probes_are_foreign()
{
  TEST_ASSERT_FALSE(own("connectivitycheck.gstatic.com"));
  TEST_ASSERT_FALSE(own("captive.apple.com"));
  TEST_ASSERT_FALSE(own("www.msftconnecttest.com"));
  TEST_ASSERT_FALSE(own("detectportal.firefox.com:80"));
}

// Prefixes and look-alike names do not match.
void test_similar_names_are_foreign()
{
  TEST_ASSERT_FALSE(own("192.168.4.10"));
  TEST_ASSERT_FALSE(own("192.168.4"));
  TEST_ASSERT_FALSE(own("clu-panel.local.evil.com"));
  TEST_ASSERT_FALSE(own("clu"));
}

// No header, empty name and IPv6 literals are not redirected.
void test_missing_or_unusual_host_is_not_redirected()
{
  TEST_ASSERT_TRUE(own(nullptr));
  TEST_ASSERT_TRUE(own(""));
  TEST_ASSERT_TRUE(own(":80"));
  TEST_ASSERT_TRUE(own("."));
  TEST_ASSERT_TRUE(own("[fe80::1]:80"));
}

// An empty name list matches nothing.
void test_empty_own_list_matches_nothing()
{
  TEST_ASSERT_FALSE(captive::is_own_host("192.168.4.1", nullptr, 0));
}

// Helper: same_origin_request() for a request to host "192.168.4.1".
bool from_panel(const char *origin, const char *fetch_site)
{
  return captive::same_origin_request(origin, "192.168.4.1", fetch_site);
}

// Origin equal to Host (any case, http or https) is accepted.
void test_origin_equal_to_host_is_allowed()
{
  TEST_ASSERT_TRUE(from_panel("http://192.168.4.1", nullptr));
  TEST_ASSERT_TRUE(from_panel("HTTP://192.168.4.1", "same-origin"));
  TEST_ASSERT_TRUE(from_panel("https://192.168.4.1", nullptr));
  TEST_ASSERT_TRUE(captive::same_origin_request("http://panel.local:8080", "Panel.local:8080", nullptr));
}

// Another site, port, look-alike, "null" or unknown scheme is rejected.
void test_foreign_origin_is_rejected()
{
  TEST_ASSERT_FALSE(from_panel("http://evil.com", nullptr));
  TEST_ASSERT_FALSE(from_panel("http://192.168.4.1.evil.com", nullptr));
  TEST_ASSERT_FALSE(from_panel("http://192.168.4.1:81", nullptr));
  TEST_ASSERT_FALSE(from_panel("http://192.168.4", nullptr));
  TEST_ASSERT_FALSE(from_panel("null", nullptr));
  TEST_ASSERT_FALSE(from_panel("ftp://192.168.4.1", nullptr));
  TEST_ASSERT_FALSE(from_panel("", nullptr));
}

// Origin without a Host header cannot be compared – rejected.
void test_origin_without_host_is_rejected()
{
  TEST_ASSERT_FALSE(captive::same_origin_request("http://192.168.4.1", nullptr, nullptr));
  TEST_ASSERT_FALSE(captive::same_origin_request("http://192.168.4.1", "", nullptr));
}

// Sec-Fetch-Site cross-site/same-site rejects even without Origin.
void test_fetch_site_cross_or_same_site_is_rejected()
{
  TEST_ASSERT_FALSE(from_panel(nullptr, "cross-site"));
  TEST_ASSERT_FALSE(from_panel(nullptr, "Same-Site"));
  TEST_ASSERT_FALSE(from_panel("http://192.168.4.1", "cross-site"));
  TEST_ASSERT_TRUE(from_panel(nullptr, "none"));
}

// Clients without browser headers (curl, scripts) are accepted.
void test_request_without_browser_headers_is_allowed()
{
  TEST_ASSERT_TRUE(from_panel(nullptr, nullptr));
  TEST_ASSERT_TRUE(captive::same_origin_request(nullptr, nullptr, nullptr));
}

// Rebinding guard (Z-871): exact own names pass, case-insensitive, with ":port" and a trailing dot.
void test_panel_host_exact_names_pass()
{
  const char *const own[] = {"192.168.1.50", nullptr, "", "panel-kuchnia", "panel-kuchnia.local", "192.168.4.1"};
  const size_t n = sizeof(own) / sizeof(own[0]);
  TEST_ASSERT_TRUE(captive::is_panel_host("192.168.1.50", own, n));
  TEST_ASSERT_TRUE(captive::is_panel_host("192.168.1.50:80", own, n));
  TEST_ASSERT_TRUE(captive::is_panel_host("Panel-Kuchnia", own, n));
  TEST_ASSERT_TRUE(captive::is_panel_host("panel-kuchnia.local.", own, n));
  TEST_ASSERT_TRUE(captive::is_panel_host("192.168.4.1:8080", own, n));
}

// Rebinding guard (Z-871): a foreign name (also one starting with the hostname), a missing or empty Host, an empty
// name, a lone dot and an IPv6 literal are refused.
void test_panel_host_foreign_refused()
{
  const char *const own[] = {"192.168.1.50", "panel", "panel.local"};
  const size_t n = sizeof(own) / sizeof(own[0]);
  TEST_ASSERT_FALSE(captive::is_panel_host("panel.evil.com", own, n));
  TEST_ASSERT_FALSE(captive::is_panel_host("evil.com", own, n));
  TEST_ASSERT_FALSE(captive::is_panel_host("192.168.1.5", own, n));
  TEST_ASSERT_FALSE(captive::is_panel_host(nullptr, own, n));
  TEST_ASSERT_FALSE(captive::is_panel_host("", own, n));
  TEST_ASSERT_FALSE(captive::is_panel_host(":80", own, n));
  TEST_ASSERT_FALSE(captive::is_panel_host(".", own, n));
  TEST_ASSERT_FALSE(captive::is_panel_host("[fe80::1]", own, n));
  TEST_ASSERT_FALSE(captive::is_panel_host("panel", nullptr, 0));
}

// Only a request on the AP's own address may be redirected; the uplink address, an empty or missing one never.
void test_arrived_on_ap_only_on_ap_address()
{
  TEST_ASSERT_TRUE(captive::arrived_on_ap("192.168.4.1", "192.168.4.1"));
  TEST_ASSERT_FALSE(captive::arrived_on_ap("192.168.1.50", "192.168.4.1"));
  TEST_ASSERT_FALSE(captive::arrived_on_ap("192.168.4.10", "192.168.4.1"));
  TEST_ASSERT_FALSE(captive::arrived_on_ap("", ""));
  TEST_ASSERT_FALSE(captive::arrived_on_ap("", "192.168.4.1"));
  TEST_ASSERT_FALSE(captive::arrived_on_ap("192.168.4.1", ""));
  TEST_ASSERT_FALSE(captive::arrived_on_ap(nullptr, "192.168.4.1"));
  TEST_ASSERT_FALSE(captive::arrived_on_ap("192.168.4.1", nullptr));
}

namespace
{
// Helper: guard_host() against kOwn.
captive::HostVerdict guard(const char *path, const char *host, bool is_get, bool on_ap)
{
  return captive::guard_host(path, host, kOwn, kOwnCount, is_get, on_ap);
}
} // namespace

// The guard serves an own name, whatever the method or the arrival link.
void test_guard_own_host_allowed()
{
  using captive::HostVerdict;
  TEST_ASSERT_EQUAL(HostVerdict::Allow, guard("/api/status", "192.168.4.1", true, false));
  TEST_ASSERT_EQUAL(HostVerdict::Allow, guard("/", "192.168.4.1.:80", false, true));
}

// A foreign, missing or IPv6-literal Host off the AP is refused for every method.
void test_guard_foreign_host_refused()
{
  using captive::HostVerdict;
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, guard("/api/config", "evil.example", true, false));
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, guard("/api/ws", nullptr, true, false));
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, guard("/", "", true, false));
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, guard("/", "[fe80::1]", true, false));
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, guard(nullptr, "evil.example", false, false));
}

// On the AP a foreign GET is redirected (captive portal), any other method refused.
void test_guard_foreign_host_on_ap()
{
  using captive::HostVerdict;
  TEST_ASSERT_EQUAL(HostVerdict::Redirect,
                    guard("/generate_204", "connectivitycheck.gstatic.com", true, true));
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, guard("/api/x", "evil.example", false, true));
}

// /health and everything under /health/ pass with any Host; similar paths do not.
void test_guard_health_exempt()
{
  using captive::HostVerdict;
  TEST_ASSERT_EQUAL(HostVerdict::Allow, guard("/health", "evil.example", true, false));
  TEST_ASSERT_EQUAL(HostVerdict::Allow, guard("/health/live", nullptr, true, false));
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, guard("/healthz", "evil.example", true, false));
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, guard("/api/health", "x.example", true, false));
}

// The product's extra-name hook (host_allowed_extra) true: a refused or redirected verdict becomes Allow.
void test_extra_host_true_allows()
{
  using captive::HostVerdict;
  s_extra_calls = 0;
  TEST_ASSERT_EQUAL(HostVerdict::Allow, captive::allow_extra_host(HostVerdict::Refuse, "bridge.example", extra_yes));
  TEST_ASSERT_EQUAL(HostVerdict::Allow, captive::allow_extra_host(HostVerdict::Redirect, "bridge.example", extra_yes));
  TEST_ASSERT_EQUAL(HostVerdict::Allow, captive::allow_extra_host(HostVerdict::Allow, "bridge.example", extra_yes));
  TEST_ASSERT_EQUAL(2, s_extra_calls);
}

// The hook false, absent or without a Host: the guard's verdict stays; the hook sees only the name it judges.
void test_extra_host_false_keeps_verdict()
{
  using captive::HostVerdict;
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, captive::allow_extra_host(HostVerdict::Refuse, "evil.example", extra_no));
  TEST_ASSERT_EQUAL(HostVerdict::Redirect, captive::allow_extra_host(HostVerdict::Redirect, "evil.example", extra_no));
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, captive::allow_extra_host(HostVerdict::Refuse, "bridge.example", nullptr));
  s_extra_calls = 0;
  TEST_ASSERT_EQUAL(HostVerdict::Refuse, captive::allow_extra_host(HostVerdict::Refuse, nullptr, extra_yes));
  TEST_ASSERT_EQUAL(0, s_extra_calls);
}

// The portal vhost counts only when registered and shaped "<hostname>.<domain>".
void test_portal_vhost_ok()
{
  TEST_ASSERT_TRUE(captive::portal_vhost_ok(true, "dev.lan.example.org", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(false, "dev.lan.example.org", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, nullptr, "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "dev.lan.example.org", nullptr));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "dev.lan.example.org", ""));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "other.lan.example.org", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "devx.lan.example.org", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "dev.", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "dev.example", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "dev..lan.example", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "dev.lan.example.", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "dev.lan..example", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "dev.Lan.example", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "dev.lan_x.example", "dev"));
  TEST_ASSERT_FALSE(captive::portal_vhost_ok(true, "dev", "dev"));
}

// Runs all tests of the module.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_panel_addresses_are_own);
  RUN_TEST(test_port_trailing_dot_and_case_are_ignored);
  RUN_TEST(test_os_probes_are_foreign);
  RUN_TEST(test_similar_names_are_foreign);
  RUN_TEST(test_missing_or_unusual_host_is_not_redirected);
  RUN_TEST(test_empty_own_list_matches_nothing);
  RUN_TEST(test_origin_equal_to_host_is_allowed);
  RUN_TEST(test_foreign_origin_is_rejected);
  RUN_TEST(test_origin_without_host_is_rejected);
  RUN_TEST(test_fetch_site_cross_or_same_site_is_rejected);
  RUN_TEST(test_request_without_browser_headers_is_allowed);
  RUN_TEST(test_panel_host_exact_names_pass);
  RUN_TEST(test_panel_host_foreign_refused);
  RUN_TEST(test_arrived_on_ap_only_on_ap_address);
  RUN_TEST(test_guard_own_host_allowed);
  RUN_TEST(test_guard_foreign_host_refused);
  RUN_TEST(test_guard_foreign_host_on_ap);
  RUN_TEST(test_guard_health_exempt);
  RUN_TEST(test_portal_vhost_ok);
  RUN_TEST(test_extra_host_true_allows);
  RUN_TEST(test_extra_host_false_keeps_verdict);
  return UNITY_END();
}
