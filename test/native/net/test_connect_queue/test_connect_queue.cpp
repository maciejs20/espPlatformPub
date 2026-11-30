// Tests of lib/net/net_connect_queue: the connect requests handed to the net task (Z-878) - every transition of the
// slot state machine (post, begin, finish, take, release), the full queue, release before and after the net task
// took the request, stale and spent tickets, the generation of a reused slot and the wait of the net task loop.
// Run: pio test -e native -f native/net/test_connect_queue

#include <unity.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>

#include "connect_queue.h"

using net_connect::kNoTicket;
using net_connect::Outcome;
using net_connect::Progress;
using net_connect::Queue;
using net_connect::Request;
using net_connect::Slot;
using net_connect::Ticket;

namespace
{

constexpr std::size_t kSlots = 3;
Slot s_slots[kSlots];
Queue s_queue{s_slots, kSlots};

// A request of socket `fd` to 192.168.1.10:2001.
Request request(int fd)
{
  Request r;
  r.fd = fd;
  r.ip = 0xC0A8010Au;
  r.port = 2001;
  return r;
}

// Runs the net task side for one request: begin, then finish with `rc`/`err`; returns finish()'s answer.
bool run_one(int rc, int err)
{
  std::size_t index = 0;
  Request r;
  TEST_ASSERT_TRUE(s_queue.begin(index, r));
  return s_queue.finish(index, rc, err);
}

// Asserts the whole outcome.
void assert_outcome(Progress progress, int err, const Outcome &out)
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(progress), static_cast<std::uint8_t>(out.progress));
  TEST_ASSERT_EQUAL_INT(err, out.err);
}

} // namespace

// Unity hook: every slot free with generation 0.
void setUp()
{
  for (Slot &s : s_slots)
  {
    s.word.store(0);
    s.request = Request{};
    s.err = 0;
  }
}

// Unity hook: nothing to release.
void tearDown()
{
}

// post: the first ticket names slot 0 with generation 1; the request reaches the net task unchanged.
void test_post_then_begin_hands_request()
{
  const Ticket t = s_queue.post(request(7));
  TEST_ASSERT_EQUAL_UINT32((1u << 8) | 1u, t);
  std::size_t index = 9;
  Request r;
  TEST_ASSERT_TRUE(s_queue.begin(index, r));
  TEST_ASSERT_EQUAL_UINT(0, index);
  TEST_ASSERT_EQUAL_INT(7, r.fd);
  TEST_ASSERT_EQUAL_UINT32(0xC0A8010Au, r.ip);
  TEST_ASSERT_EQUAL_UINT16(2001, r.port);
}

// Queued and Running are Pending for the poster.
void test_take_pending_while_queued_and_running()
{
  const Ticket t = s_queue.post(request(7));
  assert_outcome(Progress::Pending, 0, s_queue.take(t));
  std::size_t index = 0;
  Request r;
  TEST_ASSERT_TRUE(s_queue.begin(index, r));
  assert_outcome(Progress::Pending, 0, s_queue.take(t));
}

// EINPROGRESS -> Started, returned once; the ticket is spent afterwards.
void test_finish_in_progress_started_once()
{
  const Ticket t = s_queue.post(request(7));
  TEST_ASSERT_FALSE(run_one(-1, EINPROGRESS));
  assert_outcome(Progress::Started, 0, s_queue.take(t));
  assert_outcome(Progress::Unknown, 0, s_queue.take(t));
}

// rc 0 (connected at once) -> Started.
void test_finish_zero_started()
{
  const Ticket t = s_queue.post(request(7));
  TEST_ASSERT_FALSE(run_one(0, 0));
  assert_outcome(Progress::Started, 0, s_queue.take(t));
}

// Any other errno -> Failed with that errno, once.
void test_finish_error_failed_with_errno()
{
  const Ticket t = s_queue.post(request(7));
  TEST_ASSERT_FALSE(run_one(-1, ECONNREFUSED));
  assert_outcome(Progress::Failed, ECONNREFUSED, s_queue.take(t));
  assert_outcome(Progress::Unknown, 0, s_queue.take(t));
}

