// Tests of lib/notify/notify_policy notify_time: zone parse, local parts across both DST changes of Europe/Warsaw,
// window boundaries, next window start with four windows and the missing spring hour, ISO UTC text.
// Run: pio test -e native -f native/notify/test_notify_time
#include <unity.h>

#include <array>
#include <string>

#include "notify_fixture.h"
#include "notify_time.h"
#include "time_zones.h"

using namespace fixture;

namespace
{

// The default zone (Europe/Warsaw).
Zone s_zone;

// Local `YYYY-MM-DD HH:MM` of an instant in s_zone.
std::string local(int64_t ms)
{
  const LocalParts parts = local_parts(ms, s_zone);
  return std::string(parts.date) + " " + parts.hhmm;
}

} // namespace

// Resets the zone to the default.
void setUp()
{
  s_zone = default_zone();
}

// Nothing to clean up.
void tearDown()
{
}

// A valid rule parses into its offsets and change days.
void test_parse_zone_valid()
{
  Zone zone;
  TEST_ASSERT_TRUE(parse_zone("CET-1CEST,M3.5.0,M10.5.0/3", zone));
  TEST_ASSERT_EQUAL_INT32(3600, zone.std_offset_s);
  TEST_ASSERT_EQUAL_INT32(7200, zone.dst_offset_s);
  TEST_ASSERT_TRUE(zone.has_dst);
  TEST_ASSERT_EQUAL_UINT8(3, zone.start.month);
  TEST_ASSERT_EQUAL_UINT8(5, zone.start.week);
  TEST_ASSERT_EQUAL_INT32(10800, zone.end.time_s);
  TEST_ASSERT_TRUE(parse_zone("UTC0", zone));
  TEST_ASSERT_FALSE(zone.has_dst);
}

// Malformed or unsupported rules are refused and leave the zone unchanged.
void test_parse_zone_invalid()
{
  Zone zone;
  zone.std_offset_s = 123;
  TEST_ASSERT_FALSE(parse_zone(nullptr, zone));
  TEST_ASSERT_FALSE(parse_zone("", zone));
  TEST_ASSERT_FALSE(parse_zone("XX1", zone));
  TEST_ASSERT_FALSE(parse_zone("CET-1CEST,J60,J300", zone));
  TEST_ASSERT_FALSE(parse_zone("CET-1 trailing", zone));
  TEST_ASSERT_EQUAL_INT32(123, zone.std_offset_s);
}

// Quoted names, signed offsets with minutes and seconds, explicit DST offsets and change times parse.
void test_parse_zone_forms()
{
  Zone zone;
  TEST_ASSERT_TRUE(parse_zone("<+03>-3", zone));
  TEST_ASSERT_EQUAL_INT32(10800, zone.std_offset_s);
  TEST_ASSERT_TRUE(parse_zone("EST5EDT,M3.2.0/2:30:15,M11.1.0", zone));
  TEST_ASSERT_EQUAL_INT32(-18000, zone.std_offset_s);
  TEST_ASSERT_EQUAL_INT32(-14400, zone.dst_offset_s);
  TEST_ASSERT_EQUAL_INT32(9015, zone.start.time_s);
  TEST_ASSERT_EQUAL_INT32(7200, zone.end.time_s);
  TEST_ASSERT_TRUE(parse_zone("AAA+1:30BBB-2,M1.1.6,M12.5.0/167", zone));
  TEST_ASSERT_EQUAL_INT32(-5400, zone.std_offset_s);
  TEST_ASSERT_EQUAL_INT32(7200, zone.dst_offset_s);
  TEST_ASSERT_EQUAL_INT32(167 * 3600, zone.end.time_s);
  TEST_ASSERT_FALSE(parse_zone("<+03-3", zone));
  TEST_ASSERT_FALSE(parse_zone("AAA25", zone));
  TEST_ASSERT_FALSE(parse_zone("AAA1BBB,M13.1.0,M10.5.0", zone));
  TEST_ASSERT_FALSE(parse_zone("AAA1BBB,M3.6.0,M10.5.0", zone));
  TEST_ASSERT_FALSE(parse_zone("AAA1BBB,M3.5.7,M10.5.0", zone));
  TEST_ASSERT_FALSE(parse_zone("AAA1BBB,M3.5.0/168,M10.5.0", zone));
  TEST_ASSERT_FALSE(parse_zone("AAA1BBB,M3.5.0", zone));
  TEST_ASSERT_FALSE(parse_zone("AAA1:60", zone));
}

// The default zone is the rule of time_zones::kDefault.
void test_default_zone_is_list_default()
{
  Zone zone;
  TEST_ASSERT_TRUE(parse_zone(time_zones::rule(time_zones::kDefault), zone));
  TEST_ASSERT_EQUAL_INT32(zone.std_offset_s, s_zone.std_offset_s);
  TEST_ASSERT_EQUAL_INT32(zone.dst_offset_s, s_zone.dst_offset_s);
  TEST_ASSERT_EQUAL(zone.has_dst, s_zone.has_dst);
}

