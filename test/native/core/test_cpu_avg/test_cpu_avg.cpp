// Native tests of the core load averages over 1 min, 15 min and 1 h (lib/core/cpu_stats cpu_avg.h): counter wrap,
// the minute ring, window means with the partial minute, coverage shorter than the window, the minute boundaries.
// Run: pio test -e native -f native/core/test_cpu_avg
#include <unity.h>

#include "cpu_avg.h"

using cpustats::AvgWindow;
using cpustats::LoadAverages;

namespace
{

constexpr uint64_t kSecondUs = 1000000u;
constexpr uint32_t kMin = 60000u;

LoadAverages s_avg;

// Adds `seconds` one-second intervals in which core 0 idled `idle0_us` and core 1 `idle1_us` of each second.
void add_seconds(uint32_t seconds, uint64_t idle0_us, uint64_t idle1_us)
{
  const uint64_t idle[cpustats::kAvgCores] = {idle0_us, idle1_us};
  for (uint32_t i = 0; i < seconds; ++i)
  {
    s_avg.add(kSecondUs, idle);
  }
}

// Asserts window `w`: the loads of both cores and the covered time.
void assert_window(const AvgWindow &w, uint16_t load0, uint16_t load1, uint32_t covered_ms)
{
  TEST_ASSERT_EQUAL_UINT16(load0, w.permille[0]);
  TEST_ASSERT_EQUAL_UINT16(load1, w.permille[1]);
  TEST_ASSERT_EQUAL_UINT32(covered_ms, w.covered_ms);
}

} // namespace

// Fresh averages for every test.
void setUp()
{
  s_avg = LoadAverages{};
}

// Nothing to clean up.
void tearDown() {}

// The difference of a 32-bit counter across its wrap is taken modulo 2^32; a 64-bit one the same at its width.
void test_counter_delta_wraps_32_and_64_bit()
{
  TEST_ASSERT_EQUAL_UINT64(0x200u, cpustats::counter_delta<uint32_t>(0xFFFFFF00u, 0x100u));
  TEST_ASSERT_EQUAL_UINT64(1000u, cpustats::counter_delta<uint32_t>(5000u, 6000u));
  TEST_ASSERT_EQUAL_UINT64(0x20u, cpustats::counter_delta<uint64_t>(0xFFFFFFFFFFFFFFF0ull, 0x10u));
  TEST_ASSERT_EQUAL_UINT64(0x100000000ull, cpustats::counter_delta<uint64_t>(0x100000000ull, 0x200000000ull));
}

// Without any interval every window is empty: no load, nothing covered.
void test_empty_has_no_data()
{
  for (uint32_t w : cpustats::kAvgWindowMs)
  {
    assert_window(s_avg.mean(w), 0, 0, 0);
  }
  TEST_ASSERT_EQUAL_UINT32(0, s_avg.slots());
}

// One sample: every window covers that second and shows its load.
void test_one_sample_covers_one_second()
{
  add_seconds(1, 250000u, 1000000u);
  assert_window(s_avg.mean(kMin), 750, 0, 1000);
  assert_window(s_avg.mean(60u * kMin), 750, 0, 1000);
  TEST_ASSERT_EQUAL_UINT32(0, s_avg.slots());
}

// An idle time longer than its interval counts as the whole interval (full idle, load 0); an empty interval is
// ignored.
void test_idle_clamped_and_empty_interval_ignored()
{
  const uint64_t idle[cpustats::kAvgCores] = {3000000u, 0u};
  s_avg.add(kSecondUs, idle);
  s_avg.add(0, idle);
  assert_window(s_avg.mean(kMin), 0, 1000, 1000);
}

// Exactly one minute closes the first slot: the 1-minute window is that minute, the longer ones cover only it.
void test_exact_one_minute_boundary()
{
  add_seconds(60, 250000u, 500000u);
  TEST_ASSERT_EQUAL_UINT32(1, s_avg.slots());
  assert_window(s_avg.mean(kMin), 750, 500, kMin);
  assert_window(s_avg.mean(15u * kMin), 750, 500, kMin);
  assert_window(s_avg.mean(60u * kMin), 750, 500, kMin);
}

