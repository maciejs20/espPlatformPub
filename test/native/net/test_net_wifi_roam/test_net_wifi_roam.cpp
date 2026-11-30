// Tests of lib/net/net_wifi_roam: security match, SSID and BSSID compare, failure reasons, backoff, the roam margin,
// the candidate choice, the reconnect state machine, the roam hold timer with its rate limit and periodic scans, and
// the restart after a long link loss.
// Run: pio test -e native -f native/net/test_net_wifi_roam

#include <unity.h>

#include <cstring>

#include "net_wifi_roam.h"

namespace
{

using wifi_roam::Auth;
using wifi_roam::Bss;
using wifi_roam::ReconnectAction;
using wifi_roam::ReconnectState;

constexpr const char *kSsid = "home";
constexpr uint8_t kApA[6] = {0x10, 0, 0, 0, 0xE9, 0x90};
constexpr uint8_t kApB[6] = {0x10, 0, 0, 0, 0x45, 0xEA};
constexpr uint8_t kApC[6] = {0x10, 0, 0, 0, 0x01, 0x02};
constexpr wifi_roam::ReconnectPolicy kRe{5000, 60000, 20000};
constexpr wifi_roam::RoamPolicy kRoam{true, -70, 30000, 300000, 0};
// Periodic scans every 600 s on top of kRoam (since 0.18.0).
constexpr wifi_roam::RoamPolicy kRoamPeriodic{true, -70, 30000, 300000, 600000};

// A scan record of `ssid` from `bssid` on `channel` at `rssi` with security `auth`.
Bss bss(const char *ssid, const uint8_t *bssid, uint8_t channel, int8_t rssi, Auth auth)
{
  Bss b;
  b.ssid_len = static_cast<uint8_t>(std::strlen(ssid));
  std::memcpy(b.ssid, ssid, b.ssid_len);
  std::memcpy(b.bssid, bssid, 6);
  b.channel = channel;
  b.rssi = rssi;
  b.auth = auth;
  return b;
}

// A choice for kSsid with a password, without exclusion unless `exclude`.
wifi_roam::BestPick pick_for_home(const uint8_t *exclude = nullptr)
{
  wifi_roam::BestPick p;
  p.begin(reinterpret_cast<const uint8_t *>(kSsid), std::strlen(kSsid), true, exclude);
  return p;
}

// A reconnector that lost its link at t=0 and started the first scan (state Scanning).
wifi_roam::Reconnector scanning_at_zero()
{
  wifi_roam::Reconnector r(kRe);
  r.step(0, false, false, false);
  return r;
}

} // namespace

// Unity hook: every test builds its own objects.
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// With a password only WPA2-PSK or better matches.
void test_auth_with_password()
{
  TEST_ASSERT_TRUE(wifi_roam::auth_matches(Auth::Wpa2Psk, true));
  TEST_ASSERT_FALSE(wifi_roam::auth_matches(Auth::Open, true));
  TEST_ASSERT_FALSE(wifi_roam::auth_matches(Auth::Owe, true));
  TEST_ASSERT_FALSE(wifi_roam::auth_matches(Auth::Wep, true));
  TEST_ASSERT_FALSE(wifi_roam::auth_matches(Auth::WpaPsk, true));
  TEST_ASSERT_FALSE(wifi_roam::auth_matches(Auth::Enterprise, true));
  TEST_ASSERT_FALSE(wifi_roam::auth_matches(Auth::Other, true));
}

// Without a password only open and OWE networks match.
void test_auth_without_password()
{
  TEST_ASSERT_TRUE(wifi_roam::auth_matches(Auth::Open, false));
  TEST_ASSERT_TRUE(wifi_roam::auth_matches(Auth::Owe, false));
  TEST_ASSERT_FALSE(wifi_roam::auth_matches(Auth::Wpa2Psk, false));
  TEST_ASSERT_FALSE(wifi_roam::auth_matches(Auth::Wep, false));
  TEST_ASSERT_FALSE(wifi_roam::auth_matches(Auth::Enterprise, false));
}

