// Native tests of the seen-images list and crash_escalation::dump_is_foreign (lib/core/crash_escalation): a core dump
// of an image that never ran on this device under this product.
// Run: pio test -e native -f native/core/test_dump_foreign

#include <unity.h>

#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "crash_escalation.h"

using namespace crash_escalation;

namespace
{
SeenImages s_list;

// A list with the entries of `shas` (newest first).
SeenImages list_of(std::initializer_list<const char *> shas)
{
  SeenImages l{};
  for (const char *sha : shas)
  {
    std::strncpy(l.sha[l.count], sha, kShaLen);
    ++l.count;
  }
  return l;
}

// Asserts that `l` holds exactly `shas`, newest first.
void assert_list(const SeenImages &l, std::initializer_list<const char *> shas)
{
  TEST_ASSERT_EQUAL_UINT8(shas.size(), l.count);
  std::size_t i = 0;
  for (const char *sha : shas)
  {
    TEST_ASSERT_EQUAL_STRING(sha, l.sha[i++]);
  }
  TEST_ASSERT_TRUE(seen_images_valid(l));
}
} // namespace

// Empties the shared list.
void setUp()
{
  s_list = SeenImages{};
}

// No state to clean up.
void tearDown() {}

// An empty list: a dump of another SHA is foreign, of the running image not.
void test_empty_list()
{
  TEST_ASSERT_TRUE(dump_is_foreign("4cde66311", "9a01b2c3d", &s_list));
  TEST_ASSERT_FALSE(dump_is_foreign("9a01b2c3d", "9a01b2c3d", &s_list));
}

// A dump of an image in the list (previous version after OTA, rolled-back image) is not foreign.
void test_hit_in_list()
{
  s_list = list_of({"9a01b2c3d", "11112222a"});
  TEST_ASSERT_FALSE(dump_is_foreign("11112222a", "9a01b2c3d", &s_list));
}

// A dump of an image in neither the list nor the running one is foreign; the last character counts.
void test_miss()
{
  s_list = list_of({"9a01b2c3d", "11112222a"});
  TEST_ASSERT_TRUE(dump_is_foreign("11112222b", "9a01b2c3d", &s_list));
}

// SHA values of different length compare over the common prefix.
void test_common_prefix()
{
  TEST_ASSERT_FALSE(dump_is_foreign("4cde66311", "4cde663117ada70a", &s_list));
}

// Unknown dump SHA or unreadable list: never foreign.
void test_unknown_is_not_foreign()
{
  TEST_ASSERT_FALSE(dump_is_foreign("", "9a01b2c3d", &s_list));
  TEST_ASSERT_FALSE(dump_is_foreign(nullptr, "9a01b2c3d", &s_list));
  TEST_ASSERT_FALSE(dump_is_foreign("4cde66311", "9a01b2c3d", nullptr));
  TEST_ASSERT_TRUE(dump_is_foreign("4cde66311", nullptr, &s_list));
}

// Adding to an empty list stores the SHA cut to kShaLen characters.
void test_add_to_empty()
{
  TEST_ASSERT_TRUE(seen_images_add(s_list, "4cde663117ada70a"));
  assert_list(s_list, {"4cde66311"});
}

// Adding the newest entry again changes nothing (no NVS write at every boot).
void test_add_same_newest_unchanged()
{
  s_list = list_of({"aaaaaaaaa", "bbbbbbbbb"});
  TEST_ASSERT_FALSE(seen_images_add(s_list, "aaaaaaaaa"));
  assert_list(s_list, {"aaaaaaaaa", "bbbbbbbbb"});
}

// An older duplicate moves to the front; no second copy.
void test_add_duplicate_moves_front()
{
  s_list = list_of({"aaaaaaaaa", "bbbbbbbbb", "ccccccccc"});
  TEST_ASSERT_TRUE(seen_images_add(s_list, "ccccccccc"));
  assert_list(s_list, {"ccccccccc", "aaaaaaaaa", "bbbbbbbbb"});
}

