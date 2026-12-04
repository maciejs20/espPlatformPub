// Native tests of lib/core/core_cpu_clock: range of each mode, fixed clock lookup with its refused values, log names.
// pio test -e native -f '*test_cpu_clock'
#include <unity.h>

#include <cstdint>
#include <initializer_list>

#include "cpu_clock_plan.h"

using cpu_clock::Mode;
using cpu_clock::PmRange;

namespace
{

constexpr Mode kOutside = static_cast<Mode>(99);

// Checks both fields of the range of `mode`.
void assert_range(const Mode mode, const uint16_t min_mhz, const uint16_t max_mhz)
{
  const PmRange r = cpu_clock::pm_range(mode);
  TEST_ASSERT_EQUAL_UINT16(min_mhz, r.min_mhz);
  TEST_ASSERT_EQUAL_UINT16(max_mhz, r.max_mhz);
}

// Checks that `mhz` maps to `want`.
void assert_mode(const uint16_t mhz, const Mode want)
{
  Mode out = kOutside;
  TEST_ASSERT_TRUE(cpu_clock::mode_from_mhz(mhz, out));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(want), static_cast<int>(out));
}

}  // namespace

// No state to reset.
void setUp() {}

// Nothing to clean up.
void tearDown() {}

// A fixed clock has min = max.
void test_pm_range_fixed_modes()
{
  assert_range(Mode::Mhz80, 80, 80);
  assert_range(Mode::Mhz160, 160, 160);
  assert_range(Mode::Mhz240, 240, 240);
}

// Auto spans the chip limits.
void test_pm_range_auto()
{
  assert_range(Mode::Auto, 80, 240);
}

// A value outside the enum gives the empty range.
void test_pm_range_outside_enum()
{
  assert_range(kOutside, 0, 0);
}

// Every mode keeps min <= max and never goes below 80 MHz.
void test_pm_range_bounds_of_every_mode()
{
  for (const Mode mode : {Mode::Mhz80, Mode::Mhz160, Mode::Mhz240, Mode::Auto})
  {
    const PmRange r = cpu_clock::pm_range(mode);
    TEST_ASSERT_TRUE(r.min_mhz <= r.max_mhz);
    TEST_ASSERT_TRUE(r.min_mhz >= 80);
  }
}

// The three fixed clocks are found.
void test_mode_from_mhz_accepts_fixed_clocks()
{
  assert_mode(80, Mode::Mhz80);
  assert_mode(160, Mode::Mhz160);
  assert_mode(240, Mode::Mhz240);
}

// Any other value is refused and leaves `out` untouched.
void test_mode_from_mhz_refuses_other_values()
{
  for (const uint16_t mhz : {0, 79, 81, 120, 159, 161, 239, 241, 65535})
  {
    Mode out = Mode::Auto;
    TEST_ASSERT_FALSE(cpu_clock::mode_from_mhz(mhz, out));
    TEST_ASSERT_EQUAL_INT(static_cast<int>(Mode::Auto), static_cast<int>(out));
  }
}

// Log text of each mode.
void test_mode_name_of_each_mode()
{
  TEST_ASSERT_EQUAL_STRING("80", cpu_clock::mode_name(Mode::Mhz80));
  TEST_ASSERT_EQUAL_STRING("160", cpu_clock::mode_name(Mode::Mhz160));
  TEST_ASSERT_EQUAL_STRING("240", cpu_clock::mode_name(Mode::Mhz240));
  TEST_ASSERT_EQUAL_STRING("auto", cpu_clock::mode_name(Mode::Auto));
}

// Log text outside the enum.
void test_mode_name_outside_enum()
{
  TEST_ASSERT_EQUAL_STRING("?", cpu_clock::mode_name(kOutside));
}

// Light sleep: off is always allowed, on only without an Ethernet interface (since 0.62.0).
void test_light_sleep_allowed_table()
{
  TEST_ASSERT_TRUE(cpu_clock::light_sleep_allowed(true, false));
  TEST_ASSERT_FALSE(cpu_clock::light_sleep_allowed(true, true));
  TEST_ASSERT_TRUE(cpu_clock::light_sleep_allowed(false, false));
  TEST_ASSERT_TRUE(cpu_clock::light_sleep_allowed(false, true));
}

// Without a mode the range is the start-up clock on both ends; with one it is that mode's range.
void test_range_in_effect()
{
  const PmRange start = cpu_clock::range_in_effect(false, Mode::Auto, 160);
  TEST_ASSERT_EQUAL_UINT16(160, start.min_mhz);
  TEST_ASSERT_EQUAL_UINT16(160, start.max_mhz);
  const PmRange set = cpu_clock::range_in_effect(true, Mode::Auto, 160);
  TEST_ASSERT_EQUAL_UINT16(cpu_clock::kAutoMinMhz, set.min_mhz);
  TEST_ASSERT_EQUAL_UINT16(cpu_clock::kAutoMaxMhz, set.max_mhz);
  const PmRange fixed = cpu_clock::range_in_effect(true, Mode::Mhz80, 240);
  TEST_ASSERT_EQUAL_UINT16(80, fixed.min_mhz);
  TEST_ASSERT_EQUAL_UINT16(80, fixed.max_mhz);
}

// Runs every test of this file.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_pm_range_fixed_modes);
  RUN_TEST(test_pm_range_auto);
  RUN_TEST(test_pm_range_outside_enum);
  RUN_TEST(test_pm_range_bounds_of_every_mode);
  RUN_TEST(test_mode_from_mhz_accepts_fixed_clocks);
  RUN_TEST(test_mode_from_mhz_refuses_other_values);
  RUN_TEST(test_mode_name_of_each_mode);
  RUN_TEST(test_mode_name_outside_enum);
  RUN_TEST(test_light_sleep_allowed_table);
  RUN_TEST(test_range_in_effect);
  return UNITY_END();
}
