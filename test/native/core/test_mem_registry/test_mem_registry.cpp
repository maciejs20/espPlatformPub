// Tests of lib/core/mem_registry: tracked blocks counted by name and released by address, fixed entries set and
// removed, full tables, the view sorted by size per memory kind, the unattributed rest, the XIP page count,
// the partition type names and the boot memory breakdown (BootSteps).

#include <unity.h>

#include <cstdio>
#include <cstring>

#include "boot_steps.h"
#include "heap_regions.h"
#include "mem_registry_model.h"

using mem_registry::Block;
using mem_registry::Entry;
using mem_registry::Mem;
using mem_registry::Registry;
using mem_registry::Usage;

namespace
{

// Storage of the registry under test (reset in setUp).
Entry s_entries[4];
Block s_blocks[3];
Registry s_reg(s_entries, 4, s_blocks, 3);

// Addresses used as tracked blocks (only compared, never written).
char s_mem[8];

// Entry of the registry named `name` in `mem`, or nullptr.
const Entry *entry(const char *name, Mem mem)
{
  for (std::size_t i = 0; i < s_reg.size(); ++i)
  {
    if (s_reg.at(i).mem == mem && std::strcmp(s_reg.at(i).name, name) == 0)
    {
      return &s_reg.at(i);
    }
  }
  return nullptr;
}

} // namespace

// Unity: empty registry before each test.
void setUp()
{
  s_reg.clear();
}

// Unity: nothing to clean.
void tearDown()
{
}

// Two blocks of one name: count 2, bytes summed, the item size kept while the sizes are equal.
void test_alloc_counts_blocks_per_name()
{
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[0], 100, "mqtt plugin state", "mqtt", Mem::Psram));
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[1], 100, "mqtt plugin state", "mqtt", Mem::Psram));
  const Entry *e = entry("mqtt plugin state", Mem::Psram);
  TEST_ASSERT_NOT_NULL(e);
  TEST_ASSERT_EQUAL_UINT32(2, e->count);
  TEST_ASSERT_EQUAL_UINT32(200, e->bytes);
  TEST_ASSERT_EQUAL_UINT32(100, e->item_bytes);
  TEST_ASSERT_EQUAL_STRING("mqtt", e->owner);
  TEST_ASSERT_EQUAL_size_t(2, s_reg.tracked_blocks());
}

// Blocks of different sizes under one name: no single item size.
void test_alloc_mixed_sizes_clear_item_size()
{
  s_reg.on_alloc(&s_mem[0], 100, "buf", "x", Mem::Psram);
  s_reg.on_alloc(&s_mem[1], 50, "buf", "x", Mem::Psram);
  TEST_ASSERT_EQUAL_UINT32(0, entry("buf", Mem::Psram)->item_bytes);
  TEST_ASSERT_EQUAL_UINT32(150, entry("buf", Mem::Psram)->bytes);
}

// The same name in SRAM (a PSRAM fallback) is a separate row.
void test_same_name_other_memory_is_separate()
{
  s_reg.on_alloc(&s_mem[0], 100, "buf", "x", Mem::Psram);
  s_reg.on_alloc(&s_mem[1], 40, "buf", "x", Mem::Sram);
  TEST_ASSERT_EQUAL_UINT32(100, entry("buf", Mem::Psram)->bytes);
  TEST_ASSERT_EQUAL_UINT32(40, entry("buf", Mem::Sram)->bytes);
}

// A free finds the block by address; the last free removes the row.
void test_free_by_address_and_row_removed()
{
  s_reg.on_alloc(&s_mem[0], 100, "a", "x", Mem::Psram);
  s_reg.on_alloc(&s_mem[1], 100, "a", "x", Mem::Psram);
  TEST_ASSERT_TRUE(s_reg.on_free(&s_mem[0]));
  TEST_ASSERT_EQUAL_UINT32(1, entry("a", Mem::Psram)->count);
  TEST_ASSERT_EQUAL_UINT32(100, entry("a", Mem::Psram)->bytes);
  TEST_ASSERT_TRUE(s_reg.on_free(&s_mem[1]));
  TEST_ASSERT_NULL(entry("a", Mem::Psram));
  TEST_ASSERT_EQUAL_size_t(0, s_reg.size());
  TEST_ASSERT_EQUAL_size_t(0, s_reg.tracked_blocks());
}

