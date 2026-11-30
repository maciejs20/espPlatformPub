// Tests of lib/core/heap_page (Z-742): the page of used heap blocks of GET /api/memory/heap – address filter, sort
// order whatever the walk order, the page limit with its next address, the byte total and an empty page.

#include <unity.h>

#include "heap_page.h"

using heap_page::Block;
using heap_page::Page;

// Unity hook: nothing to set up.
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// Blocks below `from` are left out; the rest come back in address order; everything fits, so next() is 0.
void test_filter_and_order()
{
  Block buf[4];
  Page p(buf, 4, 0x1000);
  p.add(0x3000, 30);
  p.add(0x0FFF, 99);
  p.add(0x1000, 10);
  p.add(0x2000, 20);
  TEST_ASSERT_EQUAL(3u, p.count());
  TEST_ASSERT_EQUAL_UINT32(0x1000u, p.at(0).addr);
  TEST_ASSERT_EQUAL_UINT32(10u, p.at(0).size);
  TEST_ASSERT_EQUAL_UINT32(0x2000u, p.at(1).addr);
  TEST_ASSERT_EQUAL_UINT32(0x3000u, p.at(2).addr);
  TEST_ASSERT_EQUAL_UINT64(60u, p.bytes());
  TEST_ASSERT_EQUAL_UINT32(0u, p.next());
}

// A full page keeps the lowest addresses: a lower block pushes the highest out, a higher one stays out; next() is one
// past the last kept address; the byte total counts every offered block.
void test_page_limit()
{
  Block buf[2];
  Page p(buf, 2, 0);
  p.add(0x500, 5);
  p.add(0x300, 3);
  TEST_ASSERT_EQUAL_UINT32(0u, p.next());
  p.add(0x400, 4);
  p.add(0x900, 9);
  TEST_ASSERT_EQUAL(2u, p.count());
  TEST_ASSERT_EQUAL_UINT32(0x300u, p.at(0).addr);
  TEST_ASSERT_EQUAL_UINT32(0x400u, p.at(1).addr);
  TEST_ASSERT_EQUAL_UINT32(0x401u, p.next());
  TEST_ASSERT_EQUAL_UINT64(21u, p.bytes());
}

// The second page from next() continues where the first ended, without a gap or a repeat.
void test_pages_continue()
{
  const std::uintptr_t addrs[] = {0x700, 0x100, 0x500, 0x300, 0x200, 0x600, 0x400};
  Block buf[3];
  Page first(buf, 3, 0);
  for (const std::uintptr_t a : addrs)
  {
    first.add(a, 1);
  }
  TEST_ASSERT_EQUAL_UINT32(0x301u, first.next());
  Block buf2[3];
  Page second(buf2, 3, first.next());
  for (const std::uintptr_t a : addrs)
  {
    second.add(a, 1);
  }
  TEST_ASSERT_EQUAL_UINT32(0x400u, second.at(0).addr);
  TEST_ASSERT_EQUAL_UINT32(0x600u, second.at(2).addr);
  TEST_ASSERT_EQUAL_UINT32(0x601u, second.next());
  Block buf3[3];
  Page third(buf3, 3, second.next());
  for (const std::uintptr_t a : addrs)
  {
    third.add(a, 1);
  }
  TEST_ASSERT_EQUAL(1u, third.count());
  TEST_ASSERT_EQUAL_UINT32(0u, third.next());
}

// A page without room keeps nothing and reports `from` as the next address when a block was offered; without a
// buffer the same.
void test_empty_page()
{
  Page none(nullptr, 4, 0x80);
  TEST_ASSERT_EQUAL_UINT32(0u, none.next());
  none.add(0x100, 4);
  TEST_ASSERT_EQUAL(0u, none.count());
  TEST_ASSERT_EQUAL_UINT32(0x80u, none.next());
  Block buf[1];
  Page zero(buf, 0, 0x80);
  zero.add(0x90, 1);
  TEST_ASSERT_EQUAL(0u, zero.count());
  TEST_ASSERT_EQUAL_UINT32(0x80u, zero.next());
}

// Unity runner of the heap page tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_filter_and_order);
  RUN_TEST(test_page_limit);
  RUN_TEST(test_pages_continue);
  RUN_TEST(test_empty_page);
  return UNITY_END();
}
