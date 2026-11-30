// Native tests of lib/core/core_boot_mark (erased NVS detection and the low NVS check, Z-870).
// Run: pio test -e native -f native/core/test_boot_mark

#include <unity.h>

#include "boot_mark.h"

using boot_mark::State;

// No shared state to reset.
void setUp() {}

// Nothing to clean.
void tearDown() {}

// Full classification table of the four inputs.
void test_classify_table()
{
  struct Row
  {
    bool nvs, fs, formatted, mounted;
    State want;
  };
  const Row rows[] = {
      {true, true, false, true, State::Normal},       {true, false, false, true, State::Normal},
      {true, false, true, true, State::Normal},       {true, false, false, false, State::Normal},
      {false, true, false, true, State::NvsErased},   {false, true, true, true, State::FirstStart},
      {false, false, false, true, State::FirstStart}, {false, false, true, true, State::FirstStart},
      {false, false, false, false, State::Unknown},   {false, true, false, false, State::Unknown},
  };
  for (const Row &r : rows)
  {
    TEST_ASSERT_EQUAL(static_cast<int>(r.want),
                      static_cast<int>(boot_mark::classify(r.nvs, r.fs, r.formatted, r.mounted)));
  }
}

// API names of every state.
void test_state_names()
{
  TEST_ASSERT_EQUAL_STRING("first_start", boot_mark::state_name(State::FirstStart));
  TEST_ASSERT_EQUAL_STRING("normal", boot_mark::state_name(State::Normal));
  TEST_ASSERT_EQUAL_STRING("nvs_erased", boot_mark::state_name(State::NvsErased));
  TEST_ASSERT_EQUAL_STRING("unknown", boot_mark::state_name(State::Unknown));
  TEST_ASSERT_EQUAL_STRING("unknown", boot_mark::state_name(static_cast<State>(9)));
}

// Polish screen texts of every state.
void test_state_texts()
{
  TEST_ASSERT_EQUAL_STRING("pierwszy start", boot_mark::state_text(State::FirstStart));
  TEST_ASSERT_EQUAL_STRING("w porządku", boot_mark::state_text(State::Normal));
  TEST_ASSERT_EQUAL_STRING("SKASOWANE przy starcie", boot_mark::state_text(State::NvsErased));
  TEST_ASSERT_EQUAL_STRING("nieznany", boot_mark::state_text(State::Unknown));
  TEST_ASSERT_EQUAL_STRING("nieznany", boot_mark::state_text(static_cast<State>(9)));
}

// Threshold 96: 95 low, 96 and 97 not.
void test_nvs_low_threshold()
{
  TEST_ASSERT_TRUE(boot_mark::nvs_low(95, 96));
  TEST_ASSERT_FALSE(boot_mark::nvs_low(96, 96));
  TEST_ASSERT_FALSE(boot_mark::nvs_low(97, 96));
}

// Runs the tests of this suite.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_classify_table);
  RUN_TEST(test_state_names);
  RUN_TEST(test_state_texts);
  RUN_TEST(test_nvs_low_threshold);
  return UNITY_END();
}