// Every slot taken -> kNoTicket; one taken result frees a slot for the next post.
void test_full_queue_refuses_then_frees()
{
  Ticket t[kSlots];
  for (std::size_t i = 0; i < kSlots; ++i)
  {
    t[i] = s_queue.post(request(static_cast<int>(i)));
    TEST_ASSERT_NOT_EQUAL_UINT32(kNoTicket, t[i]);
  }
  TEST_ASSERT_EQUAL_UINT32(kNoTicket, s_queue.post(request(9)));
  TEST_ASSERT_FALSE(run_one(0, 0));
  TEST_ASSERT_EQUAL_UINT32(kNoTicket, s_queue.post(request(9)));
  assert_outcome(Progress::Started, 0, s_queue.take(t[0]));
  TEST_ASSERT_EQUAL_UINT32((2u << 8) | 1u, s_queue.post(request(9)));
}

// Release before the net task took it: Queued -> Free, the poster closes, the net task never sees it.
void test_release_queued_poster_closes()
{
  const Ticket t = s_queue.post(request(7));
  TEST_ASSERT_TRUE(s_queue.release(t));
  std::size_t index = 0;
  Request r;
  TEST_ASSERT_FALSE(s_queue.begin(index, r));
  assert_outcome(Progress::Unknown, 0, s_queue.take(t));
}

// Release while connect() runs: Running -> Abandoned, the net task closes after finish; the slot is free again.
void test_release_running_net_closes()
{
  const Ticket t = s_queue.post(request(7));
  std::size_t index = 0;
  Request r;
  TEST_ASSERT_TRUE(s_queue.begin(index, r));
  TEST_ASSERT_FALSE(s_queue.release(t));
  assert_outcome(Progress::Unknown, 0, s_queue.take(t));
  TEST_ASSERT_TRUE(s_queue.finish(index, -1, EINPROGRESS));
  TEST_ASSERT_EQUAL_UINT32((2u << 8) | 1u, s_queue.post(request(8)));
}

// A second release of an abandoned ticket still leaves the socket to the net task (no double close).
void test_release_abandoned_again_net_closes()
{
  const Ticket t = s_queue.post(request(7));
  std::size_t index = 0;
  Request r;
  TEST_ASSERT_TRUE(s_queue.begin(index, r));
  TEST_ASSERT_FALSE(s_queue.release(t));
  TEST_ASSERT_FALSE(s_queue.release(t));
}

// Release after the result arrived (Started or Failed): the poster closes, the slot is free.
void test_release_finished_poster_closes()
{
  const Ticket a = s_queue.post(request(7));
  TEST_ASSERT_FALSE(run_one(-1, EINPROGRESS));
  TEST_ASSERT_TRUE(s_queue.release(a));
  assert_outcome(Progress::Unknown, 0, s_queue.take(a));
  const Ticket b = s_queue.post(request(8));
  TEST_ASSERT_FALSE(run_one(-1, EHOSTUNREACH));
  TEST_ASSERT_TRUE(s_queue.release(b));
  assert_outcome(Progress::Unknown, 0, s_queue.take(b));
}

// Spent, stale (older generation of a reused slot), kNoTicket and out-of-range tickets: Unknown, poster closes.
void test_stale_and_invalid_tickets()
{
  const Ticket old = s_queue.post(request(7));
  TEST_ASSERT_TRUE(s_queue.release(old));
  const Ticket now = s_queue.post(request(8));
  TEST_ASSERT_EQUAL_UINT32((2u << 8) | 1u, now);
  assert_outcome(Progress::Unknown, 0, s_queue.take(old));
  TEST_ASSERT_TRUE(s_queue.release(old));
  assert_outcome(Progress::Pending, 0, s_queue.take(now));
  assert_outcome(Progress::Unknown, 0, s_queue.take(kNoTicket));
  TEST_ASSERT_TRUE(s_queue.release(kNoTicket));
  assert_outcome(Progress::Unknown, 0, s_queue.take((1u << 8) | (kSlots + 1)));
  TEST_ASSERT_TRUE(s_queue.release((1u << 8) | (kSlots + 1)));
}

// Release of a spent ticket whose slot is free with the same generation: the poster owns and closes its socket.
void test_release_spent_poster_closes()
{
  const Ticket t = s_queue.post(request(7));
  TEST_ASSERT_FALSE(run_one(0, 0));
  assert_outcome(Progress::Started, 0, s_queue.take(t));
  TEST_ASSERT_TRUE(s_queue.release(t));
}

