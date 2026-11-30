// Native tests of the CPU load calculation from task counters (lib/core/cpu_stats).
#include <unity.h>

#include "cpu_stats.h"

using cpustats::Load;
using cpustats::Sample;

void setUp() {}
void tearDown() {}

// Permille of typical values, with rounding to the nearest.
void test_permille_basic_and_rounding()
{
  TEST_ASSERT_EQUAL_UINT16(0, cpustats::permille(0, 2000000));
  TEST_ASSERT_EQUAL_UINT16(500, cpustats::permille(1000000, 2000000));
  TEST_ASSERT_EQUAL_UINT16(1000, cpustats::permille(2000000, 2000000));
  TEST_ASSERT_EQUAL_UINT16(1, cpustats::permille(1500, 2000000)); // 0,75 promila -> 1
  TEST_ASSERT_EQUAL_UINT16(0, cpustats::permille(999, 2000000));  // 0,4995 -> 0
}

// Values above the window are capped; an empty window gives 0.
void test_permille_clamps_and_handles_empty_window()
{
  TEST_ASSERT_EQUAL_UINT16(1000, cpustats::permille(3000000, 2000000));
  TEST_ASSERT_EQUAL_UINT16(0, cpustats::permille(100, 0));
  TEST_ASSERT_EQUAL_UINT16(1000, cpustats::permille(UINT32_MAX, UINT32_MAX));
}

// Tasks are matched by id, not by position.
void test_compute_matches_tasks_by_id()
{
  const Sample prev[] = {{1, 100}, {2, 1000}, {3, 0}};
  const Sample now[] = {{3, 500000}, {1, 100}, {2, 1001000}};
  Load out[4];
  const size_t n = cpustats::compute(prev, 3, now, 3, 1000000, out, 4);
  TEST_ASSERT_EQUAL_UINT(3, n);
  TEST_ASSERT_EQUAL_UINT32(3, out[0].id);
  TEST_ASSERT_EQUAL_UINT16(500, out[0].permille);
  TEST_ASSERT_EQUAL_UINT32(1, out[1].id);
  TEST_ASSERT_EQUAL_UINT16(0, out[1].permille);
  TEST_ASSERT_EQUAL_UINT32(2, out[2].id);
  TEST_ASSERT_EQUAL_UINT16(1000, out[2].permille);
}

// A counter that wrapped between samples still gives the right load.
void test_compute_survives_counter_wraparound()
{
  const Sample prev[] = {{7, UINT32_MAX - 99999}}; // 100 000 µs przed przepełnieniem
  const Sample now[] = {{7, 150000}};              // +250 000 µs
  Load out[1];
  TEST_ASSERT_EQUAL_UINT(1, cpustats::compute(prev, 1, now, 1, 1000000, out, 1));
  TEST_ASSERT_EQUAL_UINT16(250, out[0].permille);
}

// Tasks missing from one of the samples are skipped.
void test_compute_skips_new_and_removed_tasks()
{
  const Sample prev[] = {{1, 0}, {9, 0}}; // 9 zakończone przed kolejną próbką
  const Sample now[] = {{1, 200000}, {5, 900000}}; // 5 – nowe, bez punktu odniesienia
  Load out[4];
  const size_t n = cpustats::compute(prev, 2, now, 2, 1000000, out, 4);
  TEST_ASSERT_EQUAL_UINT(1, n);
  TEST_ASSERT_EQUAL_UINT32(1, out[0].id);
  TEST_ASSERT_EQUAL_UINT16(200, out[0].permille);
}

// No more entries than the capacity are written.
void test_compute_respects_capacity()
{
  const Sample prev[] = {{1, 0}, {2, 0}, {3, 0}};
  const Sample now[] = {{1, 1}, {2, 2}, {3, 3}};
  Load out[2];
  TEST_ASSERT_EQUAL_UINT(2, cpustats::compute(prev, 3, now, 3, 1000, out, 2));
  TEST_ASSERT_EQUAL_UINT(0, cpustats::compute(prev, 3, now, 3, 1000, out, 0));
}

// Equal loads keep a stable order by id.
void test_sort_desc_is_stable_by_id()
{
  Load items[] = {{4, 100}, {2, 300}, {9, 100}, {1, 0}};
  cpustats::sort_desc(items, 4);
  TEST_ASSERT_EQUAL_UINT32(2, items[0].id);
  TEST_ASSERT_EQUAL_UINT32(4, items[1].id);
  TEST_ASSERT_EQUAL_UINT32(9, items[2].id);
  TEST_ASSERT_EQUAL_UINT32(1, items[3].id);
}

// Runs every test of this suite.
// Sampling runs only after a request and while it is at most the window old (boundary: equal = still wanted).
void test_sampling_wanted_window_boundary()
{
  TEST_ASSERT_FALSE(cpustats::sampling_wanted(false, 0, 0, 10000));
  TEST_ASSERT_TRUE(cpustats::sampling_wanted(true, 5000, 5000, 10000));
  TEST_ASSERT_TRUE(cpustats::sampling_wanted(true, 5000, 14999, 10000));
  TEST_ASSERT_TRUE(cpustats::sampling_wanted(true, 5000, 15000, 10000));
  TEST_ASSERT_FALSE(cpustats::sampling_wanted(true, 5000, 15001, 10000));
}

