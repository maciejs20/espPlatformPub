// Tests of lib/core/core_text text_blank: both blank sets, both trims, all_digits and hex_value at their boundaries.
// Run: pio test -e native -f native/core/test_text_blank
#include <string_view>
#include <text_blank.h>
#include <unity.h>

using namespace std::string_view_literals;

// No state to reset.
void setUp()
{
}

// Nothing to release.
void tearDown()
{
}

// The ASCII set is exactly space and \t-\r.
void test_ascii_blank_set()
{
  int count = 0;
  for (int c = 0; c < 256; ++c)
  {
    count += core_text::is_ascii_blank(static_cast<char>(c)) ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_INT(6, count);
  TEST_ASSERT_TRUE(core_text::is_ascii_blank(' '));
  TEST_ASSERT_TRUE(core_text::is_ascii_blank('\t'));
  TEST_ASSERT_TRUE(core_text::is_ascii_blank('\r'));
  TEST_ASSERT_FALSE(core_text::is_ascii_blank('\x08'));
  TEST_ASSERT_FALSE(core_text::is_ascii_blank('\x0E'));
}

// The JS set holds its 25 code points below U+10000 and nothing else.
void test_js_blank_set()
{
  int count = 0;
  for (std::uint32_t cp = 0; cp < 0x110000u; ++cp)
  {
    count += core_text::is_js_blank(cp) ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_INT(25, count);
  TEST_ASSERT_TRUE(core_text::is_js_blank(0xFEFFu));
  TEST_ASSERT_TRUE(core_text::is_js_blank(0x200Au));
  TEST_ASSERT_FALSE(core_text::is_js_blank(0x200Bu));
  TEST_ASSERT_FALSE(core_text::is_js_blank(0x85u));
}

// ASCII trim removes both ends only.
void test_trim_ascii()
{
  TEST_ASSERT_TRUE(core_text::trim_ascii_view(" \t a b \r\n"sv) == "a b"sv);
  TEST_ASSERT_TRUE(core_text::trim_ascii_view(" \v\f "sv).empty());
  TEST_ASSERT_TRUE(core_text::trim_ascii_view(""sv).empty());
  TEST_ASSERT_TRUE(core_text::trim_ascii_view("\xC2\xA0x"sv) == "\xC2\xA0x"sv);
}

// JS trim removes multi-byte blanks at both ends and keeps inner ones.
void test_trim_js()
{
  TEST_ASSERT_TRUE(core_text::trim_js_view("\xC2\xA0\xE3\x80\x80 a\xE2\x80\xA8" "b\xEF\xBB\xBF\xE2\x80\xA9"sv) ==
                   "a\xE2\x80\xA8" "b"sv);
  TEST_ASSERT_TRUE(core_text::trim_js_view("\xE2\x80\x80\t"sv).empty());
  TEST_ASSERT_TRUE(core_text::trim_js_view(""sv).empty());
}

// JS trim stops at an invalid byte and at a non-blank multi-byte character.
void test_trim_js_stops()
{
  TEST_ASSERT_TRUE(core_text::trim_js_view(" \xA0 "sv) == "\xA0"sv);
  TEST_ASSERT_TRUE(core_text::trim_js_view(" \xE2\x80\x8B "sv) == "\xE2\x80\x8B"sv);
}

// all_digits: empty false, digits true, any other byte false.
void test_all_digits()
{
  TEST_ASSERT_FALSE(core_text::all_digits(""sv));
  TEST_ASSERT_TRUE(core_text::all_digits("0"sv));
  TEST_ASSERT_TRUE(core_text::all_digits("0123456789"sv));
  TEST_ASSERT_FALSE(core_text::all_digits("12a"sv));
  TEST_ASSERT_FALSE(core_text::all_digits("/"sv));
  TEST_ASSERT_FALSE(core_text::all_digits(":"sv));
  TEST_ASSERT_FALSE(core_text::all_digits("-1"sv));
}

// hex_value at each range boundary.
void test_hex_value()
{
  TEST_ASSERT_EQUAL_INT(0, core_text::hex_value('0'));
  TEST_ASSERT_EQUAL_INT(9, core_text::hex_value('9'));
  TEST_ASSERT_EQUAL_INT(10, core_text::hex_value('a'));
  TEST_ASSERT_EQUAL_INT(15, core_text::hex_value('f'));
  TEST_ASSERT_EQUAL_INT(10, core_text::hex_value('A'));
  TEST_ASSERT_EQUAL_INT(15, core_text::hex_value('F'));
  TEST_ASSERT_EQUAL_INT(-1, core_text::hex_value('/'));
  TEST_ASSERT_EQUAL_INT(-1, core_text::hex_value(':'));
  TEST_ASSERT_EQUAL_INT(-1, core_text::hex_value('g'));
  TEST_ASSERT_EQUAL_INT(-1, core_text::hex_value('G'));
  TEST_ASSERT_EQUAL_INT(-1, core_text::hex_value('@'));
  TEST_ASSERT_EQUAL_INT(-1, core_text::hex_value('`'));
}

// Runs every case.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_ascii_blank_set);
  RUN_TEST(test_js_blank_set);
  RUN_TEST(test_trim_ascii);
  RUN_TEST(test_trim_js);
  RUN_TEST(test_trim_js_stops);
  RUN_TEST(test_all_digits);
  RUN_TEST(test_hex_value);
  return UNITY_END();
}