// SSID compare: equal, different length, different byte, both empty.
void test_ssid_equal()
{
  const auto *a = reinterpret_cast<const uint8_t *>("home");
  const auto *b = reinterpret_cast<const uint8_t *>("homE");
  TEST_ASSERT_TRUE(wifi_roam::ssid_equal(a, 4, a, 4));
  TEST_ASSERT_FALSE(wifi_roam::ssid_equal(a, 4, a, 3));
  TEST_ASSERT_FALSE(wifi_roam::ssid_equal(a, 4, b, 4));
  TEST_ASSERT_TRUE(wifi_roam::ssid_equal(a, 0, b, 0));
}

// BSSID compare: same and different in the last byte.
void test_same_bssid()
{
  const uint8_t a2[6] = {0x10, 0, 0, 0, 0xE9, 0x91};
  TEST_ASSERT_TRUE(wifi_roam::same_bssid(kApA, kApA));
  TEST_ASSERT_FALSE(wifi_roam::same_bssid(kApA, a2));
}

// Only the own leave (reason 8) is no failure; 7, 9, 34 (missing ACKs) and 201 (no AP found) are.
void test_counts_as_failure()
{
  TEST_ASSERT_FALSE(wifi_roam::counts_as_failure(8));
  TEST_ASSERT_TRUE(wifi_roam::counts_as_failure(7));
  TEST_ASSERT_TRUE(wifi_roam::counts_as_failure(9));
  TEST_ASSERT_TRUE(wifi_roam::counts_as_failure(34));
  TEST_ASSERT_TRUE(wifi_roam::counts_as_failure(201));
}

// Backoff: 0 after a loss, then 5, 10, 20, 40 s, capped at 60 s; 255 failures stay at the cap.
void test_backoff_sequence()
{
  TEST_ASSERT_EQUAL_UINT32(0, wifi_roam::backoff_ms(0, 5000, 60000));
  TEST_ASSERT_EQUAL_UINT32(5000, wifi_roam::backoff_ms(1, 5000, 60000));
  TEST_ASSERT_EQUAL_UINT32(10000, wifi_roam::backoff_ms(2, 5000, 60000));
  TEST_ASSERT_EQUAL_UINT32(20000, wifi_roam::backoff_ms(3, 5000, 60000));
  TEST_ASSERT_EQUAL_UINT32(40000, wifi_roam::backoff_ms(4, 5000, 60000));
  TEST_ASSERT_EQUAL_UINT32(60000, wifi_roam::backoff_ms(5, 5000, 60000));
  TEST_ASSERT_EQUAL_UINT32(60000, wifi_roam::backoff_ms(255, 5000, 60000));
}

// Backoff cap boundaries: a doubling one below, at and above the cap; a base above the cap is capped.
void test_backoff_cap_boundaries()
{
  TEST_ASSERT_EQUAL_UINT32(59999, wifi_roam::backoff_ms(1, 59999, 60000));
  TEST_ASSERT_EQUAL_UINT32(60000, wifi_roam::backoff_ms(1, 60000, 60000));
  TEST_ASSERT_EQUAL_UINT32(60000, wifi_roam::backoff_ms(1, 60001, 60000));
  TEST_ASSERT_EQUAL_UINT32(60000, wifi_roam::backoff_ms(2, 30000, 60000));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, wifi_roam::backoff_ms(40, 0x80000000u, UINT32_MAX));
}

// Roam margin 8 dB from -79: -72 below, -71 at, -70 above.
void test_roam_worth_margin()
{
  TEST_ASSERT_FALSE(wifi_roam::roam_worth(-72, -79, 8));
  TEST_ASSERT_TRUE(wifi_roam::roam_worth(-71, -79, 8));
  TEST_ASSERT_TRUE(wifi_roam::roam_worth(-70, -79, 8));
  TEST_ASSERT_TRUE(wifi_roam::roam_worth(-79, -79, 0));
}

// The field case: of two access points the stronger one is chosen whatever the order.
void test_pick_strongest()
{
  auto p = pick_for_home();
  TEST_ASSERT_TRUE(p.offer(bss(kSsid, kApB, 6, -79, Auth::Wpa2Psk)));
  TEST_ASSERT_TRUE(p.offer(bss(kSsid, kApA, 11, -58, Auth::Wpa2Psk)));
  TEST_ASSERT_FALSE(p.offer(bss(kSsid, kApC, 1, -80, Auth::Wpa2Psk)));
  TEST_ASSERT_TRUE(p.found());
  TEST_ASSERT_EQUAL_MEMORY(kApA, p.best().bssid, 6);
  TEST_ASSERT_EQUAL_UINT8(11, p.best().channel);
  TEST_ASSERT_EQUAL_INT8(-58, p.best().rssi);
  TEST_ASSERT_EQUAL_UINT16(3, p.matched());
}

