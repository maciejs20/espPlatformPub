// Native tests of lib/core/core_product_switch (cross-product switch decision and product data check, op. 2026-11-02).
// Run: pio test -e native -f native/core/test_product_switch

#include <unity.h>

#include <array>
#include <cstdint>
#include <string_view>

#include "product_switch_decide.h"

using product_switch::Action;
using product_switch::Decision;
using product_switch::Product;
using product_switch::Stored;

namespace
{
constexpr const char *kOwn = "alpha";
constexpr const char *kBetaNs[] = {"beta_a", "beta_b"};
constexpr const char *kBetaPaths[] = {"/cfg"};
constexpr const char *kGammaNs[] = {"gamma"};
constexpr const char *kGammaPaths[] = {"/g", "/g2.json"};
constexpr Product kOthers[] = {{"beta", kBetaNs, kBetaPaths}, {"gamma", kGammaNs, kGammaPaths}};

// Decides with the two test products.
Decision run(Stored stored, std::string_view id, std::uint32_t present)
{
  return product_switch::decide(stored, id, kOwn, kOthers, present);
}

// Asserts the whole decision.
void expect(const Decision &d, Action action, std::uint32_t mask, int stored_other)
{
  TEST_ASSERT_EQUAL_UINT8(static_cast<std::uint8_t>(action), static_cast<std::uint8_t>(d.action));
  TEST_ASSERT_EQUAL_HEX32(mask, d.erase_mask);
  TEST_ASSERT_EQUAL_INT(stored_other, d.stored_other);
}
} // namespace

static_assert(product_switch::valid_products(kOwn, kOthers), "test product data must be valid");

// No shared state to reset.
void setUp() {}

// Nothing to clean.
void tearDown() {}

// Stored id is ours: keep, also when another product's namespaces hold data.
void test_own_id_keeps()
{
  expect(run(Stored::Id, "alpha", 0), Action::Keep, 0, -1);
  expect(run(Stored::Id, "alpha", 0x3), Action::Keep, 0, -1);
}

// Stored id of another product: erase only that product, whatever else is present.
void test_other_id_erases_that_product()
{
  expect(run(Stored::Id, "beta", 0), Action::Erase, 0x1, 0);
  expect(run(Stored::Id, "gamma", 0x1), Action::Erase, 0x2, 1);
}

// No stored id, another product present: switch from a version without the id, erase the present ones.
void test_no_id_with_other_data_erases()
{
  expect(run(Stored::None, "", 0x1), Action::Erase, 0x1, -1);
  expect(run(Stored::None, "", 0x3), Action::Erase, 0x3, -1);
}

// No stored id and nothing of another product: first install or update from our older version.
void test_no_id_nothing_present_writes_id()
{
  expect(run(Stored::None, "", 0), Action::WriteId, 0, -1);
}

// Present bits beyond the listed products are ignored.
void test_present_mask_limited_to_products()
{
  expect(run(Stored::None, "", 0x4), Action::WriteId, 0, -1);
  expect(run(Stored::None, "", 0xFFFFFFFFu), Action::Erase, 0x3, -1);
}

// An id no product has acts like no id.
void test_unknown_id_acts_like_none()
{
  expect(run(Stored::Id, "delta", 0), Action::WriteId, 0, -1);
  expect(run(Stored::Id, "delta", 0x2), Action::Erase, 0x2, -1);
  expect(run(Stored::Id, "", 0), Action::WriteId, 0, -1);
}

// Unreadable id: retry, whatever is present.
void test_unreadable_retries()
{
  expect(run(Stored::Unreadable, "", 0), Action::Retry, 0, -1);
  expect(run(Stored::Unreadable, "beta", 0x3), Action::Retry, 0, -1);
}

// No other products at all: nothing to erase.
void test_no_others()
{
  const Decision d = product_switch::decide(Stored::None, "", kOwn, {}, 0xFFFFFFFFu);
  expect(d, Action::WriteId, 0, -1);
}

// kMaxOthers products: the full mask, and the last index is found.
void test_full_product_table()
{
  static const char *const ids[product_switch::kMaxOthers] = {
      "p00", "p01", "p02", "p03", "p04", "p05", "p06", "p07", "p08", "p09", "p10", "p11", "p12", "p13", "p14", "p15",
      "p16", "p17", "p18", "p19", "p20", "p21", "p22", "p23", "p24", "p25", "p26", "p27", "p28", "p29", "p30", "p31"};
  std::array<Product, product_switch::kMaxOthers> table{};
  for (std::size_t i = 0; i < table.size(); ++i)
  {
    table[i] = Product{ids[i], {}, {}};
  }
  TEST_ASSERT_TRUE(product_switch::valid_products(kOwn, table));
  expect(product_switch::decide(Stored::None, "", kOwn, table, 0xFFFFFFFFu), Action::Erase, 0xFFFFFFFFu, -1);
  expect(product_switch::decide(Stored::Id, "p31", kOwn, table, 0), Action::Erase, 0x80000000u, 31);
}