// Untracked and null addresses change nothing.
void test_free_untracked_is_ignored()
{
  s_reg.on_alloc(&s_mem[0], 100, "a", "x", Mem::Psram);
  TEST_ASSERT_FALSE(s_reg.on_free(&s_mem[5]));
  TEST_ASSERT_FALSE(s_reg.on_free(nullptr));
  TEST_ASSERT_EQUAL_UINT32(100, entry("a", Mem::Psram)->bytes);
}

// Removing an earlier row keeps the blocks of a later row pointing at the right row.
void test_removed_row_keeps_later_blocks()
{
  s_reg.on_alloc(&s_mem[0], 10, "first", "x", Mem::Psram);
  s_reg.on_alloc(&s_mem[1], 20, "second", "x", Mem::Psram);
  s_reg.on_free(&s_mem[0]);
  TEST_ASSERT_EQUAL_size_t(1, s_reg.size());
  TEST_ASSERT_TRUE(s_reg.on_free(&s_mem[1]));
  TEST_ASSERT_EQUAL_size_t(0, s_reg.size());
}

// Block table at, and above, its capacity of 3: the 4th block is dropped and counted.
void test_block_table_full_drops()
{
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[0], 1, "a", "x", Mem::Psram));
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[1], 1, "a", "x", Mem::Psram));
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[2], 1, "a", "x", Mem::Psram));
  TEST_ASSERT_FALSE(s_reg.on_alloc(&s_mem[3], 1, "a", "x", Mem::Psram));
  TEST_ASSERT_EQUAL_UINT32(1, s_reg.dropped());
  TEST_ASSERT_EQUAL_UINT32(3, entry("a", Mem::Psram)->bytes);
  TEST_ASSERT_FALSE(s_reg.on_alloc(nullptr, 1, "a", "x", Mem::Psram));
  TEST_ASSERT_EQUAL_UINT32(2, s_reg.dropped());
}

// Entry table at its capacity of 4: a 5th name is refused, an existing one still updates.
void test_entry_table_full_drops()
{
  const Usage u{10, 1, 10, 0, 0};
  TEST_ASSERT_TRUE(s_reg.set("a", "x", Mem::Psram, u));
  TEST_ASSERT_TRUE(s_reg.set("b", "x", Mem::Psram, u));
  TEST_ASSERT_TRUE(s_reg.set("c", "x", Mem::Psram, u));
  TEST_ASSERT_TRUE(s_reg.set("d", "x", Mem::Psram, u));
  TEST_ASSERT_FALSE(s_reg.set("e", "x", Mem::Psram, u));
  TEST_ASSERT_EQUAL_UINT32(1, s_reg.dropped());
  TEST_ASSERT_TRUE(s_reg.set("a", "x", Mem::Psram, Usage{20, 2, 10, 0, 0}));
  TEST_ASSERT_EQUAL_UINT32(20, entry("a", Mem::Psram)->bytes);
}

// Fills the entry table (capacity 4) with snapshot rows a..d of 10 B owned by "x".
void fill_four_rows()
{
  const Usage u{10, 1, 10, 0, 0};
  s_reg.set("a", "x", Mem::Psram, u);
  s_reg.set("b", "x", Mem::Psram, u);
  s_reg.set("c", "x", Mem::Psram, u);
  s_reg.set("d", "x", Mem::Psram, u);
}

// A snapshot row refused on every refresh is counted once and listed as left out; once it fits it is not left out,
// and a later refusal counts again.
void test_repeated_row_refusal_counted_once()
{
  fill_four_rows();
  const Usage small{5, 1, 5, 0, 0};
  TEST_ASSERT_FALSE(s_reg.set("e", "y", Mem::Psram, small));
  TEST_ASSERT_FALSE(s_reg.set("e", "y", Mem::Psram, small));
  TEST_ASSERT_FALSE(s_reg.set("e", "y", Mem::Psram, small));
  TEST_ASSERT_EQUAL_UINT32(1, s_reg.dropped());
  TEST_ASSERT_EQUAL_size_t(1, s_reg.rows_left_out());
  // Larger than the smallest row: e gets in (a, the first smallest, is evicted and left out in its place).
  TEST_ASSERT_TRUE(s_reg.set("e", "y", Mem::Psram, Usage{15, 1, 15, 0, 0}));
  TEST_ASSERT_EQUAL_UINT32(2, s_reg.dropped());
  TEST_ASSERT_EQUAL_size_t(1, s_reg.rows_left_out());
  TEST_ASSERT_NULL(entry("a", Mem::Psram));
  // a refused again at its next refresh: still left out, not counted again.
  TEST_ASSERT_FALSE(s_reg.set("a", "x", Mem::Psram, Usage{10, 1, 10, 0, 0}));
  TEST_ASSERT_EQUAL_UINT32(2, s_reg.dropped());
  // e drops to 0 B: removed; a gets its place and is not left out any more.
  TEST_ASSERT_TRUE(s_reg.set("e", "y", Mem::Psram, Usage{}));
  TEST_ASSERT_TRUE(s_reg.set("a", "x", Mem::Psram, Usage{10, 1, 10, 0, 0}));
  TEST_ASSERT_EQUAL_size_t(0, s_reg.rows_left_out());
  // A new refusal of e after it was in counts again.
  TEST_ASSERT_FALSE(s_reg.set("e", "y", Mem::Psram, small));
  TEST_ASSERT_EQUAL_UINT32(3, s_reg.dropped());
}

