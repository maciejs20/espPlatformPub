// Tests of lib/web/asset_cache: the Cache-Control value of a page file and the v value of the query.
// Run: pio test -e native -f native/web/test_asset_cache

#include <unity.h>

#include <cstdint>
#include <string>
#include <string_view>

#include "asset_cache.h"

using asset_cache::cache_control;
using asset_cache::is_html_type;
using asset_cache::kCacheControlBytes;
using asset_cache::query_value;

namespace
{

constexpr std::string_view kHash = "0123456789ab";
constexpr std::uint32_t kDay = 86400;

// The value for a file of the page set, as handle_asset asks for it from a whole query.
std::string value_for_query(std::string_view query, bool is_html = false, std::uint32_t max_age_s = kDay)
{
  char out[kCacheControlBytes];
  cache_control(is_html, query_value(query, "v"), kHash, max_age_s, out);
  return out;
}

// Asserts the C++ strings are equal.
void assert_text(const std::string &expected, const std::string &actual)
{
  TEST_ASSERT_EQUAL_STRING(expected.c_str(), actual.c_str());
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

// The current hash with a lifetime on a file that is not HTML: long lifetime, exact text.
void test_current_version_gets_lifetime()
{
  assert_text("max-age=86400, immutable", value_for_query("v=0123456789ab"));
}

// Lifetime 0 is the behaviour without the feature, also with the current hash.
void test_max_age_zero_revalidates()
{
  assert_text("no-cache", value_for_query("v=0123456789ab", false, 0));
}

// The smallest lifetime.
void test_max_age_one()
{
  assert_text("max-age=1, immutable", value_for_query("v=0123456789ab", false, 1));
}

// The largest lifetime fills the buffer exactly.
void test_max_age_maximum_fits()
{
  const std::string text = value_for_query("v=0123456789ab", false, UINT32_MAX);
  assert_text("max-age=4294967295, immutable", text);
  TEST_ASSERT_EQUAL_UINT(kCacheControlBytes - 1, text.size());
}

// An HTML page always revalidates, so it can name a new page set.
void test_html_revalidates_with_current_version()
{
  assert_text("no-cache", value_for_query("v=0123456789ab", true));
}

// No query at all.
void test_empty_query_revalidates()
{
  assert_text("no-cache", value_for_query(""));
}

// A query without the parameter, as the retry of a style sheet asks.
void test_missing_version_revalidates()
{
  assert_text("no-cache", value_for_query("try=1"));
}

// A reference from an older page set.
void test_old_version_revalidates()
{
  assert_text("no-cache", value_for_query("v=ba9876543210"));
}

// One character below and above the hash length.
void test_version_length_around_hash_revalidates()
{
  assert_text("no-cache", value_for_query("v=0123456789a"));
  assert_text("no-cache", value_for_query("v=0123456789abc"));
}

// Far longer than any buffer of the server.
void test_too_long_query_revalidates()
{
  assert_text("no-cache", value_for_query("v=" + std::string(4096, 'a')));
  assert_text("no-cache", value_for_query(std::string(4096, 'x') + "&v=" + std::string(4096, 'a')));
}

// A second parameter does not hide the version, on either side: the retry of a script.
void test_version_beside_other_parameter()
{
  assert_text("max-age=86400, immutable", value_for_query("v=0123456789ab&try=2"));
  assert_text("max-age=86400, immutable", value_for_query("try=2&v=0123456789ab"));
}

// Malformed forms never match: no value, no '=', other name, other case, encoded, trailing text.
void test_malformed_query_revalidates()
{
  for (const std::string_view query :
       {"v", "v=", "=0123456789ab", "vv=0123456789ab", "xv=0123456789ab", "V=0123456789ab", "v=0123456789AB",
        "v=0123456789a%62", "v=0123456789ab?try=1", "&", "&&v", "v =1"})
  {
    assert_text("no-cache", value_for_query(query));
  }
}

// The first of two values decides, as the URI gives it.
void test_first_version_decides()
{
  assert_text("no-cache", value_for_query("v=old&v=0123456789ab"));
}

// An empty version does not match an empty hash.
void test_empty_version_never_matches_empty_hash()
{
  char out[kCacheControlBytes];
  cache_control(false, "", "", kDay, out);
  TEST_ASSERT_EQUAL_STRING("no-cache", out);
}

// query_value: exact value, empty for an absent key, a key only as a whole name.
void test_query_value_exact()
{
  assert_text("b", std::string(query_value("a=b&c=d", "a")));
  assert_text("d", std::string(query_value("a=b&c=d", "c")));
  assert_text("", std::string(query_value("a=b&c=d", "e")));
  assert_text("", std::string(query_value("aa=b", "a")));
  assert_text("", std::string(query_value("", "a")));
  assert_text("x=y", std::string(query_value("a=x=y", "a")));
}

// is_html_type: the generator's page type only.
void test_is_html_type()
{
  TEST_ASSERT_TRUE(is_html_type("text/html; charset=utf-8"));
  TEST_ASSERT_FALSE(is_html_type("text/css; charset=utf-8"));
  TEST_ASSERT_FALSE(is_html_type("application/javascript; charset=utf-8"));
  TEST_ASSERT_FALSE(is_html_type("image/svg+xml"));
  TEST_ASSERT_FALSE(is_html_type(""));
}

int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_current_version_gets_lifetime);
  RUN_TEST(test_max_age_zero_revalidates);
  RUN_TEST(test_max_age_one);
  RUN_TEST(test_max_age_maximum_fits);
  RUN_TEST(test_html_revalidates_with_current_version);
  RUN_TEST(test_empty_query_revalidates);
  RUN_TEST(test_missing_version_revalidates);
  RUN_TEST(test_old_version_revalidates);
  RUN_TEST(test_version_length_around_hash_revalidates);
  RUN_TEST(test_too_long_query_revalidates);
  RUN_TEST(test_version_beside_other_parameter);
  RUN_TEST(test_malformed_query_revalidates);
  RUN_TEST(test_first_version_decides);
  RUN_TEST(test_empty_version_never_matches_empty_hash);
  RUN_TEST(test_query_value_exact);
  RUN_TEST(test_is_html_type);
  return UNITY_END();
}
