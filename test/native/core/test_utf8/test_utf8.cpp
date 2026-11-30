// Tests of lib/core/core_text utf8: RFC 3629 validity at every range boundary, decoding, byte cuts and UTF-16 counts.
// Run: pio test -e native -f native/core/test_utf8
#include <string_view>
#include <unity.h>
#include <utf8.h>

using namespace std::string_view_literals;

// No state to reset.
void setUp()
{
}

// Nothing to release.
void tearDown()
{
}

// Lowest and highest code point of every length are valid.
void test_valid_range_ends()
{
  TEST_ASSERT_TRUE(core_text::utf8_valid(""sv));
  TEST_ASSERT_TRUE(core_text::utf8_valid("\x00\x7F"sv));
  TEST_ASSERT_TRUE(core_text::utf8_valid("\xC2\x80\xDF\xBF"sv));
  TEST_ASSERT_TRUE(core_text::utf8_valid("\xE0\xA0\x80\xEF\xBF\xBF"sv));
  TEST_ASSERT_TRUE(core_text::utf8_valid("\xED\x9F\xBF\xEE\x80\x80"sv));
  TEST_ASSERT_TRUE(core_text::utf8_valid("\xF0\x90\x80\x80\xF4\x8F\xBF\xBF"sv));
}

// Overlong forms of every length are rejected.
void test_overlong_rejected()
{
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xC0\x80"sv));
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xC1\xBF"sv));
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xE0\x9F\xBF"sv));
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xF0\x8F\xBF\xBF"sv));
}

// Surrogates U+D800 and U+DFFF are rejected.
void test_surrogates_rejected()
{
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xED\xA0\x80"sv));
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xED\xBF\xBF"sv));
}

// Code points above U+10FFFF and the bytes F5-FF are rejected.
void test_above_max_rejected()
{
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xF4\x90\x80\x80"sv));
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xF5\x80\x80\x80"sv));
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xFF"sv));
}

// A stray continuation byte, a cut sequence and a non-continuation inside a sequence are rejected.
void test_malformed_rejected()
{
  TEST_ASSERT_FALSE(core_text::utf8_valid("\x80"sv));
  TEST_ASSERT_FALSE(core_text::utf8_valid("a\xC4"sv));
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xE2\x82"sv));
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xE2\x41\x82"sv));
  TEST_ASSERT_FALSE(core_text::utf8_valid("\xF0\x9F\x98\x41"sv));
}

// char_len gives the sequence length, 0 past the end and at an invalid byte.
void test_char_len()
{
  constexpr std::string_view text = "a\xC4\x85\xE2\x82\xAC\xF0\x9F\x98\x80\x80"sv;
  TEST_ASSERT_EQUAL_UINT(1, core_text::utf8_char_len(text, 0));
  TEST_ASSERT_EQUAL_UINT(2, core_text::utf8_char_len(text, 1));
  TEST_ASSERT_EQUAL_UINT(3, core_text::utf8_char_len(text, 3));
  TEST_ASSERT_EQUAL_UINT(4, core_text::utf8_char_len(text, 6));
  TEST_ASSERT_EQUAL_UINT(0, core_text::utf8_char_len(text, 10));
  TEST_ASSERT_EQUAL_UINT(0, core_text::utf8_char_len(text, 11));
}