// A left-out row set to zero, or no longer reported by replace_owner() of its owner, is not left out; clear()
// empties the list.
void test_left_out_row_forgotten()
{
  fill_four_rows();
  const Usage small{5, 1, 5, 0, 0};
  TEST_ASSERT_FALSE(s_reg.set("e", "y", Mem::Psram, small));
  TEST_ASSERT_FALSE(s_reg.set("f", "y", Mem::Psram, small));
  TEST_ASSERT_FALSE(s_reg.set("g", "z", Mem::Psram, small));
  TEST_ASSERT_EQUAL_size_t(3, s_reg.rows_left_out());
  TEST_ASSERT_TRUE(s_reg.set("e", "y", Mem::Psram, Usage{}));
  TEST_ASSERT_EQUAL_size_t(2, s_reg.rows_left_out());
  const mem_registry::Row none[1] = {};
  TEST_ASSERT_TRUE(s_reg.replace_owner("y", none, 0));
  TEST_ASSERT_EQUAL_size_t(1, s_reg.rows_left_out());
  const mem_registry::Row g[1] = {{"g", Mem::Psram, small}};
  TEST_ASSERT_FALSE(s_reg.replace_owner("z", g, 1));
  TEST_ASSERT_EQUAL_size_t(1, s_reg.rows_left_out());
  TEST_ASSERT_EQUAL_UINT32(3, s_reg.dropped());
  s_reg.clear();
  TEST_ASSERT_EQUAL_size_t(0, s_reg.rows_left_out());
}

// The list holds kLeftOutMax rows; with it full each further refusal counts in dropped() every time.
void test_left_out_list_full_counts_every_refusal()
{
  fill_four_rows();
  static char names[Registry::kLeftOutMax + 1][4];
  const Usage small{5, 1, 5, 0, 0};
  for (std::size_t i = 0; i <= Registry::kLeftOutMax; ++i)
  {
    std::snprintf(names[i], sizeof names[i], "r%u", static_cast<unsigned>(i));
    TEST_ASSERT_FALSE(s_reg.set(names[i], "y", Mem::Psram, small));
  }
  TEST_ASSERT_EQUAL_size_t(Registry::kLeftOutMax, s_reg.rows_left_out());
  TEST_ASSERT_EQUAL_UINT32(Registry::kLeftOutMax + 1, s_reg.dropped());
  TEST_ASSERT_FALSE(s_reg.set(names[Registry::kLeftOutMax], "y", Mem::Psram, small));
  TEST_ASSERT_EQUAL_UINT32(Registry::kLeftOutMax + 2, s_reg.dropped());
  TEST_ASSERT_FALSE(s_reg.set(names[0], "y", Mem::Psram, small));
  TEST_ASSERT_EQUAL_UINT32(Registry::kLeftOutMax + 2, s_reg.dropped());
}

