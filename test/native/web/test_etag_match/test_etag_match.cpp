// Tests of lib/web/etag_match: the If-None-Match decision of a revalidated JSON reply (RFC 9110 13.1.2).
// Run: pio test -e native -f native/web/test_etag_match

#include <unity.h>

#include <string>
#include <string_view>

#include "etag_match.h"

using etag_match::if_none_match;
using etag_match::kHeaderBytes;
using etag_match::valid;

namespace
{

// The ETag of the reply in most tests, as a product sends it.
constexpr std::string_view kEtag = "\"3f2a\"";

// An If-None-Match value of exactly `len` characters: the ETag of the reply after blanks.
std::string header_of_length(std::size_t len)
{
  return std::string(len - kEtag.size(), ' ') + std::string(kEtag);
}

} // namespace

// No state to reset.
void setUp()
{
}

// Nothing to remove.
void tearDown()
{
}

// The same strong tag matches.
void test_exact_strong_match()
{
  TEST_ASSERT_TRUE(if_none_match("\"3f2a\"", kEtag));
}

// Another tag, a prefix and a longer tag do not match.
void test_other_tag_no_match()
{
  TEST_ASSERT_FALSE(if_none_match("\"3f2b\"", kEtag));
  TEST_ASSERT_FALSE(if_none_match("\"3f2\"", kEtag));
  TEST_ASSERT_FALSE(if_none_match("\"3f2a0\"", kEtag));
}

// The opaque tag compares case-sensitively.
void test_case_sensitive()
{
  TEST_ASSERT_FALSE(if_none_match("\"3F2A\"", kEtag));
}

// A list matches with the tag first, in the middle and last, with or without spaces and tabs.
void test_list_positions()
{
  TEST_ASSERT_TRUE(if_none_match("\"3f2a\", \"x\"", kEtag));
  TEST_ASSERT_TRUE(if_none_match("\"x\",\"3f2a\",\"y\"", kEtag));
  TEST_ASSERT_TRUE(if_none_match("\"x\" ,\t\"3f2a\"", kEtag));
  TEST_ASSERT_FALSE(if_none_match("\"x\", \"y\"", kEtag));
}

// Empty list elements and blanks around the value are allowed.
void test_list_empty_elements()
{
  TEST_ASSERT_TRUE(if_none_match(" , ,\"3f2a\",, ", kEtag));
}

// Weak comparison: W/ on the header side, on the reply side or on both still matches.
void test_weak_comparison()
{
  TEST_ASSERT_TRUE(if_none_match("W/\"3f2a\"", kEtag));
  TEST_ASSERT_TRUE(if_none_match("\"3f2a\"", "W/\"3f2a\""));
  TEST_ASSERT_TRUE(if_none_match("W/\"3f2a\"", "W/\"3f2a\""));
  TEST_ASSERT_TRUE(if_none_match("\"x\", W/\"3f2a\"", kEtag));
}

// A lower-case w/ is not the weak prefix: the header is malformed.
void test_lower_case_weak_prefix_malformed()
{
  TEST_ASSERT_FALSE(if_none_match("w/\"3f2a\"", kEtag));
}

// "*" alone matches any current reply, also with blanks; inside a list it is malformed.
void test_star()
{
  TEST_ASSERT_TRUE(if_none_match("*", kEtag));
  TEST_ASSERT_TRUE(if_none_match(" * ", kEtag));
  TEST_ASSERT_FALSE(if_none_match("*, \"3f2a\"", kEtag));
  TEST_ASSERT_FALSE(if_none_match("**", kEtag));
}

// An empty or blank header and a list of only commas never match.
void test_empty_header()
{
  TEST_ASSERT_FALSE(if_none_match("", kEtag));
  TEST_ASSERT_FALSE(if_none_match("  \t", kEtag));
  TEST_ASSERT_FALSE(if_none_match(",,", kEtag));
}

