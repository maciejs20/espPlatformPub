// Tests of src/web/ota_texts.h: the default refusal texts of the firmware upload are neutral English and a product's
// text replaces one field only.
// Run: pio test -e native -f native/web/test_ota_texts

#include <unity.h>

#include "web/ota_texts.h"

namespace
{
// True when `text` is non-empty and plain ASCII: no product language in the shared defaults.
bool neutral(const char *text)
{
  if (text == nullptr || text[0] == '\0')
  {
    return false;
  }
  for (const char *c = text; *c != '\0'; ++c)
  {
    if (static_cast<unsigned char>(*c) >= 0x80u)
    {
      return false;
    }
  }
  return true;
}
} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Every default is set and ASCII.
void test_defaults_are_neutral()
{
  const web::OtaTexts t{};
  const char *const all[] = {t.too_short,  t.bad_header,   t.no_app_desc, t.write_failed, t.corrupt,
                             t.check_failed, t.boot_failed, t.no_length,  t.no_partition, t.too_big,
                             t.busy,       t.no_memory,    t.begin_failed, t.no_marker};
  TEST_ASSERT_EQUAL_UINT(sizeof(web::OtaTexts) / sizeof(const char *), sizeof(all) / sizeof(all[0]));
  for (const char *text : all)
  {
    TEST_ASSERT_TRUE(neutral(text));
  }
}

// A text set by name replaces that field and leaves the others at their defaults.
void test_a_product_text_replaces_one_field()
{
  constexpr web::OtaTexts product{.busy = "aktualizacja"};
  TEST_ASSERT_EQUAL_STRING("aktualizacja", product.busy);
  TEST_ASSERT_EQUAL_STRING("file too short", product.too_short);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_defaults_are_neutral);
  RUN_TEST(test_a_product_text_replaces_one_field);
  return UNITY_END();
}