// Full block table: a larger block evicts the smallest tracked one (its row loses it, the row goes when empty), a
// block not larger than the smallest is dropped; each counts in dropped().  Freeing an evicted block is untracked.
void test_block_table_full_evicts_smallest()
{
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[0], 50, "a", "x", Mem::Sram));
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[1], 10, "b", "x", Mem::Sram));
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[2], 30, "a", "x", Mem::Sram));
  TEST_ASSERT_FALSE(s_reg.on_alloc(&s_mem[3], 10, "c", "x", Mem::Sram));
  TEST_ASSERT_EQUAL_UINT32(1, s_reg.dropped());
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[3], 11, "c", "x", Mem::Sram));
  TEST_ASSERT_EQUAL_UINT32(2, s_reg.dropped());
  TEST_ASSERT_NULL(entry("b", Mem::Sram));
  TEST_ASSERT_EQUAL_UINT32(11, entry("c", Mem::Sram)->bytes);
  TEST_ASSERT_EQUAL_size_t(3, s_reg.tracked_blocks());
  TEST_ASSERT_FALSE(s_reg.on_free(&s_mem[1]));
  // The smallest block is now c (11 B); a keeps both of its blocks.
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[4], 40, "d", "x", Mem::Sram));
  TEST_ASSERT_EQUAL_UINT32(3, s_reg.dropped());
  TEST_ASSERT_EQUAL_UINT32(80, entry("a", Mem::Sram)->bytes);
  TEST_ASSERT_EQUAL_UINT32(2, entry("a", Mem::Sram)->count);
  TEST_ASSERT_NULL(entry("c", Mem::Sram));
  // An evicted block of a row that keeps others: the row loses only that block (a 30 B < e 45 B).
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[5], 45, "e", "x", Mem::Sram));
  TEST_ASSERT_EQUAL_UINT32(50, entry("a", Mem::Sram)->bytes);
  TEST_ASSERT_EQUAL_UINT32(1, entry("a", Mem::Sram)->count);
}

// Full entry table: a new row larger than the smallest evicts that row with its tracked blocks; a new row not larger
// is refused and nothing changes; an existing row still updates.
void test_entry_table_full_evicts_smallest()
{
  TEST_ASSERT_TRUE(s_reg.set("a", "x", Mem::Psram, Usage{40, 1, 40, 0, 0}));
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[0], 5, "b", "x", Mem::Psram));
  TEST_ASSERT_TRUE(s_reg.set("c", "x", Mem::Psram, Usage{20, 1, 20, 0, 0}));
  TEST_ASSERT_TRUE(s_reg.set("d", "x", Mem::Psram, Usage{30, 1, 30, 0, 0}));
  TEST_ASSERT_FALSE(s_reg.set("e", "x", Mem::Psram, Usage{5, 1, 5, 0, 0}));
  TEST_ASSERT_EQUAL_UINT32(1, s_reg.dropped());
  TEST_ASSERT_EQUAL_size_t(4, s_reg.size());
  TEST_ASSERT_TRUE(s_reg.set("e", "x", Mem::Psram, Usage{25, 1, 25, 0, 0}));
  TEST_ASSERT_EQUAL_UINT32(2, s_reg.dropped());
  TEST_ASSERT_NULL(entry("b", Mem::Psram));
  TEST_ASSERT_EQUAL_size_t(0, s_reg.tracked_blocks());
  TEST_ASSERT_FALSE(s_reg.on_free(&s_mem[0]));
  // A new tracked block of a new name evicts the smallest row (c, 20 B) when it is larger.
  TEST_ASSERT_TRUE(s_reg.on_alloc(&s_mem[1], 21, "f", "x", Mem::Psram));
  TEST_ASSERT_NULL(entry("c", Mem::Psram));
  TEST_ASSERT_EQUAL_UINT32(21, entry("f", Mem::Psram)->bytes);
  TEST_ASSERT_TRUE(s_reg.set("a", "x", Mem::Psram, Usage{41, 1, 41, 0, 0}));
  TEST_ASSERT_EQUAL_UINT32(3, s_reg.dropped());
}

// set() replaces the values (not adds) and keeps peak and limit; zero bytes and count remove the row.
void test_set_replaces_and_zero_removes()
{
  s_reg.set("lua heap", "clu", Mem::Psram, Usage{60000, 0, 0, 61000, 2097152});
  s_reg.set("lua heap", "clu", Mem::Psram, Usage{50000, 0, 0, 61000, 2097152});
  const Entry *e = entry("lua heap", Mem::Psram);
  TEST_ASSERT_EQUAL_UINT32(50000, e->bytes);
  TEST_ASSERT_EQUAL_UINT32(61000, e->peak);
  TEST_ASSERT_EQUAL_UINT32(2097152, e->limit);
  s_reg.set("lua heap", "clu", Mem::Psram, Usage{});
  TEST_ASSERT_NULL(entry("lua heap", Mem::Psram));
  // Removing a missing row is not an error.
  TEST_ASSERT_TRUE(s_reg.set("none", "x", Mem::Psram, Usage{}));
}

// A table with objects of 0 bytes reported (count only) stays listed.
void test_set_count_only_kept()
{
  s_reg.set("t", "x", Mem::Psram, Usage{0, 3, 0, 0, 0});
  TEST_ASSERT_NOT_NULL(entry("t", Mem::Psram));
}

