// Tests of lib/web/json_buf: exact JSON.stringify escapes, numbers, literals and the overflow at the buffer limit.
// Run: pio test -e native -f native/web/test_json_buf
#include <cstring>
#include <json_buf.h>
#include <string_view>
#include <unity.h>

using namespace std::string_view_literals;

namespace
{

// Output buffer, filled with a marker before each test.
char s_buf[96];

} // namespace

// Fills the buffer with a marker.
void setUp()
{
  std::memset(s_buf, 'x', sizeof s_buf);
}

// Nothing to release.
void tearDown()
{
}

// The seven short escapes.
void test_short_escapes()
{
  json_buf::Writer w(s_buf, sizeof s_buf);
  w.string("\"\\\b\f\n\r\t"sv);
  TEST_ASSERT_EQUAL_STRING("\"\\\"\\\\\\b\\f\\n\\r\\t\"", w.c_str());
  TEST_ASSERT_FALSE(w.overflow());
}

// Other control bytes as lower-case \u00XX, NUL included; 0x1F the last, 0x20 and 0x7F as they are.
void test_control_escapes()
{
  json_buf::Writer w(s_buf, sizeof s_buf);
  w.string("\x00\x01\x0b\x1f\x20\x7f"sv);
  TEST_ASSERT_EQUAL_STRING("\"\\u0000\\u0001\\u000b\\u001f \x7f\"", w.c_str());
}

// '/', UTF-8 bytes and U+2028 are not escaped.
void test_not_escaped()
{
  json_buf::Writer w(s_buf, sizeof s_buf);
  w.string("a/\xC4\x85\xE2\x80\xA8"sv);
  TEST_ASSERT_EQUAL_STRING("\"a/\xC4\x85\xE2\x80\xA8\"", w.c_str());
}

// A whole object with raw punctuation, numbers at their limits and literals.
void test_object()
{
  json_buf::Writer w(s_buf, sizeof s_buf);
  w.raw("{\"a\":");
  w.integer(INT64_MIN);
  w.raw(",\"b\":");
  w.unsigned_integer(UINT64_MAX);
  w.raw(",\"c\":");
  w.boolean(true);
  w.raw(",\"d\":");
  w.boolean(false);
  w.raw("}");
  TEST_ASSERT_EQUAL_STRING("{\"a\":-9223372036854775808,\"b\":18446744073709551615,\"c\":true,\"d\":false}",
                           w.c_str());
  TEST_ASSERT_EQUAL_UINT(std::strlen(w.c_str()), w.length());
}

// Text of cap - 1 bytes fits; one more byte overflows, keeps what fitted and drops later writes.
void test_overflow_at_limit()
{
  json_buf::Writer fit(s_buf, 4);
  fit.raw("abc");
  TEST_ASSERT_FALSE(fit.overflow());
  TEST_ASSERT_EQUAL_STRING("abc", s_buf);
  json_buf::Writer over(s_buf, 4);
  over.raw("abcd");
  TEST_ASSERT_TRUE(over.overflow());
  TEST_ASSERT_EQUAL_STRING("abc", s_buf);
  over.raw("");
  TEST_ASSERT_TRUE(over.overflow());
  TEST_ASSERT_EQUAL_UINT(3, over.length());
  TEST_ASSERT_EQUAL_CHAR('x', s_buf[4]);
}

// An escape that does not fit whole overflows.
void test_overflow_in_escape()
{
  json_buf::Writer w(s_buf, 4);
  w.string("\n"sv);
  TEST_ASSERT_TRUE(w.overflow());
  TEST_ASSERT_EQUAL_STRING("\"\\n", s_buf);
}

// No buffer: overflowed from the start, empty text, nothing written.
void test_no_buffer()
{
  json_buf::Writer none(nullptr, 10);
  TEST_ASSERT_TRUE(none.overflow());
  TEST_ASSERT_EQUAL_STRING("", none.c_str());
  json_buf::Writer zero(s_buf, 0);
  zero.raw("a");
  TEST_ASSERT_TRUE(zero.overflow());
  TEST_ASSERT_EQUAL_CHAR('x', s_buf[0]);
}

// The escape table: the seven letters, 0 for the rest.
void test_escape_letter()
{
  TEST_ASSERT_EQUAL_CHAR('n', json_buf::escape_letter('\n'));
  TEST_ASSERT_EQUAL_CHAR('"', json_buf::escape_letter('"'));
  TEST_ASSERT_EQUAL_CHAR(0, json_buf::escape_letter('/'));
  TEST_ASSERT_EQUAL_CHAR(0, json_buf::escape_letter('\x01'));
}

// Runs every case.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_short_escapes);
  RUN_TEST(test_control_escapes);
  RUN_TEST(test_not_escaped);
  RUN_TEST(test_object);
  RUN_TEST(test_overflow_at_limit);
  RUN_TEST(test_overflow_in_escape);
  RUN_TEST(test_no_buffer);
  RUN_TEST(test_escape_letter);
  return UNITY_END();
}