// Local time jumps from 01:59 to 03:00 on 2026-03-29 (spring change at 01:00 UTC).
void test_local_parts_spring()
{
  TEST_ASSERT_EQUAL_STRING("2026-03-29 01:59", local(utc_ms(2026, 3, 29, 0, 59)).c_str());
  TEST_ASSERT_EQUAL_STRING("2026-03-29 03:00", local(utc_ms(2026, 3, 29, 1, 0)).c_str());
  TEST_ASSERT_EQUAL_INT(180, local_parts(utc_ms(2026, 3, 29, 1, 0), s_zone).minutes);
}

// Local time goes from 02:59 back to 02:00 on 2026-10-25 (autumn change at 01:00 UTC).
void test_local_parts_autumn()
{
  TEST_ASSERT_EQUAL_STRING("2026-10-25 02:59", local(utc_ms(2026, 10, 25, 0, 59)).c_str());
  TEST_ASSERT_EQUAL_STRING("2026-10-25 02:00", local(utc_ms(2026, 10, 25, 1, 0)).c_str());
  TEST_ASSERT_EQUAL_STRING("2026-10-25 00:00", local(utc_ms(2026, 10, 24, 22, 0)).c_str());
}

// A window includes its start and excludes its end; one over midnight wraps; 00:00-24:00 is the whole day.
void test_in_window_boundaries()
{
  const Window day = { 420, 1320 };
  TEST_ASSERT_FALSE(in_window(day, 419));
  TEST_ASSERT_TRUE(in_window(day, 420));
  TEST_ASSERT_TRUE(in_window(day, 1319));
  TEST_ASSERT_FALSE(in_window(day, 1320));
  const Window night = { 1320, 360 };
  TEST_ASSERT_FALSE(in_window(night, 1319));
  TEST_ASSERT_TRUE(in_window(night, 1320));
  TEST_ASSERT_TRUE(in_window(night, 0));
  TEST_ASSERT_TRUE(in_window(night, 359));
  TEST_ASSERT_FALSE(in_window(night, 360));
  const Window all = { 0, 1440 };
  TEST_ASSERT_TRUE(in_window(all, 0));
  TEST_ASSERT_TRUE(in_window(all, 1439));
}

// Any window open is enough; no window is never open.
void test_in_any()
{
  const std::array<Window, 2> windows = { { { 60, 120 }, { 600, 660 } } };
  TEST_ASSERT_FALSE(in_any({}, 100));
  TEST_ASSERT_TRUE(in_any(windows, 60));
  TEST_ASSERT_FALSE(in_any(windows, 120));
  TEST_ASSERT_TRUE(in_any(windows, 659));
  TEST_ASSERT_FALSE(in_any(windows, 660));
}

// The earliest start of four windows; now when one is open; none without windows.
void test_next_any_start_four_windows()
{
  const std::array<Window, 4> windows = { { { 60, 120 }, { 600, 660 }, { 900, 960 }, { 1260, 1320 } } };
  const int64_t now = utc_ms(2026, 6, 10, 9, 30); // 11:30 local
  TEST_ASSERT_EQUAL_INT64(utc_ms(2026, 6, 10, 13, 0), *next_any_start(windows, now, s_zone));
  const int64_t late = utc_ms(2026, 6, 10, 20, 0); // 22:00 local: next is 01:00 the next day
  TEST_ASSERT_EQUAL_INT64(utc_ms(2026, 6, 10, 23, 0), *next_any_start(windows, late, s_zone));
  const int64_t open = utc_ms(2026, 6, 10, 8, 15); // 10:15 local
  TEST_ASSERT_EQUAL_INT64(open, *next_any_start(windows, open, s_zone));
  TEST_ASSERT_FALSE(next_any_start({}, now, s_zone).has_value());
}

// A start in the missing spring hour is estimated one hour late; a start after the change is exact.
void test_next_any_start_spring_gap()
{
  const std::array<Window, 2> windows = { { { 150, 210 }, { 600, 660 } } };
  const int64_t now = utc_ms(2026, 3, 29, 0, 0); // 01:00 local
  TEST_ASSERT_EQUAL_INT64(utc_ms(2026, 3, 29, 1, 30), *next_any_start(windows, now, s_zone));
  const std::array<Window, 1> after = { { { 600, 660 } } };
  TEST_ASSERT_EQUAL_INT64(utc_ms(2026, 3, 29, 8, 0), *next_any_start(after, now, s_zone));
}

// ISO 8601 UTC text with milliseconds.
void test_utc_iso()
{
  TEST_ASSERT_EQUAL_STRING("2026-11-25T07:05:09.123Z", utc_iso(utc_ms(2026, 11, 25, 7, 5, 9) + 123).text);
  TEST_ASSERT_EQUAL_STRING("1970-01-01T00:00:00.000Z", utc_iso(0).text);
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_parse_zone_valid);
  RUN_TEST(test_parse_zone_invalid);
  RUN_TEST(test_parse_zone_forms);
  RUN_TEST(test_default_zone_is_list_default);
  RUN_TEST(test_local_parts_spring);
  RUN_TEST(test_local_parts_autumn);
  RUN_TEST(test_in_window_boundaries);
  RUN_TEST(test_in_any);
  RUN_TEST(test_next_any_start_four_windows);
  RUN_TEST(test_next_any_start_spring_gap);
  RUN_TEST(test_utc_iso);
  return UNITY_END();
}