// replace_owner(): a table gone after a reload leaves, the others are updated, other owners stay.
void test_replace_owner_drops_missing_rows()
{
  s_reg.set("other", "ui", Mem::Psram, Usage{5, 1, 5, 0, 0});
  mem_registry::Row rows[2];
  rows[0].name = "thermostat";
  rows[0].usage = Usage{3160, 1, 3160, 0, 0};
  rows[1].name = "calendar";
  rows[1].usage = Usage{360, 2, 180, 0, 0};
  TEST_ASSERT_TRUE(s_reg.replace_owner("plugins", rows, 2));
  TEST_ASSERT_EQUAL_size_t(3, s_reg.size());
  rows[0].usage = Usage{6320, 2, 3160, 0, 0, 64};
  TEST_ASSERT_TRUE(s_reg.replace_owner("plugins", rows, 1));
  TEST_ASSERT_EQUAL_UINT32(64, entry("thermostat", Mem::Psram)->max_count);
  TEST_ASSERT_NULL(entry("calendar", Mem::Psram));
  TEST_ASSERT_EQUAL_UINT32(2, entry("thermostat", Mem::Psram)->count);
  TEST_ASSERT_NOT_NULL(entry("other", Mem::Psram));
  TEST_ASSERT_TRUE(s_reg.replace_owner("plugins", rows, 0));
  TEST_ASSERT_EQUAL_size_t(1, s_reg.size());
}

// replace_owner() leaves a row with a tracked block as it is.
void test_replace_owner_keeps_tracked_row()
{
  s_reg.on_alloc(&s_mem[0], 64, "shared", "plugins", Mem::Psram);
  TEST_ASSERT_TRUE(s_reg.replace_owner("plugins", nullptr, 0));
  const Entry *e = entry("shared", Mem::Psram);
  TEST_ASSERT_NOT_NULL(e);
  TEST_ASSERT_EQUAL_UINT32(64, e->bytes);
  TEST_ASSERT_EQUAL_UINT32(1, e->count);
  TEST_ASSERT_TRUE(s_reg.on_free(&s_mem[0]));
  TEST_ASSERT_EQUAL_size_t(0, s_reg.size());
}

// Names longer than the field are cut, not overflowing.
void test_long_name_cut()
{
  s_reg.set("a_very_long_block_name_beyond_the_field", "owner_name_too_long", Mem::Sram, Usage{1, 1, 1, 0, 0});
  const Entry &e = s_reg.at(0);
  TEST_ASSERT_EQUAL_size_t(mem_registry::kNameLen - 1, std::strlen(e.name));
  TEST_ASSERT_EQUAL_STRING("owner_name_too_", e.owner);
}

// The view keeps one memory kind, skips empty rows, sorts by size and equal sizes by name.
void test_sort_view_by_size_then_name()
{
  Entry rows[5] = {};
  const char *names[5] = {"small", "big", "sram", "tie_b", "tie_a"};
  const std::uint32_t sizes[5] = {10, 500, 999, 50, 50};
  const Mem mems[5] = {Mem::Psram, Mem::Psram, Mem::Sram, Mem::Psram, Mem::Psram};
  for (int i = 0; i < 5; ++i)
  {
    std::strcpy(rows[i].name, names[i]);
    rows[i].bytes = sizes[i];
    rows[i].mem = mems[i];
  }
  Entry empty = {};
  std::strcpy(empty.name, "empty");
  empty.mem = Mem::Psram;
  const Entry *view[6];
  TEST_ASSERT_EQUAL_size_t(4, mem_registry::sort_view(rows, 5, Mem::Psram, view, 6));
  TEST_ASSERT_EQUAL_STRING("big", view[0]->name);
  TEST_ASSERT_EQUAL_STRING("tie_a", view[1]->name);
  TEST_ASSERT_EQUAL_STRING("tie_b", view[2]->name);
  TEST_ASSERT_EQUAL_STRING("small", view[3]->name);
  TEST_ASSERT_EQUAL_size_t(0, mem_registry::sort_view(&empty, 1, Mem::Psram, view, 6));
  // At most `max` rows: the largest ones, also when they come late in the input.
  TEST_ASSERT_EQUAL_size_t(2, mem_registry::sort_view(rows, 5, Mem::Psram, view, 2));
  TEST_ASSERT_EQUAL_UINT64(550, mem_registry::listed_bytes(view, 2));
}