// The window is measured across the wrap of the millisecond clock.
void test_sampling_wanted_across_clock_wrap()
{
  TEST_ASSERT_TRUE(cpustats::sampling_wanted(true, 0xFFFFF000u, 0x00000100u, 10000));
  TEST_ASSERT_FALSE(cpustats::sampling_wanted(true, 0xFFFF0000u, 0x00010000u, 10000));
}

// A new maximum is reported once; equal and smaller values keep the stored one.
void test_note_max_reports_only_new_maximum()
{
  uint32_t max = 0;
  TEST_ASSERT_FALSE(cpustats::note_max(max, 0));
  TEST_ASSERT_TRUE(cpustats::note_max(max, 1938));
  TEST_ASSERT_EQUAL_UINT32(1938, max);
  TEST_ASSERT_FALSE(cpustats::note_max(max, 1938));
  TEST_ASSERT_FALSE(cpustats::note_max(max, 100));
  TEST_ASSERT_TRUE(cpustats::note_max(max, 2063));
  TEST_ASSERT_EQUAL_UINT32(2063, max);
}

// Runs every test of this file.
// Z-771: the cached task list is used only while it holds tasks and the task count is unchanged.
void test_cache_usable_needs_same_count()
{
  TEST_ASSERT_FALSE(cpustats::cache_usable(0, 0));
  TEST_ASSERT_FALSE(cpustats::cache_usable(0, 18));
  TEST_ASSERT_TRUE(cpustats::cache_usable(18, 18));
  TEST_ASSERT_FALSE(cpustats::cache_usable(18, 17));
  TEST_ASSERT_FALSE(cpustats::cache_usable(18, 19));
}

// Z-771: a cached task is current only with the same handle and the same task number.
void test_entry_current_handle_and_number()
{
  TEST_ASSERT_TRUE(cpustats::entry_current(true, 7, 7));
  TEST_ASSERT_FALSE(cpustats::entry_current(false, 7, 7));
  TEST_ASSERT_FALSE(cpustats::entry_current(true, 7, 31));
  TEST_ASSERT_FALSE(cpustats::entry_current(false, 7, 31));
}

// Unity runner of the CPU load statistics tests.
// Core load = 1000 minus the idle task's load, found by its number among the loads, not by position.
void test_core_permille_from_idle_task()
{
  const Load loads[] = {{7, 301}, {3, 913}, {5, 12}};
  TEST_ASSERT_EQUAL_UINT16(87, cpustats::core_permille(loads, 3, true, 3));
  TEST_ASSERT_EQUAL_UINT16(988, cpustats::core_permille(loads, 3, true, 5));
}

// An idle task that is unknown, not among the loads, or idle for the whole window gives full load or zero load.
void test_core_permille_edges()
{
  const Load loads[] = {{3, 913}, {4, 1000}};
  TEST_ASSERT_EQUAL_UINT16(1000, cpustats::core_permille(loads, 2, false, 3));
  TEST_ASSERT_EQUAL_UINT16(1000, cpustats::core_permille(loads, 2, true, 9));
  TEST_ASSERT_EQUAL_UINT16(1000, cpustats::core_permille(nullptr, 0, true, 3));
  TEST_ASSERT_EQUAL_UINT16(0, cpustats::core_permille(loads, 2, true, 4));
}

// The kernel's "any core" value maps to -1, a core number stays.
void test_pinned_core_maps_no_affinity()
{
  constexpr int32_t kAny = 0x7FFFFFFF; // tskNO_AFFINITY of ESP-IDF FreeRTOS
  TEST_ASSERT_EQUAL_INT8(-1, cpustats::pinned_core(kAny, kAny));
  TEST_ASSERT_EQUAL_INT8(0, cpustats::pinned_core(0, kAny));
  TEST_ASSERT_EQUAL_INT8(1, cpustats::pinned_core(1, kAny));
}

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_permille_basic_and_rounding);
  RUN_TEST(test_permille_clamps_and_handles_empty_window);
  RUN_TEST(test_compute_matches_tasks_by_id);
  RUN_TEST(test_compute_survives_counter_wraparound);
  RUN_TEST(test_compute_skips_new_and_removed_tasks);
  RUN_TEST(test_compute_respects_capacity);
  RUN_TEST(test_sort_desc_is_stable_by_id);
  RUN_TEST(test_sampling_wanted_window_boundary);
  RUN_TEST(test_sampling_wanted_across_clock_wrap);
  RUN_TEST(test_note_max_reports_only_new_maximum);
  RUN_TEST(test_cache_usable_needs_same_count);
  RUN_TEST(test_entry_current_handle_and_number);
  RUN_TEST(test_core_permille_from_idle_task);
  RUN_TEST(test_core_permille_edges);
  RUN_TEST(test_pinned_core_maps_no_affinity);
  return UNITY_END();
}
