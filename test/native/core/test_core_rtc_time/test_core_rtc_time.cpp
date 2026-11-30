// Native tests of the board RTC codecs: lib/core/core_rtc_time (shared fields and bound) and lib/core/core_rtc_pcf85063
// (PCF85063 time block <-> UTC epoch: exact register bytes, leap years, the last representable second 2099-12-31
// 23:59:59, the clamp of encode()) and every case decode() refuses (OS bit, non-BCD nibble, each field out of range,
// February 29 outside a leap year, an epoch just below the valid bound); the Control_1 start check (Z-779); the block
// written for an untrusted time (Z-780) and the shared bound (Z-784).  The DS3231 codec of lib/core/core_rtc_ds3231
// (Z-791): its exact layout (weekday 1 = Sunday, date before month), the round trip over every day up to 2099-12-31,
// every refusal (12 h mode, century bit, day of week out of range, non-BCD, a field out of range) and the
// Control/Status start check.
// pio test -e native
#include <unity.h>

#include <cstdint>
#include <cstring>

#include "ds3231_time.h"
#include "pcf85063_time.h"
#include "rtc_time.h"

using rtc_time::decode;
using rtc_time::encode;
using rtc_time::kRegCount;

namespace
{

using Regs = uint8_t[kRegCount];

// Copies `src` into `dst`.
void copy(const Regs &src, Regs &dst)
{
  std::memcpy(dst, src, kRegCount);
}

// Asserts decode() refuses `r` and leaves the epoch unchanged.
void expect_refused(const Regs &r)
{
  int64_t e = 42;
  TEST_ASSERT_FALSE(decode(r, e));
  TEST_ASSERT_EQUAL_INT64(42, e);
}

// The time block of 2024-02-29 12:34:56 UTC (a Thursday).
constexpr Regs kLeapDay = { 0x56, 0x34, 0x12, 0x29, 4, 0x02, 0x24 };

} // namespace

// Unity hook: no state to reset.
void setUp()
{
}

// Unity hook: nothing to clean up.
void tearDown()
{
}

// 2024-02-29 12:34:56 UTC: exact registers and the epoch back.
void test_leap_day_round_trip()
{
  Regs r = {};
  encode(1709210096, r);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kLeapDay, r, kRegCount);
  int64_t e = 0;
  TEST_ASSERT_TRUE(decode(r, e));
  TEST_ASSERT_EQUAL_INT64(1709210096, e);
}

// The last second of 2099 encodes and decodes exactly; a later epoch is clamped to it.
void test_last_second_and_upper_clamp()
{
  const Regs expect = { 0x59, 0x59, 0x23, 0x31, 4, 0x12, 0x99 };
  Regs r = {};
  encode(4102444799, r);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expect, r, kRegCount);
  int64_t e = 0;
  TEST_ASSERT_TRUE(decode(r, e));
  TEST_ASSERT_EQUAL_INT64(4102444799, e);
  encode(4102444800, r);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expect, r, kRegCount);
}

// An epoch before 2000 is clamped to 2000-01-01 00:00:00 (a Saturday); 2000-02-29 (leap, divisible by 400) encodes.
void test_lower_clamp_and_year_2000()
{
  const Regs y2k = { 0x00, 0x00, 0x00, 0x01, 6, 0x01, 0x00 };
  Regs r = {};
  encode(0, r);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(y2k, r, kRegCount);
  const Regs feb29 = { 0x00, 0x00, 0x00, 0x29, 2, 0x02, 0x00 };
  encode(951782400, r);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(feb29, r, kRegCount);
}

// Every day of 2023-11-15 .. 2099-12-31 at 23:59:59 survives encode() + decode() (covers every leap year).
void test_round_trip_every_day()
{
  for (int64_t t = 1700092799; t <= 4102444799; t += 86400)
  {
    Regs r = {};
    encode(t, r);
    int64_t e = 0;
    TEST_ASSERT_TRUE(decode(r, e));
    TEST_ASSERT_EQUAL_INT64(t, e);
  }
}

// The valid bound: 1 700 000 000 is accepted, one second earlier is refused.
void test_min_valid_epoch_bound()
{
  Regs r = {};
  encode(rtc_time::kMinValidEpoch, r);
  int64_t e = 0;
  TEST_ASSERT_TRUE(decode(r, e));
  TEST_ASSERT_EQUAL_INT64(rtc_time::kMinValidEpoch, e);
  encode(rtc_time::kMinValidEpoch - 1, r);
  expect_refused(r);
}