// Listed sum and the unattributed rest, also when the list covers more than the use.
void test_unattributed_rest()
{
  Entry rows[2] = {};
  rows[0].bytes = 300;
  rows[1].bytes = 200;
  const Entry *view[2] = {&rows[0], &rows[1]};
  TEST_ASSERT_EQUAL_UINT64(500, mem_registry::listed_bytes(view, 2));
  TEST_ASSERT_EQUAL_UINT32(700, mem_registry::unattributed(1200, 500));
  TEST_ASSERT_EQUAL_UINT32(0, mem_registry::unattributed(500, 500));
  TEST_ASSERT_EQUAL_UINT32(0, mem_registry::unattributed(400, 500));
  TEST_ASSERT_EQUAL_UINT64(0, mem_registry::listed_bytes(view, 0));
}

// XIP pages of the 0.1.261 image (build/psram-report.md): text 0x42000020..0x421b8b30 and rodata
// 0x3c1c0020..0x3c374b54 take 28 pages each; page boundaries exactly.
void test_xip_pages()
{
  TEST_ASSERT_EQUAL_UINT32(28, mem_registry::xip_pages(0x42000020u, 0x421b8b30u));
  TEST_ASSERT_EQUAL_UINT32(28, mem_registry::xip_pages(0x3c1c0020u, 0x3c374b54u));
  TEST_ASSERT_EQUAL_UINT32(1, mem_registry::xip_pages(0x10000u, 0x20000u));  // exactly one page
  TEST_ASSERT_EQUAL_UINT32(2, mem_registry::xip_pages(0x10000u, 0x20001u));  // one byte over
  TEST_ASSERT_EQUAL_UINT32(2, mem_registry::xip_pages(0x1ffffu, 0x20001u));  // straddles a boundary
  TEST_ASSERT_EQUAL_UINT32(0, mem_registry::xip_pages(0x20000u, 0x20000u));
  TEST_ASSERT_EQUAL_UINT32(0, mem_registry::xip_pages(0x20001u, 0x20000u));
}

// Pages saved by moving bytes out of rodata (D-47): the 0.1.265 rodata (12 pages) and the 1 062 243 B of fonts
// and skins it no longer holds; exact page boundaries; nothing moved or an empty range saves nothing.
void test_xip_pages_saved()
{
  // 0.1.265: rodata 0x3c1c0020..0x3c273bac (736 140 B) = 12 pages; with the 1 062 243 B of assets 28 pages.
  TEST_ASSERT_EQUAL_UINT32(28, mem_registry::xip_pages(0x3c1c0020u, 0x3c1c0020u + 736140u + 1062243u));
  TEST_ASSERT_EQUAL_UINT32(16, mem_registry::xip_pages_saved(0x3c1c0020u, 0x3c1c0020u + 736140u, 1062243u));
  TEST_ASSERT_EQUAL_UINT32(0, mem_registry::xip_pages_saved(0x10000u, 0x18000u, 0x8000u));  // fills the page
  TEST_ASSERT_EQUAL_UINT32(1, mem_registry::xip_pages_saved(0x10000u, 0x18000u, 0x8001u));  // one byte over
  TEST_ASSERT_EQUAL_UINT32(0, mem_registry::xip_pages_saved(0x10000u, 0x18000u, 0));
  TEST_ASSERT_EQUAL_UINT32(0, mem_registry::xip_pages_saved(0x20000u, 0x20000u, 0x10000u));
}

// Partition names of esp_partition.h, nullptr for unknown values.
void test_partition_names()
{
  TEST_ASSERT_EQUAL_STRING("app", mem_registry::partition_type_name(0));
  TEST_ASSERT_EQUAL_STRING("data", mem_registry::partition_type_name(1));
  TEST_ASSERT_EQUAL_STRING("bootloader", mem_registry::partition_type_name(2));
  TEST_ASSERT_EQUAL_STRING("partition_table", mem_registry::partition_type_name(3));
  TEST_ASSERT_NULL(mem_registry::partition_type_name(0x40));
  TEST_ASSERT_EQUAL_STRING("factory", mem_registry::partition_subtype_name(0, 0x00));
  TEST_ASSERT_EQUAL_STRING("ota_0", mem_registry::partition_subtype_name(0, 0x10));
  TEST_ASSERT_EQUAL_STRING("ota_15", mem_registry::partition_subtype_name(0, 0x1f));
  TEST_ASSERT_EQUAL_STRING("test", mem_registry::partition_subtype_name(0, 0x20));
  TEST_ASSERT_NULL(mem_registry::partition_subtype_name(0, 0x21));
  TEST_ASSERT_EQUAL_STRING("ota", mem_registry::partition_subtype_name(1, 0x00));
  TEST_ASSERT_EQUAL_STRING("nvs", mem_registry::partition_subtype_name(1, 0x02));
  TEST_ASSERT_EQUAL_STRING("coredump", mem_registry::partition_subtype_name(1, 0x03));
  TEST_ASSERT_EQUAL_STRING("littlefs", mem_registry::partition_subtype_name(1, 0x83));
  TEST_ASSERT_NULL(mem_registry::partition_subtype_name(1, 0x7f));
  TEST_ASSERT_NULL(mem_registry::partition_subtype_name(2, 0x00));
}

