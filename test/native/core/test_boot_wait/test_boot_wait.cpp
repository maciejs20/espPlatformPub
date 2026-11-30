// Native tests of lib/core/core_boot_wait (serial wait at start, Z-882).
// Run: pio test -e native -f native/core/test_boot_wait

#include <unity.h>

#include "boot_wait.h"

using boot_wait::Decision;
using boot_wait::Reset;

// No shared state to reset.
void setUp() {}

// Nothing to clean.
void tearDown() {}

// Full table: reset reasons x CLU emulation x project stored.
void test_decide_table()
{
  struct Row
  {
    Reset reset;
    bool clu, project;
    Decision want;
  };
  const Row rows[] = {
      {Reset::PowerOn, true, true, Decision::SkipProject}, {Reset::PowerOn, true, false, Decision::Wait},
      {Reset::PowerOn, false, true, Decision::Wait},       {Reset::PowerOn, false, false, Decision::Wait},
      {Reset::Usb, true, true, Decision::SkipProject},     {Reset::Usb, true, false, Decision::Wait},
      {Reset::Usb, false, true, Decision::Wait},           {Reset::Usb, false, false, Decision::Wait},
      {Reset::Other, true, true, Decision::NoWait},        {Reset::Other, true, false, Decision::NoWait},
      {Reset::Other, false, true, Decision::NoWait},       {Reset::Other, false, false, Decision::NoWait},
  };
  for (const Row &r : rows)
  {
    TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(r.want),
                            static_cast<uint8_t>(boot_wait::decide(r.reset, r.clu, r.project)));
  }
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_decide_table);
  return UNITY_END();
}
