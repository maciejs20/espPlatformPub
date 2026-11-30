// Tests of lib/core/core_flash_writes (flash write counter table).
// Run: pio test -e native -f native/core/test_flash_writes

#include <unity.h>

#include <ArduinoJson.h>

#include <cstdint>
#include <limits>
#include <string>

#include "flash_writes_table.h"

namespace
{
using flash_writes_table::Table;
// Writer names with static storage, as the contract requires.
const char *const kNames[] = {"w0", "w1", "w2", "w3", "w4", "w5", "w6", "w7", "w8", "w9", "w10", "w11", "w12", "w13"};

// JSON text of the table.
std::string json_of(const Table &t)
{
  JsonDocument doc;
  flash_writes_table::to_json(t, doc.to<JsonObject>());
  std::string s;
  serializeJson(doc, s);
  return s;
}
} // namespace

// Unity hook: nothing to set up (each test builds its own table).
void setUp()
{
}

// Unity hook: nothing to tear down.
void tearDown()
{
}

// A new name adds a row; the same name (another pointer, same text) finds it and adds up.
void test_note_adds_and_finds_by_name()
{
  Table t;
  char same[] = "settings";
  TEST_ASSERT_EQUAL(0, flash_writes_table::note(t, "settings", 100, 10));
  TEST_ASSERT_EQUAL(1, flash_writes_table::note(t, "boot_marker", 1, 20));
  TEST_ASSERT_EQUAL(0, flash_writes_table::note(t, same, 50, 30));
  TEST_ASSERT_EQUAL(2, t.count);
  TEST_ASSERT_EQUAL_UINT32(2, t.rows[0].ops);
  TEST_ASSERT_EQUAL_UINT64(150, t.rows[0].bytes);
  TEST_ASSERT_EQUAL_UINT32(30, t.rows[0].last_ms);
  TEST_ASSERT_FALSE(t.full);
}

// Writers past kMaxWriters go to one "other" row and set full; known writers still count in their own rows.
void test_full_table_counts_under_other()
{
  Table t;
  for (std::size_t i = 0; i < flash_writes_table::kMaxWriters; ++i)
  {
    flash_writes_table::note(t, kNames[i], 1, 1);
  }
  TEST_ASSERT_FALSE(t.full);
  TEST_ASSERT_EQUAL(flash_writes_table::kMaxWriters, flash_writes_table::note(t, kNames[12], 5, 2));
  TEST_ASSERT_EQUAL(flash_writes_table::kMaxWriters, flash_writes_table::note(t, kNames[13], 7, 3));
  TEST_ASSERT_EQUAL(0, flash_writes_table::note(t, kNames[0], 1, 4));
  TEST_ASSERT_TRUE(t.full);
  TEST_ASSERT_EQUAL(flash_writes_table::kMaxWriters + 1, t.count);
  TEST_ASSERT_EQUAL_STRING("other", t.rows[flash_writes_table::kMaxWriters].name);
  TEST_ASSERT_EQUAL_UINT32(2, t.rows[flash_writes_table::kMaxWriters].ops);
  TEST_ASSERT_EQUAL_UINT64(12, t.rows[flash_writes_table::kMaxWriters].bytes);
}

// A null name counts as "other" without setting full.
void test_null_name_is_other()
{
  Table t;
  flash_writes_table::note(t, nullptr, 3, 1);
  TEST_ASSERT_EQUAL_STRING("other", t.rows[0].name);
  TEST_ASSERT_FALSE(t.full);
}

// Operations and bytes hold at their maximum, in the rows and in the totals.
void test_counters_saturate()
{
  Table t;
  flash_writes_table::note(t, "a", 1, 1);
  flash_writes_table::note(t, "b", 1, 1);
  t.rows[0].ops = std::numeric_limits<std::uint32_t>::max();
  t.rows[0].bytes = std::numeric_limits<std::uint64_t>::max() - 1;
  flash_writes_table::note(t, "a", 10, 2);
  TEST_ASSERT_EQUAL_UINT32(std::numeric_limits<std::uint32_t>::max(), t.rows[0].ops);
  TEST_ASSERT_EQUAL_UINT64(std::numeric_limits<std::uint64_t>::max(), t.rows[0].bytes);
  TEST_ASSERT_EQUAL_UINT32(std::numeric_limits<std::uint32_t>::max(), flash_writes_table::total_ops(t));
  TEST_ASSERT_EQUAL_UINT64(std::numeric_limits<std::uint64_t>::max(), flash_writes_table::total_bytes(t));
}

// The JSON object is exact, rows in insertion order.
void test_json_exact()
{
  Table t;
  flash_writes_table::note(t, "settings", 120, 5000);
  flash_writes_table::note(t, "boot_marker", 1, 900);
  flash_writes_table::note(t, "settings", 120, 7000);
  TEST_ASSERT_EQUAL_STRING("{\"total_bytes\":241,\"total_ops\":3,\"writers\":["
                           "{\"name\":\"settings\",\"ops\":2,\"bytes\":240,\"last_ms\":7000},"
                           "{\"name\":\"boot_marker\",\"ops\":1,\"bytes\":1,\"last_ms\":900}],\"full\":false}",
                           json_of(t).c_str());
}

// An empty table gives zero totals and an empty list.
void test_json_empty()
{
  const Table t;
  TEST_ASSERT_EQUAL_STRING("{\"total_bytes\":0,\"total_ops\":0,\"writers\":[],\"full\":false}", json_of(t).c_str());
}

// Unity entry point.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_note_adds_and_finds_by_name);
  RUN_TEST(test_full_table_counts_under_other);
  RUN_TEST(test_null_name_is_other);
  RUN_TEST(test_counters_saturate);
  RUN_TEST(test_json_exact);
  RUN_TEST(test_json_empty);
  return UNITY_END();
}
