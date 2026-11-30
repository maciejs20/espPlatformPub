// Native tests of the DE fix start condition (lib/diag/diag_tfbus_analysis, tfbus_defix.h): every combination of
// declaration and read, and the exact JSON names.
// Run: pio test -e native -f native/diag/test_tfbus_defix
#include <unity.h>

#include "tfbus_defix.h"

using namespace diag_tfbus_analysis;

// Nothing to set up: the functions are pure.
void setUp() {}
// Nothing to tear down.
void tearDown() {}

// Only declared + Low starts; undeclared wins over every read; declared + High / NotChecked name the read.
void test_de_refusal_combinations()
{
  TEST_ASSERT_TRUE(de_refusal(true, DeMeasure::Low) == DeRefusal::None);
  TEST_ASSERT_TRUE(de_refusal(true, DeMeasure::High) == DeRefusal::Missing);
  TEST_ASSERT_TRUE(de_refusal(true, DeMeasure::NotChecked) == DeRefusal::NotChecked);
  TEST_ASSERT_TRUE(de_refusal(false, DeMeasure::Low) == DeRefusal::NotDeclared);
  TEST_ASSERT_TRUE(de_refusal(false, DeMeasure::High) == DeRefusal::NotDeclared);
  TEST_ASSERT_TRUE(de_refusal(false, DeMeasure::NotChecked) == DeRefusal::NotDeclared);
}

// Exact JSON names of the read results.
void test_de_measure_names()
{
  TEST_ASSERT_EQUAL_STRING("not_checked", de_measure_name(DeMeasure::NotChecked));
  TEST_ASSERT_EQUAL_STRING("low", de_measure_name(DeMeasure::Low));
  TEST_ASSERT_EQUAL_STRING("high", de_measure_name(DeMeasure::High));
}

// Exact JSON names of the refusals.
void test_de_refusal_names()
{
  TEST_ASSERT_EQUAL_STRING("none", de_refusal_name(DeRefusal::None));
  TEST_ASSERT_EQUAL_STRING("not_declared", de_refusal_name(DeRefusal::NotDeclared));
  TEST_ASSERT_EQUAL_STRING("missing", de_refusal_name(DeRefusal::Missing));
  TEST_ASSERT_EQUAL_STRING("not_checked", de_refusal_name(DeRefusal::NotChecked));
}

// Unity entry point.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_de_refusal_combinations);
  RUN_TEST(test_de_measure_names);
  RUN_TEST(test_de_refusal_names);
  return UNITY_END();
}
