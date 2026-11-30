// Tests of lib/core/mem_health: heap and stack thresholds (below, at and above each limit) and the low/recovered
// edge of the state-change log.

#include <unity.h>

#include "mem_health.h"

namespace
{

// Thresholds of the KC868-A8 spec: 12 KB free, 4 KB block, 512 B stack.
constexpr mem_health::Thresholds kT{12u << 10, 4u << 10, 512};

} // namespace

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Free bytes: below the limit is low, at and above it is not.
void test_heap_low_free_limit()
{
  TEST_ASSERT_TRUE(mem_health::heap_low(kT.free_min - 1, 30000, kT));
  TEST_ASSERT_FALSE(mem_health::heap_low(kT.free_min, 30000, kT));
  TEST_ASSERT_FALSE(mem_health::heap_low(kT.free_min + 1, 30000, kT));
}

// Largest block: below the limit is low even with enough free bytes, at and above it is not.
void test_heap_low_block_limit()
{
  TEST_ASSERT_TRUE(mem_health::heap_low(80000, kT.block_min - 1, kT));
  TEST_ASSERT_FALSE(mem_health::heap_low(80000, kT.block_min, kT));
  TEST_ASSERT_FALSE(mem_health::heap_low(80000, kT.block_min + 1, kT));
  TEST_ASSERT_TRUE(mem_health::heap_low(0, 0, kT));
}

// Stack: below the limit is low, at and above it is not; 0 free is low.
void test_stack_low_limit()
{
  TEST_ASSERT_TRUE(mem_health::stack_low(511, kT));
  TEST_ASSERT_FALSE(mem_health::stack_low(512, kT));
  TEST_ASSERT_FALSE(mem_health::stack_low(513, kT));
  TEST_ASSERT_TRUE(mem_health::stack_low(0, kT));
}

// Edges: only a change gives Low or Recovered; the same state twice gives None.
void test_edge_only_on_change()
{
  TEST_ASSERT_TRUE(mem_health::edge(false, true) == mem_health::Edge::Low);
  TEST_ASSERT_TRUE(mem_health::edge(true, true) == mem_health::Edge::None);
  TEST_ASSERT_TRUE(mem_health::edge(true, false) == mem_health::Edge::Recovered);
  TEST_ASSERT_TRUE(mem_health::edge(false, false) == mem_health::Edge::None);
}

// Stack row of the memory page (Z-766): a task that does not run is never low, also with min_free 0; a running
// task follows the threshold (below, at and above it).
void test_task_stack_low_not_running()
{
  TEST_ASSERT_FALSE(mem_health::task_stack_low(false, 0, kT));
  TEST_ASSERT_FALSE(mem_health::task_stack_low(false, kT.stack_min - 1, kT));
  TEST_ASSERT_TRUE(mem_health::task_stack_low(true, 0, kT));
  TEST_ASSERT_TRUE(mem_health::task_stack_low(true, kT.stack_min - 1, kT));
  TEST_ASSERT_FALSE(mem_health::task_stack_low(true, kT.stack_min, kT));
  TEST_ASSERT_FALSE(mem_health::task_stack_low(true, kT.stack_min + 1, kT));
}

// Largest block: measured unless UINT32_MAX (0 and UINT32_MAX - 1 are real); free stack: measured unless 0.
void test_measured_marks()
{
  TEST_ASSERT_FALSE(mem_health::block_measured(mem_health::kBlockNotMeasured));
  TEST_ASSERT_FALSE(mem_health::block_measured(UINT32_MAX));
  TEST_ASSERT_TRUE(mem_health::block_measured(UINT32_MAX - 1));
  TEST_ASSERT_TRUE(mem_health::block_measured(0));
  TEST_ASSERT_FALSE(mem_health::stack_measured(mem_health::kStackNotMeasured));
  TEST_ASSERT_FALSE(mem_health::stack_measured(0));
  TEST_ASSERT_TRUE(mem_health::stack_measured(1));
  TEST_ASSERT_TRUE(mem_health::stack_measured(512));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_heap_low_free_limit);
  RUN_TEST(test_heap_low_block_limit);
  RUN_TEST(test_stack_low_limit);
  RUN_TEST(test_task_stack_low_not_running);
  RUN_TEST(test_measured_marks);
  RUN_TEST(test_edge_only_on_change);
  return UNITY_END();
}