// OS bit (oscillator stopped since the last write) set: refused.
void test_os_bit_refused()
{
  Regs r;
  copy(kLeapDay, r);
  r[0] |= 0x80;
  expect_refused(r);
}

// A nibble above 9 in any BCD field is refused.
void test_non_bcd_refused()
{
  const uint8_t bad[] = { 0x0A, 0x0A, 0x0A, 0x0A, 0, 0x0A, 0xA0 };
  for (uint8_t i = 0; i < kRegCount; ++i)
  {
    if (i == 4)
    {
      continue; // weekday is not checked
    }
    Regs r;
    copy(kLeapDay, r);
    r[i] = bad[i];
    expect_refused(r);
  }
}

// Each field just above its range (and month/day 0) is refused; the highest valid values pass.
void test_field_ranges()
{
  struct Case
  {
    uint8_t index;
    uint8_t value;
    bool ok;
  };
  const Case cases[] = {
    { 0, 0x59, true }, { 0, 0x60, false }, { 1, 0x59, true }, { 1, 0x60, false }, { 2, 0x23, true },
    { 2, 0x24, false }, { 3, 0x00, false }, { 5, 0x00, false }, { 5, 0x13, false }, { 5, 0x12, true },
  };
  for (const Case &c : cases)
  {
    Regs r;
    copy(kLeapDay, r);
    r[3] = c.index == 5 ? 0x01 : r[3];
    r[c.index] = c.value;
    int64_t e = 0;
    TEST_ASSERT_EQUAL(c.ok, decode(r, e));
  }
}

// Day beyond the month: April 31, February 30 of a leap year and February 29 of 2025 are refused; April 30 passes;
// 2000-02-29 is a valid date but below the epoch bound.
void test_day_beyond_month()
{
  Regs r;
  copy(kLeapDay, r);
  int64_t e = 0;
  r[5] = 0x04;
  r[3] = 0x30;
  TEST_ASSERT_TRUE(decode(r, e));
  r[3] = 0x31;
  expect_refused(r);
  copy(kLeapDay, r);
  r[3] = 0x30;
  expect_refused(r);
  copy(kLeapDay, r);
  r[6] = 0x25;
  expect_refused(r);
  copy(kLeapDay, r);
  r[6] = 0x00; // 2000-02-29: valid date, below the epoch bound
  expect_refused(r);
}

// Unused bits above the field masks (hours bit 6, day bits 6-7, month bits 5-7) do not change the result.
void test_masked_bits_ignored()
{
  Regs r;
  copy(kLeapDay, r);
  r[2] |= 0x40;
  r[3] |= 0xC0;
  r[5] |= 0xE0;
  int64_t e = 0;
  TEST_ASSERT_TRUE(decode(r, e));
  TEST_ASSERT_EQUAL_INT64(1709210096, e);
}

// Control_1 already right (power-on 00h with a 7 pF crystal, 01h with 12.5 pF): no write, time trusted; CIE alone
// (not checked) does not cause a write.
void test_control1_ok()
{
  const rtc_time::Control1Check a = rtc_time::check_control1(0x00, false);
  TEST_ASSERT_EQUAL_HEX8(0x00, a.value);
  TEST_ASSERT_FALSE(a.write);
  TEST_ASSERT_TRUE(a.time_trusted);
  const rtc_time::Control1Check b = rtc_time::check_control1(0x01, true);
  TEST_ASSERT_EQUAL_HEX8(0x01, b.value);
  TEST_ASSERT_FALSE(b.write);
  TEST_ASSERT_TRUE(b.time_trusted);
  const rtc_time::Control1Check c = rtc_time::check_control1(0x05, true);
  TEST_ASSERT_FALSE(c.write);
  TEST_ASSERT_TRUE(c.time_trusted);
}

// CAP_SEL other than the crystal's: written, time still trusted (only the rate was off).
void test_control1_cap_mismatch()
{
  const rtc_time::Control1Check a = rtc_time::check_control1(0x00, true);
  TEST_ASSERT_EQUAL_HEX8(0x01, a.value);
  TEST_ASSERT_TRUE(a.write);
  TEST_ASSERT_TRUE(a.time_trusted);
  const rtc_time::Control1Check b = rtc_time::check_control1(0x01, false);
  TEST_ASSERT_EQUAL_HEX8(0x00, b.value);
  TEST_ASSERT_TRUE(b.write);
  TEST_ASSERT_TRUE(b.time_trusted);
}