// Equal RSSI: the first offered stays.
void test_pick_equal_rssi_keeps_first()
{
  auto p = pick_for_home();
  TEST_ASSERT_TRUE(p.offer(bss(kSsid, kApA, 11, -60, Auth::Wpa2Psk)));
  TEST_ASSERT_FALSE(p.offer(bss(kSsid, kApB, 6, -60, Auth::Wpa2Psk)));
  TEST_ASSERT_EQUAL_MEMORY(kApA, p.best().bssid, 6);
}

// Another SSID, a prefix SSID and a wrong security are never chosen.
void test_pick_filters_ssid_and_auth()
{
  auto p = pick_for_home();
  TEST_ASSERT_FALSE(p.offer(bss("guest", kApA, 1, -40, Auth::Wpa2Psk)));
  TEST_ASSERT_FALSE(p.offer(bss("hom", kApA, 1, -40, Auth::Wpa2Psk)));
  TEST_ASSERT_FALSE(p.offer(bss(kSsid, kApB, 1, -40, Auth::Open)));
  TEST_ASSERT_FALSE(p.offer(bss(kSsid, kApC, 1, -40, Auth::WpaPsk)));
  TEST_ASSERT_FALSE(p.found());
  TEST_ASSERT_EQUAL_UINT16(0, p.matched());
}

// The excluded (current) BSSID is never chosen and not counted.
void test_pick_excludes_current()
{
  auto p = pick_for_home(kApA);
  TEST_ASSERT_FALSE(p.offer(bss(kSsid, kApA, 11, -40, Auth::Wpa2Psk)));
  TEST_ASSERT_TRUE(p.offer(bss(kSsid, kApB, 6, -65, Auth::Wpa2Psk)));
  TEST_ASSERT_EQUAL_MEMORY(kApB, p.best().bssid, 6);
  TEST_ASSERT_EQUAL_UINT16(1, p.matched());
}

// begin() resets a previous choice; an SSID longer than 32 bytes is cut to 32.
void test_pick_begin_resets()
{
  auto p = pick_for_home();
  p.offer(bss(kSsid, kApA, 11, -58, Auth::Wpa2Psk));
  const char *long_ssid = "0123456789012345678901234567890123456789";
  p.begin(reinterpret_cast<const uint8_t *>(long_ssid), 40, true, nullptr);
  TEST_ASSERT_FALSE(p.found());
  TEST_ASSERT_EQUAL_UINT16(0, p.matched());
  Bss b = bss("01234567890123456789012345678901", kApB, 3, -50, Auth::Wpa2Psk);
  TEST_ASSERT_TRUE(p.offer(b));
}

// Idle, link lost: the first scan at once; while Scanning nothing more.
void test_reconnect_loss_scans_at_once()
{
  wifi_roam::Reconnector r(kRe);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Idle);
  TEST_ASSERT_TRUE(r.step(1000, false, false, false) == ReconnectAction::StartScan);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Scanning);
  TEST_ASSERT_TRUE(r.step(1250, false, false, false) == ReconnectAction::None);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Scanning);
}

// Idle, link lost while blocked: Waiting, the scan once unblocked.
void test_reconnect_loss_waits_while_blocked()
{
  wifi_roam::Reconnector r(kRe);
  TEST_ASSERT_TRUE(r.step(1000, false, false, true) == ReconnectAction::None);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Waiting);
  TEST_ASSERT_TRUE(r.step(9000, false, false, true) == ReconnectAction::None);
  TEST_ASSERT_TRUE(r.step(9250, false, false, false) == ReconnectAction::StartScan);
}

// Scanning, found: Connecting; connected: Idle with failures reset.
void test_reconnect_found_then_connected()
{
  auto r = scanning_at_zero();
  r.scan_result(2000, true);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Connecting);
  TEST_ASSERT_TRUE(r.step(5000, true, false, false) == ReconnectAction::None);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Idle);
  TEST_ASSERT_EQUAL_UINT8(0, r.failures());
}