// A full list drops its oldest entry for a new one.
void test_add_full_drops_oldest()
{
  s_list = list_of({"aaaaaaaaa", "bbbbbbbbb", "ccccccccc", "ddddddddd"});
  TEST_ASSERT_TRUE(seen_images_add(s_list, "eeeeeeeee"));
  assert_list(s_list, {"eeeeeeeee", "aaaaaaaaa", "bbbbbbbbb", "ccccccccc"});
}

// A full list with the new SHA already in it keeps four entries.
void test_add_full_duplicate()
{
  s_list = list_of({"aaaaaaaaa", "bbbbbbbbb", "ccccccccc", "ddddddddd"});
  TEST_ASSERT_TRUE(seen_images_add(s_list, "ddddddddd"));
  assert_list(s_list, {"ddddddddd", "aaaaaaaaa", "bbbbbbbbb", "ccccccccc"});
}

// An empty or missing SHA is not added.
void test_add_empty_sha()
{
  TEST_ASSERT_FALSE(seen_images_add(s_list, ""));
  TEST_ASSERT_FALSE(seen_images_add(s_list, nullptr));
  TEST_ASSERT_EQUAL_UINT8(0, s_list.count);
}

// A stored blob with a wrong count, an empty used entry, a used unused entry or a missing terminator is invalid.
void test_valid_rejects_malformed()
{
  TEST_ASSERT_TRUE(seen_images_valid(s_list));
  SeenImages l = list_of({"aaaaaaaaa"});
  l.count = 5;
  TEST_ASSERT_FALSE(seen_images_valid(l));
  l = list_of({"aaaaaaaaa"});
  l.count = 2;
  TEST_ASSERT_FALSE(seen_images_valid(l));
  l = list_of({"aaaaaaaaa"});
  std::strcpy(l.sha[3], "b");
  TEST_ASSERT_FALSE(seen_images_valid(l));
  l = list_of({"aaaaaaaaa"});
  std::memset(l.sha[0], 'a', kShaLen + 1);
  TEST_ASSERT_FALSE(seen_images_valid(l));
}

// An empty SHA (all-zero summary field) is not usable.
void test_sha_usable_empty()
{
  TEST_ASSERT_FALSE(sha_usable(""));
  TEST_ASSERT_FALSE(sha_usable(nullptr));
}

// A summary field of zero bytes copies as an empty string: not usable.
void test_sha_usable_zero_bytes()
{
  const char zeros[8] = {};
  char copy[9];
  std::snprintf(copy, sizeof copy, "%.*s", static_cast<int>(sizeof zeros), zeros);
  TEST_ASSERT_FALSE(sha_usable(copy));
}

// Lower and upper case hex digits are usable.
void test_sha_usable_hex()
{
  TEST_ASSERT_TRUE(sha_usable("0123456789abcdefABCDEF"));
}

// A non-hex character anywhere makes the SHA unusable.
void test_sha_usable_non_hex()
{
  TEST_ASSERT_FALSE(sha_usable("12ab\x01" "cd"));
  TEST_ASSERT_FALSE(sha_usable("12abg"));
  TEST_ASSERT_FALSE(sha_usable("g12ab"));
}

// Runs every test of this file.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_empty_list);
  RUN_TEST(test_hit_in_list);
  RUN_TEST(test_miss);
  RUN_TEST(test_common_prefix);
  RUN_TEST(test_unknown_is_not_foreign);
  RUN_TEST(test_add_to_empty);
  RUN_TEST(test_add_same_newest_unchanged);
  RUN_TEST(test_add_duplicate_moves_front);
  RUN_TEST(test_add_full_drops_oldest);
  RUN_TEST(test_add_full_duplicate);
  RUN_TEST(test_add_empty_sha);
  RUN_TEST(test_valid_rejects_malformed);
  RUN_TEST(test_sha_usable_empty);
  RUN_TEST(test_sha_usable_zero_bytes);
  RUN_TEST(test_sha_usable_hex);
  RUN_TEST(test_sha_usable_non_hex);
  return UNITY_END();
}
