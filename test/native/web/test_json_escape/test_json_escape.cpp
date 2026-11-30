// Native tests of lib/web/json_buf (json_escape.h): a JSON string written byte for byte as JavaScript
// JSON.stringify writes it.
// Run with: pio test -e native -f native/web/test_json_escape

#include <unity.h>

#include <string>
#include <string_view>

#include "json_escape.h"
#include "json_escape_cases.h"

// Unity needs it; nothing to prepare.
void setUp()
{
}

// Unity needs it; nothing to clean.
void tearDown()
{
}

// Every control character, quote, backslash and a Polish letter as JSON.stringify writes them.
void test_quoted_every_control_character()
{
  const std::string text = json_escape::quoted(json_escape_cases::kText);
  TEST_ASSERT_EQUAL_STRING(std::string(json_escape_cases::kJson).c_str(), text.c_str());
}

// Bytes that need no escape stay as they are: '/', DEL and UTF-8 bytes above 0x7F.
void test_quoted_keeps_other_bytes()
{
  TEST_ASSERT_EQUAL_STRING("\"a/ \x7f\xc5\x82\"", json_escape::quoted("a/ \x7f\xc5\x82").c_str());
}

// The empty text is two quotes.
void test_quoted_empty()
{
  TEST_ASSERT_EQUAL_STRING("\"\"", json_escape::quoted("").c_str());
}

// write() hands the sink the escaped bytes without quotes.
void test_write_without_quotes()
{
  std::string out;
  json_escape::write("a\"\n", [&out](std::string_view part) { out += part; });
  TEST_ASSERT_EQUAL_STRING("a\\\"\\n", out.c_str());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_quoted_every_control_character);
  RUN_TEST(test_quoted_keeps_other_bytes);
  RUN_TEST(test_quoted_empty);
  RUN_TEST(test_write_without_quotes);
  return UNITY_END();
}