// Scanning, not found: Waiting with one failure; the next scan 5 s later (below, at the boundary).
void test_reconnect_not_found_backs_off()
{
  auto r = scanning_at_zero();
  r.scan_result(2000, false);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Waiting);
  TEST_ASSERT_EQUAL_UINT8(1, r.failures());
  TEST_ASSERT_TRUE(r.step(6999, false, false, false) == ReconnectAction::None);
  TEST_ASSERT_TRUE(r.step(7000, false, false, false) == ReconnectAction::StartScan);
}

// Scanning, scan failed: same as not found.
void test_reconnect_scan_failed_backs_off()
{
  auto r = scanning_at_zero();
  r.scan_failed(500);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Waiting);
  TEST_ASSERT_EQUAL_UINT8(1, r.failures());
  TEST_ASSERT_TRUE(r.step(5499, false, false, false) == ReconnectAction::None);
  TEST_ASSERT_TRUE(r.step(5500, false, false, false) == ReconnectAction::StartScan);
}

// Connecting: the timeout is 20 s (below no failure, at it a failure).
void test_reconnect_connect_timeout()
{
  wifi_roam::Reconnector r(kRe);
  r.begin_connect(1000);
  TEST_ASSERT_TRUE(r.step(20999, false, false, false) == ReconnectAction::None);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Connecting);
  TEST_ASSERT_TRUE(r.step(21000, false, false, false) == ReconnectAction::None);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Waiting);
  TEST_ASSERT_EQUAL_UINT8(1, r.failures());
}

// Connecting: a failure event ends the attempt at once.
void test_reconnect_attempt_failed_event()
{
  wifi_roam::Reconnector r(kRe);
  r.begin_connect(1000);
  r.step(1500, false, true, false);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Waiting);
  TEST_ASSERT_EQUAL_UINT8(1, r.failures());
}

// Repeated failures double the wait: the second scan after 5 s, the third after 10 s more.
void test_reconnect_failures_double()
{
  auto r = scanning_at_zero();
  r.scan_result(0, false);
  TEST_ASSERT_TRUE(r.step(5000, false, false, false) == ReconnectAction::StartScan);
  r.scan_result(5000, false);
  TEST_ASSERT_EQUAL_UINT8(2, r.failures());
  TEST_ASSERT_TRUE(r.step(14999, false, false, false) == ReconnectAction::None);
  TEST_ASSERT_TRUE(r.step(15000, false, false, false) == ReconnectAction::StartScan);
}

// restart(): Idle without failures; a second restart changes nothing.
void test_reconnect_restart()
{
  auto r = scanning_at_zero();
  r.scan_failed(0);
  r.restart();
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Idle);
  TEST_ASSERT_EQUAL_UINT8(0, r.failures());
  r.restart();
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Idle);
}

// Connected in any state: Idle; connected while Idle stays Idle.
void test_reconnect_connected_from_waiting_and_idle()
{
  auto r = scanning_at_zero();
  r.scan_failed(0);
  r.step(100, true, false, false);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Idle);
  r.step(200, true, false, false);
  TEST_ASSERT_TRUE(r.state() == ReconnectState::Idle);
}

// The failure count saturates at 255.
void test_reconnect_failures_saturate()
{
  wifi_roam::Reconnector r(kRe);
  for (int i = 0; i < 300; ++i)
  {
    r.scan_failed(0);
  }
  TEST_ASSERT_EQUAL_UINT8(255, r.failures());
}

// Roaming off: never a scan, never weak.
void test_roam_disabled()
{
  wifi_roam::RoamPolicy off = kRoam;
  off.enabled = false;
  wifi_roam::Roamer m(off);
  TEST_ASSERT_FALSE(m.want_scan(0, true, -90, false));
  TEST_ASSERT_FALSE(m.want_scan(100000, true, -90, false));
  TEST_ASSERT_FALSE(m.weak());
}

// Threshold -70: -69 and -70 are not weak, -71 is.
void test_roam_threshold_boundary()
{
  wifi_roam::Roamer m(kRoam);
  m.want_scan(0, true, -69, false);
  TEST_ASSERT_FALSE(m.weak());
  m.want_scan(0, true, -70, false);
  TEST_ASSERT_FALSE(m.weak());
  m.want_scan(0, true, -71, false);
  TEST_ASSERT_TRUE(m.weak());
}

// Hold 30 s: weak from t=1000, no scan at 30999, a scan at 31000.
void test_roam_hold_boundary()
{
  wifi_roam::Roamer m(kRoam);
  TEST_ASSERT_FALSE(m.want_scan(1000, true, -75, false));
  TEST_ASSERT_FALSE(m.want_scan(30999, true, -75, false));
  TEST_ASSERT_TRUE(m.want_scan(31000, true, -75, false));
}