// next decodes every length and stops at the end and at an invalid byte without moving.
void test_next_decodes()
{
  constexpr std::string_view text = "a\xC4\x85\xE2\x82\xAC\xF0\x9F\x98\x80\xFF"sv;
  std::size_t pos = 0;
  std::uint32_t cp = 0;
  TEST_ASSERT_TRUE(core_text::utf8_next(text, pos, cp));
  TEST_ASSERT_EQUAL_HEX32(0x61, cp);
  TEST_ASSERT_TRUE(core_text::utf8_next(text, pos, cp));
  TEST_ASSERT_EQUAL_HEX32(0x105, cp);
  TEST_ASSERT_TRUE(core_text::utf8_next(text, pos, cp));
  TEST_ASSERT_EQUAL_HEX32(0x20AC, cp);
  TEST_ASSERT_TRUE(core_text::utf8_next(text, pos, cp));
  TEST_ASSERT_EQUAL_HEX32(0x1F600, cp);
  TEST_ASSERT_EQUAL_UINT(10, pos);
  TEST_ASSERT_FALSE(core_text::utf8_next(text, pos, cp));
  TEST_ASSERT_EQUAL_UINT(10, pos);
  TEST_ASSERT_EQUAL_HEX32(0x1F600, cp);
  pos = 11;
  TEST_ASSERT_FALSE(core_text::utf8_next(text, pos, cp));
  TEST_ASSERT_EQUAL_UINT(11, pos);
}

// A byte cut never splits a sequence: below, at and above each boundary of "aą€".
void test_cut_bytes()
{
  constexpr std::string_view text = "a\xC4\x85\xE2\x82\xAC"sv;
  TEST_ASSERT_EQUAL_UINT(0, core_text::utf8_cut(text, 0));
  TEST_ASSERT_EQUAL_UINT(1, core_text::utf8_cut(text, 1));
  TEST_ASSERT_EQUAL_UINT(1, core_text::utf8_cut(text, 2));
  TEST_ASSERT_EQUAL_UINT(3, core_text::utf8_cut(text, 3));
  TEST_ASSERT_EQUAL_UINT(3, core_text::utf8_cut(text, 5));
  TEST_ASSERT_EQUAL_UINT(6, core_text::utf8_cut(text, 6));
  TEST_ASSERT_EQUAL_UINT(6, core_text::utf8_cut(text, 100));
}

// An invalid byte is a character of one byte for a cut.
void test_cut_invalid_byte()
{
  TEST_ASSERT_EQUAL_UINT(1, core_text::utf8_cut("\xFF\xC4\x85"sv, 2));
  TEST_ASSERT_EQUAL_UINT(3, core_text::utf8_cut("\xFF\xC4\x85"sv, 3));
}

// UTF-16 length: astral 2, others 1, an invalid byte 1.
void test_utf16_length()
{
  TEST_ASSERT_EQUAL_UINT(0, core_text::utf16_length(""sv));
  TEST_ASSERT_EQUAL_UINT(3, core_text::utf16_length("a\xC4\x85\xE2\x82\xAC"sv));
  TEST_ASSERT_EQUAL_UINT(3, core_text::utf16_length("a\xF0\x9F\x98\x80"sv));
  TEST_ASSERT_EQUAL_UINT(2, core_text::utf16_length("\xFF\x80"sv));
}

// UTF-16 cut never splits a surrogate pair: below, at and above the pair.
void test_utf16_cut()
{
  constexpr std::string_view text = "a\xF0\x9F\x98\x80" "b"sv;
  TEST_ASSERT_EQUAL_UINT(0, core_text::utf16_cut(text, 0));
  TEST_ASSERT_EQUAL_UINT(1, core_text::utf16_cut(text, 1));
  TEST_ASSERT_EQUAL_UINT(1, core_text::utf16_cut(text, 2));
  TEST_ASSERT_EQUAL_UINT(5, core_text::utf16_cut(text, 3));
  TEST_ASSERT_EQUAL_UINT(6, core_text::utf16_cut(text, 4));
  TEST_ASSERT_EQUAL_UINT(6, core_text::utf16_cut(text, 9));
}

// Runs every case.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_valid_range_ends);
  RUN_TEST(test_overlong_rejected);
  RUN_TEST(test_surrogates_rejected);
  RUN_TEST(test_above_max_rejected);
  RUN_TEST(test_malformed_rejected);
  RUN_TEST(test_char_len);
  RUN_TEST(test_next_decodes);
  RUN_TEST(test_cut_bytes);
  RUN_TEST(test_cut_invalid_byte);
  RUN_TEST(test_utf16_length);
  RUN_TEST(test_utf16_cut);
  return UNITY_END();
}