// Heap walk tally: blocks of two regions kept apart, free bytes summed, the largest free block per region,
// used blocks counted but not free.
void test_heap_regions_split_by_region()
{
  mem_registry::HeapRegions t;
  t.add(0x3FC90000u, 0x3FCF0000u, 4000, false);
  t.add(0x3FC90000u, 0x3FCF0000u, 9000, false);
  t.add(0x3FC90000u, 0x3FCF0000u, 20000, true);
  t.add(0x3FCF0000u, 0x3FCF8000u, 31700, false);
  TEST_ASSERT_EQUAL_UINT32(2, t.count());
  TEST_ASSERT_EQUAL_UINT32(13000, t.at(0).free);
  TEST_ASSERT_EQUAL_UINT32(9000, t.at(0).largest);
  TEST_ASSERT_EQUAL_UINT32(3, t.at(0).blocks);
  TEST_ASSERT_EQUAL_UINT32(0x3FCF0000u, t.at(0).end);
  TEST_ASSERT_EQUAL_UINT32(31700, t.at(1).free);
  TEST_ASSERT_EQUAL_UINT32(31700, t.at(1).largest);
  TEST_ASSERT_EQUAL_UINT32(0, t.overflow());
}

// More regions than the table holds: the extra ones are only counted, the first kMaxRegions stay.
void test_heap_regions_overflow()
{
  mem_registry::HeapRegions t;
  for (std::uintptr_t i = 0; i <= mem_registry::HeapRegions::kMaxRegions; ++i)
  {
    t.add(0x1000u * (i + 1), 0x1000u * (i + 2), 16, false);
  }
  TEST_ASSERT_EQUAL_UINT32(mem_registry::HeapRegions::kMaxRegions, t.count());
  TEST_ASSERT_EQUAL_UINT32(1, t.overflow());
}

// A step row keeps the name, the owner, the bytes taken (before - after) and the free bytes after it.
void test_boot_step_added()
{
  mem_registry::BootSteps t;
  TEST_ASSERT_TRUE(t.add("workspace", "clu", 100000, 62008) == mem_registry::StepAdd::Added);
  TEST_ASSERT_EQUAL_UINT32(1, t.count());
  TEST_ASSERT_EQUAL_STRING("workspace", t.at(0).name);
  TEST_ASSERT_EQUAL_STRING("clu", t.at(0).owner);
  TEST_ASSERT_EQUAL_INT32(37992, t.at(0).taken);
  TEST_ASSERT_EQUAL_UINT32(62008, t.at(0).free_after);
}

// The largest free block after a step is kept with the row; a repeated step keeps the first figure; no figure is 0.
void test_boot_step_largest_after()
{
  mem_registry::BootSteps t;
  t.add("eth", "net", 90000, 70000, 31744);
  t.add("eth", "net", 90000, 60000, 8192);
  t.add("idle", "app", 70000, 70000);
  TEST_ASSERT_EQUAL_UINT32(31744, t.at(0).largest_after);
  TEST_ASSERT_EQUAL_UINT32(0, t.at(1).largest_after);
}

// A step that freed more than it took has a negative figure; an unchanged heap gives 0.
void test_boot_step_negative_and_zero()
{
  mem_registry::BootSteps t;
  t.add("file buffer", "cluplug", 50000, 62288);
  t.add("idle", "app", 70000, 70000);
  TEST_ASSERT_EQUAL_INT32(-12288, t.at(0).taken);
  TEST_ASSERT_EQUAL_INT32(0, t.at(1).taken);
  TEST_ASSERT_EQUAL_INT32(-12288, mem_registry::taken_bytes(50000, 62288));
}

// The same name and owner again (compared by text, not by pointer) keeps the first row; the same name of another
// owner is a new row.
void test_boot_step_repeated_keeps_first()
{
  mem_registry::BootSteps t;
  char name[] = "lua state";
  t.add("lua state", "clu", 1000, 900);
  TEST_ASSERT_TRUE(t.add(name, "clu", 5000, 100) == mem_registry::StepAdd::Repeated);
  TEST_ASSERT_EQUAL_UINT32(1, t.count());
  TEST_ASSERT_EQUAL_INT32(100, t.at(0).taken);
  TEST_ASSERT_TRUE(t.add("lua state", "mqtt", 5000, 4000) == mem_registry::StepAdd::Added);
  TEST_ASSERT_EQUAL_UINT32(2, t.count());
}