// A strong reading inside the hold restarts it.
void test_roam_strong_reading_restarts_hold()
{
  wifi_roam::Roamer m(kRoam);
  m.want_scan(0, true, -75, false);
  m.want_scan(20000, true, -60, false);
  TEST_ASSERT_FALSE(m.weak());
  TEST_ASSERT_FALSE(m.want_scan(30000, true, -75, false));
  TEST_ASSERT_FALSE(m.want_scan(59999, true, -75, false));
  TEST_ASSERT_TRUE(m.want_scan(60000, true, -75, false));
}

// Not connected ends the weak period.
void test_roam_disconnected_resets()
{
  wifi_roam::Roamer m(kRoam);
  m.want_scan(0, true, -75, false);
  TEST_ASSERT_FALSE(m.want_scan(10000, false, -75, false));
  TEST_ASSERT_FALSE(m.weak());
  TEST_ASSERT_FALSE(m.want_scan(31000, true, -75, false));
}

// Busy: no scan, the hold keeps running; the scan right after busy ends.
void test_roam_busy_defers()
{
  wifi_roam::Roamer m(kRoam);
  m.want_scan(0, true, -75, false);
  TEST_ASSERT_FALSE(m.want_scan(40000, true, -75, true));
  TEST_ASSERT_TRUE(m.weak());
  TEST_ASSERT_TRUE(m.want_scan(40250, true, -75, false));
}

// Minimum interval 300 s from the scan start: below no scan, at it a scan; it survives reset() and a reconnect.
void test_roam_min_interval()
{
  wifi_roam::Roamer m(kRoam);
  m.want_scan(0, true, -75, false);
  TEST_ASSERT_TRUE(m.want_scan(30000, true, -75, false));
  m.scan_started(30000);
  m.reset();
  TEST_ASSERT_FALSE(m.weak());
  m.want_scan(31000, false, 0, false);
  m.want_scan(32000, true, -75, false);
  TEST_ASSERT_FALSE(m.want_scan(329999, true, -75, false));
  TEST_ASSERT_TRUE(m.want_scan(330000, true, -75, false));
}

// Periodic 600 s: a strong link scans at 600 s after link up, not at 599999 ms.
void test_roam_periodic_boundary()
{
  wifi_roam::Roamer m(kRoamPeriodic);
  TEST_ASSERT_FALSE(m.want_scan(0, true, -50, false));
  TEST_ASSERT_FALSE(m.want_scan(599999, true, -50, false));
  TEST_ASSERT_TRUE(m.want_scan(600000, true, -50, false));
  TEST_ASSERT_FALSE(m.weak());
}

// Periodic interval runs again from the scan start: next scan 600 s after it, not before.
void test_roam_periodic_after_scan()
{
  wifi_roam::Roamer m(kRoamPeriodic);
  m.want_scan(0, true, -50, false);
  TEST_ASSERT_TRUE(m.want_scan(600000, true, -50, false));
  m.scan_started(600000);
  TEST_ASSERT_FALSE(m.want_scan(1199999, true, -50, false));
  TEST_ASSERT_TRUE(m.want_scan(1200000, true, -50, false));
}

// A new link restarts the periodic interval from link up.
void test_roam_periodic_restarts_on_link_up()
{
  wifi_roam::Roamer m(kRoamPeriodic);
  m.want_scan(0, true, -50, false);
  m.want_scan(500000, false, 0, false);
  TEST_ASSERT_FALSE(m.want_scan(510000, true, -50, false));
  TEST_ASSERT_FALSE(m.want_scan(1109999, true, -50, false));
  TEST_ASSERT_TRUE(m.want_scan(1110000, true, -50, false));
}

// Busy defers a due periodic scan; it runs right after.
void test_roam_periodic_busy_defers()
{
  wifi_roam::Roamer m(kRoamPeriodic);
  m.want_scan(0, true, -50, false);
  TEST_ASSERT_FALSE(m.want_scan(600000, true, -50, true));
  TEST_ASSERT_TRUE(m.want_scan(600100, true, -50, false));
}