// Log names of every action.
void test_action_names()
{
  TEST_ASSERT_EQUAL_STRING("keep", product_switch::action_name(Action::Keep));
  TEST_ASSERT_EQUAL_STRING("write_id", product_switch::action_name(Action::WriteId));
  TEST_ASSERT_EQUAL_STRING("erase", product_switch::action_name(Action::Erase));
  TEST_ASSERT_EQUAL_STRING("retry", product_switch::action_name(Action::Retry));
  TEST_ASSERT_EQUAL_STRING("?", product_switch::action_name(static_cast<Action>(9)));
}

// Id length: null, empty, 1, 31 and 32 characters.
void test_valid_id_bounds()
{
  TEST_ASSERT_FALSE(product_switch::valid_id(nullptr));
  TEST_ASSERT_FALSE(product_switch::valid_id(""));
  TEST_ASSERT_TRUE(product_switch::valid_id("a"));
  TEST_ASSERT_TRUE(product_switch::valid_id("abcdefghijklmnopqrstuvwxyz01234"));
  TEST_ASSERT_FALSE(product_switch::valid_id("abcdefghijklmnopqrstuvwxyz012345"));
}

// Namespace: null, empty, 15 and 16 characters, the id namespace itself.
void test_valid_namespace_bounds()
{
  TEST_ASSERT_FALSE(product_switch::valid_namespace(nullptr));
  TEST_ASSERT_FALSE(product_switch::valid_namespace(""));
  TEST_ASSERT_TRUE(product_switch::valid_namespace("abcdefghijklmno"));
  TEST_ASSERT_FALSE(product_switch::valid_namespace("abcdefghijklmnop"));
  TEST_ASSERT_FALSE(product_switch::valid_namespace("plat_id"));
}

// Path: null, "/", no slash, "..", "//", 32 and 33 characters.
void test_valid_path_bounds()
{
  TEST_ASSERT_FALSE(product_switch::valid_path(nullptr));
  TEST_ASSERT_FALSE(product_switch::valid_path("/"));
  TEST_ASSERT_FALSE(product_switch::valid_path("cfg"));
  TEST_ASSERT_FALSE(product_switch::valid_path("/a/../b"));
  TEST_ASSERT_FALSE(product_switch::valid_path("/a//b"));
  TEST_ASSERT_TRUE(product_switch::valid_path("/a"));
  TEST_ASSERT_TRUE(product_switch::valid_path("/abcdefghijklmnopqrstuvwxyz01234"));
  TEST_ASSERT_FALSE(product_switch::valid_path("/abcdefghijklmnopqrstuvwxyz012345"));
}

// Product data: own id, an other id equal to ours, duplicate ids, bad names, too many products.
void test_valid_products_rejects()
{
  static const char *const bad_ns[] = {"plat_id"};
  static const char *const bad_path[] = {"/"};
  const Product same_as_own[] = {{"alpha", {}, {}}};
  const Product duplicate[] = {{"beta", {}, {}}, {"beta", {}, {}}};
  const Product with_bad_ns[] = {{"beta", bad_ns, {}}};
  const Product with_bad_path[] = {{"beta", {}, bad_path}};
  const Product with_bad_id[] = {{"", {}, {}}};
  TEST_ASSERT_FALSE(product_switch::valid_products(nullptr, kOthers));
  TEST_ASSERT_FALSE(product_switch::valid_products("alpha", same_as_own));
  TEST_ASSERT_FALSE(product_switch::valid_products("alpha", duplicate));
  TEST_ASSERT_FALSE(product_switch::valid_products("alpha", with_bad_ns));
  TEST_ASSERT_FALSE(product_switch::valid_products("alpha", with_bad_path));
  TEST_ASSERT_FALSE(product_switch::valid_products("alpha", with_bad_id));
  TEST_ASSERT_TRUE(product_switch::valid_products("alpha", {}));
  std::array<Product, product_switch::kMaxOthers + 1> too_many{};
  TEST_ASSERT_FALSE(product_switch::valid_products("alpha", too_many));
}

// Runs the tests of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_own_id_keeps);
  RUN_TEST(test_other_id_erases_that_product);
  RUN_TEST(test_no_id_with_other_data_erases);
  RUN_TEST(test_no_id_nothing_present_writes_id);
  RUN_TEST(test_present_mask_limited_to_products);
  RUN_TEST(test_unknown_id_acts_like_none);
  RUN_TEST(test_unreadable_retries);
  RUN_TEST(test_no_others);
  RUN_TEST(test_full_product_table);
  RUN_TEST(test_action_names);
  RUN_TEST(test_valid_id_bounds);
  RUN_TEST(test_valid_namespace_bounds);
  RUN_TEST(test_valid_path_bounds);
  RUN_TEST(test_valid_products_rejects);
  return UNITY_END();
}