// EXT_TEST (counter clocked from CLKOUT, not the crystal), STOP or 12 h mode: written and the time refused; all bits at
// once collapse to the wanted value with CIE dropped.
void test_control1_bad_bits()
{
  const rtc_time::Control1Check t = rtc_time::check_control1(0x81, true);
  TEST_ASSERT_EQUAL_HEX8(0x01, t.value);
  TEST_ASSERT_TRUE(t.write);
  TEST_ASSERT_FALSE(t.time_trusted);
  const rtc_time::Control1Check s = rtc_time::check_control1(0x21, true);
  TEST_ASSERT_TRUE(s.write);
  TEST_ASSERT_FALSE(s.time_trusted);
  const rtc_time::Control1Check h = rtc_time::check_control1(0x02, false);
  TEST_ASSERT_EQUAL_HEX8(0x00, h.value);
  TEST_ASSERT_TRUE(h.write);
  TEST_ASSERT_FALSE(h.time_trusted);
  const rtc_time::Control1Check all = rtc_time::check_control1(0xFF, true);
  TEST_ASSERT_EQUAL_HEX8(0x01, all.value);
  TEST_ASSERT_TRUE(all.write);
  TEST_ASSERT_FALSE(all.time_trusted);
}

// The block written for an untrusted time (Z-780) is 2000-01-01 00:00:00 with OS clear, exactly what encode() makes
// of the clamped lower end, and decode() refuses it, so the next boot does not restore a time from it.
void test_refused_block()
{
  Regs y2k = {};
  encode(0, y2k);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(y2k, rtc_time::kRefusedBlock, kRegCount);
  TEST_ASSERT_EQUAL_HEX8(0x00, rtc_time::kRefusedBlock[0] & 0x80);
  expect_refused(rtc_time::kRefusedBlock);
}

// The register bound is the panel clock bound (Z-784).
void test_bound_is_clock_bound()
{
  TEST_ASSERT_EQUAL_INT64(core_clock::kMinValidEpoch, rtc_time::kMinValidEpoch);
}

namespace ds = rtc_time::ds3231;

// Asserts the DS3231 decode() refuses `r` and leaves the epoch unchanged.
void expect_ds_refused(const uint8_t (&r)[ds::kRegCount])
{
  int64_t e = 42;
  TEST_ASSERT_FALSE(ds::decode(r, e));
  TEST_ASSERT_EQUAL_INT64(42, e);
}

// DS3231 2024-02-29 12:34:56 UTC (a Thursday = day 5 with 1 = Sunday): exact registers and the epoch back; the last
// second of 2099 and the clamp above it; 2000-01-01 below the range is the refused block.
void test_ds3231_layout_and_clamp()
{
  const uint8_t leap[ds::kRegCount] = { 0x56, 0x34, 0x12, 5, 0x29, 0x02, 0x24 };
  uint8_t r[ds::kRegCount] = {};
  ds::encode(1709210096, r);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(leap, r, ds::kRegCount);
  int64_t e = 0;
  TEST_ASSERT_TRUE(ds::decode(r, e));
  TEST_ASSERT_EQUAL_INT64(1709210096, e);
  const uint8_t last[ds::kRegCount] = { 0x59, 0x59, 0x23, 5, 0x31, 0x12, 0x99 };
  ds::encode(4102444799, r);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(last, r, ds::kRegCount);
  TEST_ASSERT_TRUE(ds::decode(r, e));
  TEST_ASSERT_EQUAL_INT64(4102444799, e);
  ds::encode(4102444800, r);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(last, r, ds::kRegCount);
  ds::encode(0, r);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(ds::kRefusedBlock, r, ds::kRegCount);
  expect_ds_refused(ds::kRefusedBlock);
}

// DS3231: every day of 2023-11-15 .. 2099-12-31 at 23:59:59 survives encode() + decode() (every leap year), and the
// weekday register follows the date (1 = Sunday .. 7 = Saturday).
void test_ds3231_round_trip_every_day()
{
  uint8_t expect_dow = 0;
  for (int64_t t = 1700092799; t <= 4102444799; t += 86400)
  {
    uint8_t r[ds::kRegCount] = {};
    ds::encode(t, r);
    // 2023-11-15 was a Wednesday (4).
    expect_dow = expect_dow == 0 ? 4 : static_cast<uint8_t>(expect_dow % 7 + 1);
    TEST_ASSERT_EQUAL_UINT8(expect_dow, r[3]);
    int64_t e = 0;
    TEST_ASSERT_TRUE(ds::decode(r, e));
    TEST_ASSERT_EQUAL_INT64(t, e);
  }
}