// Periodic 0 (kRoam): a strong link never scans.
void test_roam_periodic_off()
{
  wifi_roam::Roamer m(kRoam);
  m.want_scan(0, true, -50, false);
  TEST_ASSERT_FALSE(m.want_scan(10000000, true, -50, false));
}

// Roaming disabled: periodic scans off too.
void test_roam_periodic_needs_enabled()
{
  wifi_roam::RoamPolicy off = kRoamPeriodic;
  off.enabled = false;
  wifi_roam::Roamer m(off);
  m.want_scan(0, true, -50, false);
  TEST_ASSERT_FALSE(m.want_scan(600000, true, -50, false));
}

// A weak link inside its hold still gets the due periodic scan.
void test_roam_periodic_while_weak_in_hold()
{
  wifi_roam::Roamer m(kRoamPeriodic);
  m.want_scan(0, true, -50, false);
  TEST_ASSERT_FALSE(m.want_scan(590000, true, -75, false));
  TEST_ASSERT_TRUE(m.want_scan(600000, true, -75, false));
  TEST_ASSERT_TRUE(m.weak());
}

// Limit 0: never restarts.
void test_loss_off()
{
  wifi_roam::LinkLossRestart r(0);
  r.step(0, true, false);
  TEST_ASSERT_FALSE(r.step(1000, false, false));
  TEST_ASSERT_FALSE(r.step(100000000, false, false));
}

// Never connected since boot: never restarts.
void test_loss_never_up()
{
  wifi_roam::LinkLossRestart r(600000);
  TEST_ASSERT_FALSE(r.step(0, false, false));
  TEST_ASSERT_FALSE(r.step(10000000, false, false));
}

// Limit 600 s from the first down pass at 1 s: not at 600999 ms, at 601000 ms, then not again.
void test_loss_boundary_fires_once()
{
  wifi_roam::LinkLossRestart r(600000);
  r.step(0, true, false);
  TEST_ASSERT_FALSE(r.step(1000, false, false));
  TEST_ASSERT_FALSE(r.step(600999, false, false));
  TEST_ASSERT_TRUE(r.step(601000, false, false));
  TEST_ASSERT_FALSE(r.step(601001, false, false));
  TEST_ASSERT_FALSE(r.step(2000000, false, false));
}

// A reconnect resets the timer and the once-flag.
void test_loss_reconnect_resets()
{
  wifi_roam::LinkLossRestart r(600000);
  r.step(0, true, false);
  r.step(1000, false, false);
  TEST_ASSERT_TRUE(r.step(601000, false, false));
  r.step(602000, true, false);
  TEST_ASSERT_FALSE(r.step(603000, false, false));
  TEST_ASSERT_FALSE(r.step(1202999, false, false));
  TEST_ASSERT_TRUE(r.step(1203000, false, false));
}

// A configuration AP client postpones: the timer restarts after the last held pass.
void test_loss_hold_postpones()
{
  wifi_roam::LinkLossRestart r(600000);
  r.step(0, true, false);
  r.step(1000, false, false);
  TEST_ASSERT_FALSE(r.step(700000, false, true));
  TEST_ASSERT_FALSE(r.step(1299999, false, false));
  TEST_ASSERT_TRUE(r.step(1300000, false, false));
}

// A wrap of now over UINT32_MAX keeps the limit.
void test_loss_wraps()
{
  wifi_roam::LinkLossRestart r(1000);
  r.step(UINT32_MAX - 1000u, true, false);
  r.step(UINT32_MAX - 499u, false, false);
  TEST_ASSERT_FALSE(r.step(499u, false, false));
  TEST_ASSERT_TRUE(r.step(500u, false, false));
}

// Runs the tests.
// No AP client never blocks.
void test_pause_no_client_never_blocks()
{
  wifi_roam::ApClientPause p(1000);
  TEST_ASSERT_FALSE(p.blocks(0, false));
  TEST_ASSERT_FALSE(p.blocks(5000, false));
}

// A client blocks below max_ms, not at or above it.
void test_pause_client_window_boundaries()
{
  wifi_roam::ApClientPause p(1000);
  TEST_ASSERT_TRUE(p.blocks(100, true));
  TEST_ASSERT_TRUE(p.blocks(1099, true));
  TEST_ASSERT_FALSE(p.blocks(1100, true));
  TEST_ASSERT_FALSE(p.blocks(1101, true));
}

