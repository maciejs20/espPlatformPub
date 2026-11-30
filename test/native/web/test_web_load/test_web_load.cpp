// Tests of lib/web/web_load (Z-726): the idle floor pause of the httpd task (formula, rounding, cap, windows, stale
// windows, idle counter wrap), the freshness rule of the /api/status reply cache and the reply peak of one request
// (Z-743) and the bounded reply send (Z-232).  Run: pio test -e native -f native/web/test_web_load

#include <unity.h>

#include <cstdint>

#include "web_load.h"

using web_load::CacheStamp;
using web_load::IdlePacer;
using web_load::PaceConfig;
using web_load::SendAttempt;
using web_load::SendNext;
using web_load::StalledSession;

namespace
{

// The firmware values: floor 250 per mille, window 50 ms, pause at most 100 ms.
constexpr PaceConfig kCfg{250, 50000, 100};

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// A window without idle time needs floor * wall / (1 - floor): 250 per mille of 50 ms -> 16 667 us -> 17 ms.
void test_pause_without_idle()
{
  TEST_ASSERT_EQUAL_UINT32(17, web_load::pause_for(50000, 0, kCfg));
}

// Exactly at the floor no pause; 1 us below it the smallest pause (1 ms, rounded up); above it none.
void test_pause_at_floor_boundary()
{
  TEST_ASSERT_EQUAL_UINT32(0, web_load::pause_for(40000, 10000, kCfg));
  TEST_ASSERT_EQUAL_UINT32(1, web_load::pause_for(40000, 9999, kCfg));
  TEST_ASSERT_EQUAL_UINT32(0, web_load::pause_for(40000, 10001, kCfg));
}

// The pause never exceeds max_pause_ms: 1 s without idle would need 334 ms.
void test_pause_capped()
{
  TEST_ASSERT_EQUAL_UINT32(100, web_load::pause_for(1000000, 0, kCfg));
  const PaceConfig wide{250, 50000, 1000};
  TEST_ASSERT_EQUAL_UINT32(334, web_load::pause_for(1000000, 0, wide));
}

// Floor 0, a zero window and idle above the wall time give no pause; a floor of the whole core gives the cap.
void test_pause_edge_inputs()
{
  const PaceConfig off{0, 50000, 100};
  TEST_ASSERT_EQUAL_UINT32(0, web_load::pause_for(50000, 0, off));
  TEST_ASSERT_EQUAL_UINT32(0, web_load::pause_for(0, 0, kCfg));
  TEST_ASSERT_EQUAL_UINT32(0, web_load::pause_for(50000, 90000, kCfg));
  const PaceConfig all{1000, 50000, 100};
  TEST_ASSERT_EQUAL_UINT32(100, web_load::pause_for(50000, 50000, all));
}

// The first request starts a window, requests inside it give no pause, the one that ends it gives the pause of the
// window and counts as paced; the next window starts at that request.
void test_pacer_windows()
{
  IdlePacer p;
  TEST_ASSERT_EQUAL_UINT32(0, p.step(1000000, 500, kCfg));
  TEST_ASSERT_EQUAL_UINT16(1000, p.last_idle_permille());
  TEST_ASSERT_EQUAL_UINT32(0, p.step(1030000, 500, kCfg));
  TEST_ASSERT_EQUAL_UINT32(0, p.paced());
  TEST_ASSERT_EQUAL_UINT32(17, p.step(1050000, 500, kCfg));
  TEST_ASSERT_EQUAL_UINT32(1, p.paced());
  TEST_ASSERT_EQUAL_UINT16(0, p.last_idle_permille());
  // Next window: 60 ms with 30 ms idle (500 per mille) -> no pause, not counted.
  TEST_ASSERT_EQUAL_UINT32(0, p.step(1110000, 30500, kCfg));
  TEST_ASSERT_EQUAL_UINT16(500, p.last_idle_permille());
  TEST_ASSERT_EQUAL_UINT32(1, p.paced());
}

// A request after more than kStaleWindows windows of quiet starts a new window without a decision (a single poll is
// never paused); exactly kStaleWindows windows still decide.
void test_pacer_stale_window()
{
  IdlePacer p;
  p.step(0, 0, kCfg);
  TEST_ASSERT_EQUAL_UINT32(0, p.step(200001, 0, kCfg));
  TEST_ASSERT_EQUAL_UINT32(0, p.paced());
  TEST_ASSERT_EQUAL_UINT32(67, p.step(400001, 0, kCfg));
  TEST_ASSERT_EQUAL_UINT32(1, p.paced());
}

// The idle counter wraps through 2^32 inside a window: the unsigned delta is the real idle time.
void test_pacer_idle_counter_wrap()
{
  IdlePacer p;
  p.step(5000000, 0xFFFFF000u, kCfg);
  // 4096 us before the wrap plus 5904 us after it = 10 000 us idle of 50 000 us = 200 per mille.
  const std::uint32_t pause = p.step(5050000, 5904u, kCfg);
  TEST_ASSERT_EQUAL_UINT16(200, p.last_idle_permille());
  TEST_ASSERT_EQUAL_UINT32(web_load::pause_for(50000, 10000, kCfg), pause);
  TEST_ASSERT_EQUAL_UINT32(4, pause);
}

// A clock that goes back (never on the board) restarts the window.
void test_pacer_clock_back()
{
  IdlePacer p;
  p.step(1000000, 0, kCfg);
  TEST_ASSERT_EQUAL_UINT32(0, p.step(900000, 0, kCfg));
  TEST_ASSERT_EQUAL_UINT32(17, p.step(950000, 0, kCfg));
}

// No reply kept, an age at or above the TTL and a state-changing request since the build each make the cache stale.
void test_cache_fresh()
{
  CacheStamp s;
  TEST_ASSERT_FALSE(web_load::cache_fresh(s, 100, 250, 0));
  s = CacheStamp{true, 1000, 7};
  TEST_ASSERT_TRUE(web_load::cache_fresh(s, 1000, 250, 7));
  TEST_ASSERT_TRUE(web_load::cache_fresh(s, 1249, 250, 7));
  TEST_ASSERT_FALSE(web_load::cache_fresh(s, 1250, 250, 7));
  TEST_ASSERT_FALSE(web_load::cache_fresh(s, 1100, 250, 8));
  TEST_ASSERT_FALSE(web_load::cache_fresh(s, 1100, 0, 7));
}

// The millisecond clock wraps between build and request: the age is the unsigned difference.
void test_cache_fresh_clock_wrap()
{
  const CacheStamp s{true, 0xFFFFFF00u, 1};
  TEST_ASSERT_TRUE(web_load::cache_fresh(s, 0x10u, 0x111u, 1));
  TEST_ASSERT_FALSE(web_load::cache_fresh(s, 0x10u, 0x110u, 1));
}

// Reply peak: the start minus the lowest sample; a sample above the start or outside a request changes nothing; a
// second request starts from its own free RAM; an end without a begin is 0.
void test_reply_peak()
{
  web_load::ReplyPeak p;
  TEST_ASSERT_EQUAL_UINT32(0u, p.end());
  p.note(10);
  p.begin(80000);
  p.note(80100);
  p.note(75000);
  p.note(76000);
  TEST_ASSERT_EQUAL_UINT32(5000u, p.end());
  p.note(1000);
  TEST_ASSERT_EQUAL_UINT32(0u, p.end());
  p.begin(60000);
  TEST_ASSERT_EQUAL_UINT32(0u, p.end());
  p.begin(60000);
  p.note(59999);
  TEST_ASSERT_EQUAL_UINT32(1u, p.end());
}

// Bytes taken end the send at once, also with the limit long gone: progress never counts as a stall.
void test_send_accepted_returns()
{
  TEST_ASSERT_EQUAL(SendNext::Return, web_load::send_next(SendAttempt::Accepted, 0, 5000));
  TEST_ASSERT_EQUAL(SendNext::Return, web_load::send_next(SendAttempt::Accepted, 99999, 5000));
}

// A socket error ends the send at once, before the limit too.
void test_send_failed_returns_error()
{
  TEST_ASSERT_EQUAL(SendNext::Failed, web_load::send_next(SendAttempt::Failed, 0, 5000));
  TEST_ASSERT_EQUAL(SendNext::Failed, web_load::send_next(SendAttempt::Failed, 5000, 5000));
}

// A full buffer waits below the limit and times out at and above it.
void test_send_full_limit_boundary()
{
  TEST_ASSERT_EQUAL(SendNext::Wait, web_load::send_next(SendAttempt::Full, 0, 5000));
  TEST_ASSERT_EQUAL(SendNext::Wait, web_load::send_next(SendAttempt::Full, 4999, 5000));
  TEST_ASSERT_EQUAL(SendNext::TimedOut, web_load::send_next(SendAttempt::Full, 5000, 5000));
  TEST_ASSERT_EQUAL(SendNext::TimedOut, web_load::send_next(SendAttempt::Full, 5001, 5000));
}

// The wait is what is left of the limit, so waits of one send never add up past it.
void test_send_wait_is_rest_of_limit()
{
  TEST_ASSERT_EQUAL_UINT32(5000, web_load::send_wait_ms(0, 5000));
  TEST_ASSERT_EQUAL_UINT32(1, web_load::send_wait_ms(4999, 5000));
  TEST_ASSERT_EQUAL_UINT32(0, web_load::send_wait_ms(5000, 5000));
  TEST_ASSERT_EQUAL_UINT32(0, web_load::send_wait_ms(5001, 5000));
}


// No session noted at the start; negative fds never match, so a failed lookup cannot pass as a stalled one.
void test_stalled_session_starts_empty()
{
  const StalledSession s;
  TEST_ASSERT_FALSE(s.is(25));
  TEST_ASSERT_FALSE(s.is(0));
  TEST_ASSERT_FALSE(s.is(-1));
}

// A noted socket stays noted over repeated reads, others do not match.
void test_stalled_session_mark_stays()
{
  StalledSession s;
  s.mark(25);
  TEST_ASSERT_TRUE(s.is(25));
  TEST_ASSERT_TRUE(s.is(25));
  TEST_ASSERT_FALSE(s.is(26));
}

// Closing another session keeps the mark; closing this one clears it, also for a second close, and the number is free.
void test_stalled_session_forget()
{
  StalledSession s;
  s.mark(25);
  s.forget(26);
  TEST_ASSERT_TRUE(s.is(25));
  s.forget(25);
  TEST_ASSERT_FALSE(s.is(25));
  s.forget(25);
  TEST_ASSERT_FALSE(s.is(25));
}

// A later stall takes the slot: the newest stalled session is the one being served.
void test_stalled_session_second_mark()
{
  StalledSession s;
  s.mark(25);
  s.mark(26);
  TEST_ASSERT_FALSE(s.is(25));
  TEST_ASSERT_TRUE(s.is(26));
}

// Unity runner of the web load tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_pause_without_idle);
  RUN_TEST(test_pause_at_floor_boundary);
  RUN_TEST(test_pause_capped);
  RUN_TEST(test_pause_edge_inputs);
  RUN_TEST(test_pacer_windows);
  RUN_TEST(test_pacer_stale_window);
  RUN_TEST(test_pacer_idle_counter_wrap);
  RUN_TEST(test_pacer_clock_back);
  RUN_TEST(test_cache_fresh);
  RUN_TEST(test_cache_fresh_clock_wrap);
  RUN_TEST(test_reply_peak);
  RUN_TEST(test_send_accepted_returns);
  RUN_TEST(test_send_failed_returns_error);
  RUN_TEST(test_send_full_limit_boundary);
  RUN_TEST(test_send_wait_is_rest_of_limit);
  RUN_TEST(test_stalled_session_starts_empty);
  RUN_TEST(test_stalled_session_mark_stays);
  RUN_TEST(test_stalled_session_forget);
  RUN_TEST(test_stalled_session_second_mark);
  return UNITY_END();
}