// DS3231 refusals: 12 h mode, century bit, day of week 0 or 8, a non-BCD nibble, each field out of range, February
// 29 outside a leap year, an epoch below the valid bound.
void test_ds3231_refusals()
{
  const uint8_t ok[ds::kRegCount] = { 0x56, 0x34, 0x12, 5, 0x29, 0x02, 0x24 };
  const struct
  {
    uint8_t reg, value;
  } kBad[] = { { 2, 0x52 }, { 5, 0x82 }, { 3, 0 }, { 3, 8 }, { 0, 0x5A }, { 0, 0x60 }, { 1, 0x60 }, { 2, 0x24 },
               { 4, 0x00 }, { 4, 0x32 }, { 5, 0x00 }, { 5, 0x13 }, { 6, 0xA0 } };
  for (const auto &bad : kBad)
  {
    uint8_t r[ds::kRegCount] = {};
    std::memcpy(r, ok, sizeof r);
    r[bad.reg] = bad.value;
    expect_ds_refused(r);
  }
  const uint8_t feb29[ds::kRegCount] = { 0x00, 0x00, 0x00, 1, 0x29, 0x02, 0x25 };
  expect_ds_refused(feb29);
  uint8_t r[ds::kRegCount] = {};
  ds::encode(rtc_time::kMinValidEpoch - 1, r);
  expect_ds_refused(r);
  ds::encode(rtc_time::kMinValidEpoch, r);
  int64_t e = 0;
  TEST_ASSERT_TRUE(ds::decode(r, e));
}

// DS3231 start check: a clean chip is trusted and not written; OSF set is untrusted without a write; EOSC set is
// cleared (other bits kept) and untrusted; 12 h hours are untrusted.
void test_ds3231_status_check()
{
  ds::StatusCheck c = ds::check_status(0x1C, 0x08, 0x12);
  TEST_ASSERT_EQUAL_HEX8(0x1C, c.control);
  TEST_ASSERT_FALSE(c.write);
  TEST_ASSERT_TRUE(c.time_trusted);
  c = ds::check_status(0x1C, 0x88, 0x12);
  TEST_ASSERT_FALSE(c.write);
  TEST_ASSERT_FALSE(c.time_trusted);
  c = ds::check_status(0x9C, 0x08, 0x12);
  TEST_ASSERT_EQUAL_HEX8(0x1C, c.control);
  TEST_ASSERT_TRUE(c.write);
  TEST_ASSERT_FALSE(c.time_trusted);
  c = ds::check_status(0x1C, 0x00, 0x52);
  TEST_ASSERT_FALSE(c.write);
  TEST_ASSERT_FALSE(c.time_trusted);
}

// RUN write after a time set (Z-866): a failed first write is retried once, a successful one is not, and a second
// failure ends the attempts.
void test_pcf85063_run_write_retry()
{
  TEST_ASSERT_EQUAL_UINT8(2, rtc_time::kRunWriteAttempts);
  TEST_ASSERT_TRUE(rtc_time::run_write_retry(1, false));
  TEST_ASSERT_FALSE(rtc_time::run_write_retry(1, true));
  TEST_ASSERT_FALSE(rtc_time::run_write_retry(2, false));
  TEST_ASSERT_FALSE(rtc_time::run_write_retry(2, true));
  TEST_ASSERT_FALSE(rtc_time::run_write_retry(3, false));
}

// Runs every test.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_refused_block);
  RUN_TEST(test_bound_is_clock_bound);
  RUN_TEST(test_leap_day_round_trip);
  RUN_TEST(test_last_second_and_upper_clamp);
  RUN_TEST(test_lower_clamp_and_year_2000);
  RUN_TEST(test_round_trip_every_day);
  RUN_TEST(test_min_valid_epoch_bound);
  RUN_TEST(test_os_bit_refused);
  RUN_TEST(test_non_bcd_refused);
  RUN_TEST(test_field_ranges);
  RUN_TEST(test_day_beyond_month);
  RUN_TEST(test_masked_bits_ignored);
  RUN_TEST(test_control1_ok);
  RUN_TEST(test_control1_cap_mismatch);
  RUN_TEST(test_control1_bad_bits);
  RUN_TEST(test_ds3231_layout_and_clamp);
  RUN_TEST(test_ds3231_round_trip_every_day);
  RUN_TEST(test_ds3231_refusals);
  RUN_TEST(test_ds3231_status_check);
  RUN_TEST(test_pcf85063_run_write_retry);
  return UNITY_END();
}