// The current partial minute counts first; the older minute fills the rest of the window by its part.
void test_partial_minute_and_cut_oldest_slot()
{
  add_seconds(60, 1000000u, 1000000u); // minute 1: idle (load 0)
  add_seconds(30, 0u, 500000u);        // half minute: core 0 full, core 1 half
  // 1 min = 30 s of the partial minute (1000 / 500) + 30 s of minute 1 (0 / 0)
  assert_window(s_avg.mean(kMin), 500, 250, kMin);
  // 15 min covers only the 90 s recorded
  assert_window(s_avg.mean(15u * kMin), 333, 167, 90000u);
}

// Exactly 15 minutes: the 15-minute window covers all of them, the 1-minute window only the last one.
void test_exact_fifteen_minute_boundary()
{
  add_seconds(14u * 60u, 1000000u, 0u); // 14 min: core 0 idle, core 1 full
  add_seconds(60, 0u, 1000000u);        // minute 15: core 0 full, core 1 idle
  TEST_ASSERT_EQUAL_UINT32(15, s_avg.slots());
  assert_window(s_avg.mean(kMin), 1000, 0, kMin);
  assert_window(s_avg.mean(15u * kMin), 67, 933, 15u * kMin);
  assert_window(s_avg.mean(60u * kMin), 67, 933, 15u * kMin);
}

// Exactly 60 minutes fill the ring; the 61st minute pushes the oldest out of the hour.
void test_exact_hour_boundary_and_ring_roll()
{
  add_seconds(60, 0u, 0u);                 // minute 1: both full
  add_seconds(59u * 60u, 1000000u, 1000000u); // minutes 2..60: idle
  TEST_ASSERT_EQUAL_UINT32(60, s_avg.slots());
  assert_window(s_avg.mean(60u * kMin), 17, 17, 60u * kMin);
  add_seconds(60, 1000000u, 1000000u); // minute 61: idle; minute 1 leaves the ring
  TEST_ASSERT_EQUAL_UINT32(60, s_avg.slots());
  assert_window(s_avg.mean(60u * kMin), 0, 0, 60u * kMin);
}

// A window longer than the recorded time covers the recorded time (uptime of 5 min 10 s for the hour window).
void test_window_longer_than_uptime()
{
  add_seconds(310, 500000u, 750000u);
  assert_window(s_avg.mean(60u * kMin), 500, 250, 310000u);
  assert_window(s_avg.mean(15u * kMin), 500, 250, 310000u);
  assert_window(s_avg.mean(kMin), 500, 250, kMin);
}

// A slot longer than a minute (a delayed sample) keeps its real length and weighs by it.
void test_long_interval_closes_long_slot()
{
  const uint64_t idle[cpustats::kAvgCores] = {60000000u, 0u};
  s_avg.add(120u * kSecondUs, idle); // two minutes in one interval: core 0 half idle, core 1 full
  TEST_ASSERT_EQUAL_UINT32(1, s_avg.slots());
  assert_window(s_avg.mean(kMin), 500, 1000, kMin);
  assert_window(s_avg.mean(15u * kMin), 500, 1000, 120000u);
}

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_counter_delta_wraps_32_and_64_bit);
  RUN_TEST(test_empty_has_no_data);
  RUN_TEST(test_one_sample_covers_one_second);
  RUN_TEST(test_idle_clamped_and_empty_interval_ignored);
  RUN_TEST(test_exact_one_minute_boundary);
  RUN_TEST(test_partial_minute_and_cut_oldest_slot);
  RUN_TEST(test_exact_fifteen_minute_boundary);
  RUN_TEST(test_exact_hour_boundary_and_ring_roll);
  RUN_TEST(test_window_longer_than_uptime);
  RUN_TEST(test_long_interval_closes_long_slot);
  return UNITY_END();
}