// After the window it stays free until attempt_started(), then blocks again for max_ms.
void test_pause_attempt_restarts_window()
{
  wifi_roam::ApClientPause p(1000);
  TEST_ASSERT_TRUE(p.blocks(0, true));
  TEST_ASSERT_FALSE(p.blocks(1000, true));
  TEST_ASSERT_FALSE(p.blocks(5000, true));
  p.attempt_started(5000);
  TEST_ASSERT_TRUE(p.blocks(5001, true));
  TEST_ASSERT_TRUE(p.blocks(5999, true));
  TEST_ASSERT_FALSE(p.blocks(6000, true));
}

// A client that leaves and returns opens a new window.
void test_pause_client_returns_restarts_window()
{
  wifi_roam::ApClientPause p(1000);
  TEST_ASSERT_TRUE(p.blocks(0, true));
  TEST_ASSERT_FALSE(p.blocks(1500, true));
  TEST_ASSERT_FALSE(p.blocks(1600, false));
  TEST_ASSERT_TRUE(p.blocks(1700, true));
  TEST_ASSERT_TRUE(p.blocks(2699, true));
  TEST_ASSERT_FALSE(p.blocks(2700, true));
}

// A wrap of now over UINT32_MAX keeps the window length.
void test_pause_wraps()
{
  wifi_roam::ApClientPause p(1000);
  TEST_ASSERT_TRUE(p.blocks(UINT32_MAX - 499u, true));
  TEST_ASSERT_TRUE(p.blocks(499u, true));
  TEST_ASSERT_FALSE(p.blocks(500u, true));
}

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_auth_with_password);
  RUN_TEST(test_auth_without_password);
  RUN_TEST(test_ssid_equal);
  RUN_TEST(test_same_bssid);
  RUN_TEST(test_counts_as_failure);
  RUN_TEST(test_backoff_sequence);
  RUN_TEST(test_backoff_cap_boundaries);
  RUN_TEST(test_roam_worth_margin);
  RUN_TEST(test_pick_strongest);
  RUN_TEST(test_pick_equal_rssi_keeps_first);
  RUN_TEST(test_pick_filters_ssid_and_auth);
  RUN_TEST(test_pick_excludes_current);
  RUN_TEST(test_pick_begin_resets);
  RUN_TEST(test_reconnect_loss_scans_at_once);
  RUN_TEST(test_reconnect_loss_waits_while_blocked);
  RUN_TEST(test_reconnect_found_then_connected);
  RUN_TEST(test_reconnect_not_found_backs_off);
  RUN_TEST(test_reconnect_scan_failed_backs_off);
  RUN_TEST(test_reconnect_connect_timeout);
  RUN_TEST(test_reconnect_attempt_failed_event);
  RUN_TEST(test_reconnect_failures_double);
  RUN_TEST(test_reconnect_restart);
  RUN_TEST(test_reconnect_connected_from_waiting_and_idle);
  RUN_TEST(test_reconnect_failures_saturate);
  RUN_TEST(test_roam_disabled);
  RUN_TEST(test_roam_threshold_boundary);
  RUN_TEST(test_roam_hold_boundary);
  RUN_TEST(test_roam_strong_reading_restarts_hold);
  RUN_TEST(test_roam_disconnected_resets);
  RUN_TEST(test_roam_busy_defers);
  RUN_TEST(test_roam_min_interval);
  RUN_TEST(test_roam_periodic_boundary);
  RUN_TEST(test_roam_periodic_after_scan);
  RUN_TEST(test_roam_periodic_restarts_on_link_up);
  RUN_TEST(test_roam_periodic_busy_defers);
  RUN_TEST(test_roam_periodic_off);
  RUN_TEST(test_roam_periodic_needs_enabled);
  RUN_TEST(test_roam_periodic_while_weak_in_hold);
  RUN_TEST(test_loss_off);
  RUN_TEST(test_loss_never_up);
  RUN_TEST(test_loss_boundary_fires_once);
  RUN_TEST(test_loss_reconnect_resets);
  RUN_TEST(test_loss_hold_postpones);
  RUN_TEST(test_loss_wraps);
  RUN_TEST(test_pause_no_client_never_blocks);
  RUN_TEST(test_pause_client_window_boundaries);
  RUN_TEST(test_pause_attempt_restarts_window);
  RUN_TEST(test_pause_client_returns_restarts_window);
  RUN_TEST(test_pause_wraps);
  return UNITY_END();
}
