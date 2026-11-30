// Native tests of lib/core/core_seq_copy (seq_copy::write / seq_copy::read: a consistent copy without the writer
// lock).  Run: pio test -e native -f native/core/test_seq_copy

#include <unity.h>

#include "seq_copy.h"

#include <atomic>
#include <cstdint>

namespace
{

// Protected test object: two fields a torn copy would mix.
struct Pair
{
  uint32_t a = 0;
  uint32_t b = 0;
};

std::atomic<uint32_t> s_seq{0};
Pair s_obj;
int s_waits = 0;

// Counts the waits of a failed read attempt.
void count_wait()
{
  ++s_waits;
}

} // namespace

// Resets the counter, the object and the wait count.
void setUp()
{
  s_seq.store(0);
  s_obj = Pair{};
  s_waits = 0;
}

// Nothing to release.
void tearDown()
{
}

// A write changes the object and leaves the counter even, two steps further.
void test_write_advances_counter_by_two()
{
  seq_copy::write(s_seq, [] { s_obj = Pair{1, 2}; });
  TEST_ASSERT_EQUAL_UINT32(2, s_seq.load());
  TEST_ASSERT_EQUAL_UINT32(1, s_obj.a);
  seq_copy::write(s_seq, [] { s_obj.b = 7; });
  TEST_ASSERT_EQUAL_UINT32(4, s_seq.load());
}

// The counter is odd while the writer's change runs.
void test_counter_odd_during_write()
{
  uint32_t inside = 0;
  seq_copy::write(s_seq, [&] { inside = s_seq.load(); });
  TEST_ASSERT_EQUAL_UINT32(1, inside);
}

// A stable object is copied at the first attempt, without a wait.
void test_read_stable_copies_at_once()
{
  seq_copy::write(s_seq, [] { s_obj = Pair{5, 6}; });
  Pair got;
  TEST_ASSERT_TRUE(seq_copy::read(s_seq, s_obj, got, 3, count_wait));
  TEST_ASSERT_EQUAL_UINT32(5, got.a);
  TEST_ASSERT_EQUAL_UINT32(6, got.b);
  TEST_ASSERT_EQUAL_INT(0, s_waits);
}

// A read while the writer is inside its change fails after every try, with one wait per try.
void test_read_during_write_fails_after_tries()
{
  bool ok = true;
  seq_copy::write(s_seq, [&] {
    Pair got;
    ok = seq_copy::read(s_seq, s_obj, got, 3, count_wait);
  });
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_EQUAL_INT(3, s_waits);
}

// Zero tries never copies.
void test_read_zero_tries_fails()
{
  Pair got{9, 9};
  TEST_ASSERT_FALSE(seq_copy::read(s_seq, s_obj, got, 0, count_wait));
  TEST_ASSERT_EQUAL_UINT32(9, got.a);
  TEST_ASSERT_EQUAL_INT(0, s_waits);
}

// A writer that finishes during the wait lets the next attempt succeed with the new value.
void test_read_succeeds_after_writer_finishes()
{
  s_seq.store(1); // a writer is inside its change
  s_obj = Pair{3, 4};
  Pair got;
  const bool ok = seq_copy::read(s_seq, s_obj, got, 2, [] {
    ++s_waits;
    s_seq.store(2); // the writer finished
  });
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_EQUAL_INT(1, s_waits);
  TEST_ASSERT_EQUAL_UINT32(3, got.a);
  TEST_ASSERT_EQUAL_UINT32(4, got.b);
}

// Unity entry point.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_write_advances_counter_by_two);
  RUN_TEST(test_counter_odd_during_write);
  RUN_TEST(test_read_stable_copies_at_once);
  RUN_TEST(test_read_during_write_fails_after_tries);
  RUN_TEST(test_read_zero_tries_fails);
  RUN_TEST(test_read_succeeds_after_writer_finishes);
  return UNITY_END();
}