// begin with nothing queued is false; finish of a slot that is not running (or past the end) does nothing.
void test_begin_empty_and_finish_not_running()
{
  std::size_t index = 0;
  Request r;
  TEST_ASSERT_FALSE(s_queue.begin(index, r));
  TEST_ASSERT_FALSE(s_queue.finish(0, 0, 0));
  TEST_ASSERT_FALSE(s_queue.finish(kSlots, 0, 0));
  const Ticket t = s_queue.post(request(7));
  TEST_ASSERT_FALSE(s_queue.finish(0, -1, ECONNREFUSED));
  assert_outcome(Progress::Pending, 0, s_queue.take(t));
}

// The net task runs every queued request in slot order, one begin each; Running slots are not handed out twice.
void test_begin_hands_each_request_once()
{
  s_queue.post(request(1));
  s_queue.post(request(2));
  std::size_t index = 0;
  Request r;
  TEST_ASSERT_TRUE(s_queue.begin(index, r));
  TEST_ASSERT_EQUAL_INT(1, r.fd);
  TEST_ASSERT_TRUE(s_queue.begin(index, r));
  TEST_ASSERT_EQUAL_INT(2, r.fd);
  TEST_ASSERT_EQUAL_UINT(1, index);
  TEST_ASSERT_FALSE(s_queue.begin(index, r));
}

// The generation wraps within 24 bits; the ticket stays non-zero through the index byte.
void test_generation_wraps()
{
  s_slots[0].word.store(0xffffffu << 8);
  const Ticket t = s_queue.post(request(7));
  TEST_ASSERT_EQUAL_UINT32(1u, t);
  assert_outcome(Progress::Pending, 0, s_queue.take(t));
}

// A queue built over more slots than a ticket can name uses kMaxSlots of them.
void test_slot_count_bounded()
{
  static Slot big[net_connect::kMaxSlots + 1];
  Queue q{big, net_connect::kMaxSlots + 1};
  for (std::size_t i = 0; i < net_connect::kMaxSlots; ++i)
  {
    TEST_ASSERT_NOT_EQUAL_UINT32(kNoTicket, q.post(request(1)));
  }
  TEST_ASSERT_EQUAL_UINT32(kNoTicket, q.post(request(1)));
}

// connect_started: 0 and EINPROGRESS start; other errnos (and -1 with errno 0 not EINPROGRESS) do not.
void test_connect_started()
{
  TEST_ASSERT_TRUE(net_connect::connect_started(0, 0));
  TEST_ASSERT_TRUE(net_connect::connect_started(-1, EINPROGRESS));
  TEST_ASSERT_FALSE(net_connect::connect_started(-1, ECONNREFUSED));
  TEST_ASSERT_FALSE(net_connect::connect_started(-1, EALREADY));
}

// wait_left: below, at and above the period, and across the counter wrap.
void test_wait_left()
{
  TEST_ASSERT_EQUAL_UINT32(250, net_connect::wait_left(100, 100, 250));
  TEST_ASSERT_EQUAL_UINT32(1, net_connect::wait_left(100, 349, 250));
  TEST_ASSERT_EQUAL_UINT32(0, net_connect::wait_left(100, 350, 250));
  TEST_ASSERT_EQUAL_UINT32(0, net_connect::wait_left(100, 351, 250));
  TEST_ASSERT_EQUAL_UINT32(240, net_connect::wait_left(0xfffffffbu, 5, 250));
}

// Runs every test of the connect queue.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_post_then_begin_hands_request);
  RUN_TEST(test_take_pending_while_queued_and_running);
  RUN_TEST(test_finish_in_progress_started_once);
  RUN_TEST(test_finish_zero_started);
  RUN_TEST(test_finish_error_failed_with_errno);
  RUN_TEST(test_full_queue_refuses_then_frees);
  RUN_TEST(test_release_queued_poster_closes);
  RUN_TEST(test_release_running_net_closes);
  RUN_TEST(test_release_abandoned_again_net_closes);
  RUN_TEST(test_release_finished_poster_closes);
  RUN_TEST(test_stale_and_invalid_tickets);
  RUN_TEST(test_release_spent_poster_closes);
  RUN_TEST(test_begin_empty_and_finish_not_running);
  RUN_TEST(test_begin_hands_each_request_once);
  RUN_TEST(test_generation_wraps);
  RUN_TEST(test_slot_count_bounded);
  RUN_TEST(test_connect_started);
  RUN_TEST(test_wait_left);
  return UNITY_END();
}