// A malformed element anywhere drops the whole list, also after a matching element.
void test_malformed_header()
{
  TEST_ASSERT_FALSE(if_none_match("3f2a", kEtag));
  TEST_ASSERT_FALSE(if_none_match("\"3f2a", kEtag));
  TEST_ASSERT_FALSE(if_none_match("3f2a\"", kEtag));
  TEST_ASSERT_FALSE(if_none_match("\"3f2a\"x", kEtag));
  TEST_ASSERT_FALSE(if_none_match("\"3f2a\" \"x\"", kEtag));
  TEST_ASSERT_FALSE(if_none_match("\"3f2a\", x", kEtag));
  TEST_ASSERT_FALSE(if_none_match("\"3f 2a\"", "\"3f 2a\""));
  TEST_ASSERT_FALSE(if_none_match("W/", kEtag));
  TEST_ASSERT_FALSE(if_none_match("\"", kEtag));
}

// A quoted tag may hold a comma (an etagc character): the list is not cut inside the quotes.
void test_comma_inside_tag()
{
  TEST_ASSERT_TRUE(if_none_match("\"a,b\"", "\"a,b\""));
  TEST_ASSERT_TRUE(if_none_match("\"x\", \"a,b\"", "\"a,b\""));
  TEST_ASSERT_FALSE(if_none_match("\"a,b\"", "\"a\""));
}

// A control character inside the quotes makes the header malformed.
void test_control_character_malformed()
{
  TEST_ASSERT_FALSE(if_none_match("\"3f\x01" "2a\"", "\"3f2a\""));
  TEST_ASSERT_FALSE(if_none_match("\"3f\x7f" "2a\"", "\"3f2a\""));
}

// The longest readable header matches; one character more (it cannot have come whole from the buffer) and anything
// longer never does.
void test_header_length_limit()
{
  TEST_ASSERT_TRUE(if_none_match(header_of_length(kHeaderBytes - 1), kEtag));
  TEST_ASSERT_FALSE(if_none_match(header_of_length(kHeaderBytes), kEtag));
  TEST_ASSERT_FALSE(if_none_match(header_of_length(kHeaderBytes + 1), kEtag));
}

// An invalid reply ETag never matches, not even "*".
void test_invalid_reply_etag()
{
  TEST_ASSERT_FALSE(if_none_match("*", ""));
  TEST_ASSERT_FALSE(if_none_match("3f2a", "3f2a"));
  TEST_ASSERT_FALSE(if_none_match("*", "W/"));
}

// The empty opaque tag is a valid entity tag and matches itself.
void test_empty_opaque_tag()
{
  TEST_ASSERT_TRUE(if_none_match("\"\"", "\"\""));
  TEST_ASSERT_FALSE(if_none_match("\"\"", kEtag));
}

// valid(): strong, weak and the empty tag pass; unquoted, half quoted, inner quote, blank and bytes past 0x7F.
void test_valid()
{
  TEST_ASSERT_TRUE(valid("\"3f2a\""));
  TEST_ASSERT_TRUE(valid("W/\"3f2a\""));
  TEST_ASSERT_TRUE(valid("\"\""));
  TEST_ASSERT_TRUE(valid("\"\xc5\x82\""));
  TEST_ASSERT_FALSE(valid(""));
  TEST_ASSERT_FALSE(valid("3f2a"));
  TEST_ASSERT_FALSE(valid("\"3f2a"));
  TEST_ASSERT_FALSE(valid("\"3f\"2a\""));
  TEST_ASSERT_FALSE(valid("\" \""));
  TEST_ASSERT_FALSE(valid("W/3f2a"));
  TEST_ASSERT_FALSE(valid("\"3f2a\" "));
}

int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_exact_strong_match);
  RUN_TEST(test_other_tag_no_match);
  RUN_TEST(test_case_sensitive);
  RUN_TEST(test_list_positions);
  RUN_TEST(test_list_empty_elements);
  RUN_TEST(test_weak_comparison);
  RUN_TEST(test_lower_case_weak_prefix_malformed);
  RUN_TEST(test_star);
  RUN_TEST(test_empty_header);
  RUN_TEST(test_malformed_header);
  RUN_TEST(test_comma_inside_tag);
  RUN_TEST(test_control_character_malformed);
  RUN_TEST(test_header_length_limit);
  RUN_TEST(test_invalid_reply_etag);
  RUN_TEST(test_empty_opaque_tag);
  RUN_TEST(test_valid);
  return UNITY_END();
}
