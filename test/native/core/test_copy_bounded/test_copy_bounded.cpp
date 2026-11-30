// Tests of lib/core/core_text copy_bounded: same bytes as strncpy below, at and above the limit.
// Run: pio test -e native -f native/core/test_copy_bounded
#include <copy_bounded.h>
#include <cstring>
#include <unity.h>

namespace
{

// Field filled with a marker before each copy; byte 5 lies beyond the 5 bytes every test allows.
char s_field[6];

} // namespace

// Fills the field with the marker before each test.
void setUp()
{
  std::memset(s_field, 'x', sizeof s_field);
}

// Nothing to release.
void tearDown()
{
}

// A shorter text is copied and the rest of the n bytes is zero-filled; nothing beyond n changes.
void test_shorter_text_zero_fills_to_n()
{
  core_text::copy_bounded(s_field, "abc", 5);
  TEST_ASSERT_EQUAL_MEMORY("abc\0\0x", s_field, 6);
}

// A text one below the limit keeps one zero byte.
void test_text_below_limit_is_terminated()
{
  core_text::copy_bounded(s_field, "abcd", 5);
  TEST_ASSERT_EQUAL_MEMORY("abcd\0x", s_field, 6);
}

// A text of exactly n characters fills the field, without a terminator.
void test_text_at_limit_has_no_terminator()
{
  core_text::copy_bounded(s_field, "abcde", 5);
  TEST_ASSERT_EQUAL_MEMORY("abcdex", s_field, 6);
}

// A longer text is cut at n, without a terminator.
void test_text_above_limit_is_cut()
{
  core_text::copy_bounded(s_field, "abcdefgh", 5);
  TEST_ASSERT_EQUAL_MEMORY("abcdex", s_field, 6);
}

// An empty text zero-fills the n bytes.
void test_empty_text_zero_fills()
{
  core_text::copy_bounded(s_field, "", 5);
  TEST_ASSERT_EQUAL_MEMORY("\0\0\0\0\0x", s_field, 6);
}

// A zero limit changes nothing.
void test_zero_limit_changes_nothing()
{
  core_text::copy_bounded(s_field, "abc", 0);
  TEST_ASSERT_EQUAL_MEMORY("xxxxxx", s_field, 6);
}

// Runs every case.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_shorter_text_zero_fills_to_n);
  RUN_TEST(test_text_below_limit_is_terminated);
  RUN_TEST(test_text_at_limit_has_no_terminator);
  RUN_TEST(test_text_above_limit_is_cut);
  RUN_TEST(test_empty_text_zero_fills);
  RUN_TEST(test_zero_limit_changes_nothing);
  return UNITY_END();
}