// The table takes kCap rows; the next distinct step is counted as dropped, a repeated one is not.
void test_boot_step_full()
{
  mem_registry::BootSteps t;
  static char names[mem_registry::BootSteps::kCap + 1][8];
  for (std::size_t i = 0; i < mem_registry::BootSteps::kCap; ++i)
  {
    std::snprintf(names[i], sizeof names[i], "s%u", static_cast<unsigned>(i));
    TEST_ASSERT_TRUE(t.add(names[i], "app", 10, 9) == mem_registry::StepAdd::Added);
  }
  std::snprintf(names[mem_registry::BootSteps::kCap], 8, "extra");
  TEST_ASSERT_TRUE(t.add(names[mem_registry::BootSteps::kCap], "app", 10, 9) == mem_registry::StepAdd::Full);
  TEST_ASSERT_TRUE(t.add(names[0], "app", 10, 9) == mem_registry::StepAdd::Repeated);
  TEST_ASSERT_EQUAL_UINT32(mem_registry::BootSteps::kCap, t.count());
  TEST_ASSERT_EQUAL_UINT32(1, t.dropped());
}

// A row without a name or an owner is refused and not counted.
void test_boot_step_invalid()
{
  mem_registry::BootSteps t;
  TEST_ASSERT_TRUE(t.add(nullptr, "app", 10, 9) == mem_registry::StepAdd::Invalid);
  TEST_ASSERT_TRUE(t.add("x", nullptr, 10, 9) == mem_registry::StepAdd::Invalid);
  TEST_ASSERT_EQUAL_UINT32(0, t.count());
  TEST_ASSERT_EQUAL_UINT32(0, t.dropped());
}

// The total of one owner sums its rows only; nullptr sums every row.
void test_boot_step_total()
{
  mem_registry::BootSteps t;
  t.add("workspace", "clu", 1000, 600);
  t.add("lua state", "clu", 600, 500);
  t.add("mqtt state", "mqtt", 500, 450);
  TEST_ASSERT_EQUAL_INT32(500, t.total("clu"));
  TEST_ASSERT_EQUAL_INT32(50, t.total("mqtt"));
  TEST_ASSERT_EQUAL_INT32(0, t.total("net"));
  TEST_ASSERT_EQUAL_INT32(550, t.total(nullptr));
}

// Unity runner.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_alloc_counts_blocks_per_name);
  RUN_TEST(test_alloc_mixed_sizes_clear_item_size);
  RUN_TEST(test_same_name_other_memory_is_separate);
  RUN_TEST(test_free_by_address_and_row_removed);
  RUN_TEST(test_free_untracked_is_ignored);
  RUN_TEST(test_removed_row_keeps_later_blocks);
  RUN_TEST(test_block_table_full_drops);
  RUN_TEST(test_entry_table_full_drops);
  RUN_TEST(test_block_table_full_evicts_smallest);
  RUN_TEST(test_entry_table_full_evicts_smallest);
  RUN_TEST(test_repeated_row_refusal_counted_once);
  RUN_TEST(test_left_out_row_forgotten);
  RUN_TEST(test_left_out_list_full_counts_every_refusal);
  RUN_TEST(test_set_replaces_and_zero_removes);
  RUN_TEST(test_set_count_only_kept);
  RUN_TEST(test_replace_owner_drops_missing_rows);
  RUN_TEST(test_replace_owner_keeps_tracked_row);
  RUN_TEST(test_long_name_cut);
  RUN_TEST(test_sort_view_by_size_then_name);
  RUN_TEST(test_unattributed_rest);
  RUN_TEST(test_xip_pages);
  RUN_TEST(test_xip_pages_saved);
  RUN_TEST(test_partition_names);
  RUN_TEST(test_heap_regions_split_by_region);
  RUN_TEST(test_heap_regions_overflow);
  RUN_TEST(test_boot_step_added);
  RUN_TEST(test_boot_step_largest_after);
  RUN_TEST(test_boot_step_negative_and_zero);
  RUN_TEST(test_boot_step_repeated_keeps_first);
  RUN_TEST(test_boot_step_full);
  RUN_TEST(test_boot_step_invalid);
  RUN_TEST(test_boot_step_total);
  return UNITY_END();
}
