// Tests of lib/notify/notify_handoff: the one-slot request handoff between httpd and the notifier's owner task (the
// test request, review R-19): every transition of the state table in notify_handoff.h, a request given up before the
// owner claimed it is never claimed, and one given up after the claim keeps the slot busy until the owner finished.
// Run: pio test -e native -f native/notify/test_notify_handoff
#include <unity.h>

#include <new>

#include "notify_handoff.h"

using notify::Handoff;

namespace
{

// The handoff under test, fresh for every test.
Handoff *s_handoff = nullptr;

} // namespace

// Gives every test a fresh, idle handoff.
void setUp()
{
  static Handoff storage;
  storage.~Handoff();
  s_handoff = new (&storage) Handoff();
}

// Nothing to release: the handoff lives in static storage.
void tearDown() {}

namespace
{

// Whether the slot is idle: an ask succeeds (and is dropped again, so the state stays as found).
bool idle()
{
  return s_handoff->ask() && s_handoff->drop();
}

} // namespace

// A fresh handoff is idle: nothing to claim, no answer, nothing to drop, nothing to abandon.
void test_fresh_is_idle()
{
  TEST_ASSERT_FALSE(s_handoff->claim());
  TEST_ASSERT_FALSE(s_handoff->done());
  TEST_ASSERT_FALSE(s_handoff->drop());
  TEST_ASSERT_FALSE(s_handoff->abandon());
  TEST_ASSERT_TRUE(idle());
}

// ask: Idle -> Asked; a second ask while one is open is refused (busy).
void test_ask_once()
{
  TEST_ASSERT_TRUE(s_handoff->ask());
  TEST_ASSERT_FALSE(s_handoff->ask());
  TEST_ASSERT_FALSE(s_handoff->done());
}

// The normal path: ask, claim, finish (asker waits), done, take back to Idle.
void test_answered_path()
{
  TEST_ASSERT_TRUE(s_handoff->ask());
  TEST_ASSERT_TRUE(s_handoff->claim());
  TEST_ASSERT_FALSE(s_handoff->claim());
  TEST_ASSERT_FALSE(s_handoff->ask());
  TEST_ASSERT_FALSE(s_handoff->done());
  TEST_ASSERT_TRUE(s_handoff->finish());
  TEST_ASSERT_TRUE(s_handoff->done());
  TEST_ASSERT_FALSE(s_handoff->ask());
  s_handoff->take();
  TEST_ASSERT_FALSE(s_handoff->done());
  TEST_ASSERT_TRUE(idle());
}

// drop before the claim: Asked -> Idle, and the owner finds nothing to claim (the request is never carried out).
void test_drop_before_claim()
{
  TEST_ASSERT_TRUE(s_handoff->ask());
  TEST_ASSERT_TRUE(s_handoff->drop());
  TEST_ASSERT_FALSE(s_handoff->claim());
  TEST_ASSERT_TRUE(idle());
}

// drop after the claim fails: the owner carries the request out, so the asker must not report it as not done; the
// owner's finish still answers it.
void test_drop_after_claim_refused()
{
  TEST_ASSERT_TRUE(s_handoff->ask());
  TEST_ASSERT_TRUE(s_handoff->claim());
  TEST_ASSERT_FALSE(s_handoff->drop());
  TEST_ASSERT_TRUE(s_handoff->finish());
  TEST_ASSERT_TRUE(s_handoff->done());
}

// abandon while claimed: Claimed -> Abandoned; the slot stays busy (no new ask) until finish, which reports that
// nobody waits and frees it.
void test_abandon_while_claimed()
{
  TEST_ASSERT_TRUE(s_handoff->ask());
  TEST_ASSERT_TRUE(s_handoff->claim());
  TEST_ASSERT_TRUE(s_handoff->abandon());
  TEST_ASSERT_FALSE(s_handoff->ask());
  TEST_ASSERT_FALSE(s_handoff->done());
  TEST_ASSERT_FALSE(s_handoff->abandon());
  TEST_ASSERT_FALSE(s_handoff->finish());
  TEST_ASSERT_FALSE(s_handoff->done());
  TEST_ASSERT_TRUE(idle());
}

// abandon after the owner finished fails: the answer is ready and the asker takes it.
void test_abandon_after_finish_refused()
{
  TEST_ASSERT_TRUE(s_handoff->ask());
  TEST_ASSERT_TRUE(s_handoff->claim());
  TEST_ASSERT_TRUE(s_handoff->finish());
  TEST_ASSERT_FALSE(s_handoff->abandon());
  TEST_ASSERT_TRUE(s_handoff->done());
}

// abandon of an unclaimed request fails and leaves it open (the asker drops it instead).
void test_abandon_unclaimed_refused()
{
  TEST_ASSERT_TRUE(s_handoff->ask());
  TEST_ASSERT_FALSE(s_handoff->abandon());
  TEST_ASSERT_TRUE(s_handoff->claim());
}

// finish without a claim changes nothing: idle stays idle, an open request stays claimable.
void test_finish_without_claim()
{
  TEST_ASSERT_FALSE(s_handoff->finish());
  TEST_ASSERT_TRUE(idle());
  TEST_ASSERT_TRUE(s_handoff->ask());
  TEST_ASSERT_FALSE(s_handoff->finish());
  TEST_ASSERT_FALSE(s_handoff->done());
  TEST_ASSERT_TRUE(s_handoff->claim());
}

// take only ends a Done request: on an idle slot it changes nothing, an open request stays claimable.
void test_take_only_when_done()
{
  s_handoff->take();
  TEST_ASSERT_TRUE(idle());
  TEST_ASSERT_TRUE(s_handoff->ask());
  s_handoff->take();
  TEST_ASSERT_TRUE(s_handoff->claim());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_fresh_is_idle);
  RUN_TEST(test_ask_once);
  RUN_TEST(test_answered_path);
  RUN_TEST(test_drop_before_claim);
  RUN_TEST(test_drop_after_claim_refused);
  RUN_TEST(test_abandon_while_claimed);
  RUN_TEST(test_abandon_after_finish_refused);
  RUN_TEST(test_abandon_unclaimed_refused);
  RUN_TEST(test_finish_without_claim);
  RUN_TEST(test_take_only_when_done);
  return UNITY_END();
}
