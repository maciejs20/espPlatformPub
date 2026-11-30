// Native tests of the log ring buffer (lib/core/log_ring): pio test -e native
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "log_ring.h"

namespace
{

constexpr size_t kSlots = 4;
constexpr size_t kText = 16;

alignas(4) uint8_t g_storage[1024];
logring::LogRing g_ring;

// Pushes text `s` with `level` and timestamp `ts` into the shared test ring.
void push_str(const char *s, uint8_t level = 3, uint32_t ts = 0)
{
  g_ring.push(ts, level, s, std::strlen(s));
}

// Texts of the entries newer than `since` (at most `max`, 0 = all).
std::vector<std::string> collect(uint32_t since, size_t max = 0)
{
  std::vector<std::string> out;
  g_ring.for_each_since(since, [&](const logring::EntryView &e) { out.emplace_back(e.text, e.length); }, max);
  return out;
}

} // namespace

// Unity hook: fills the storage with a pattern and initialises the shared ring.
void setUp()
{
  std::memset(g_storage, 0xA5, sizeof(g_storage));
  TEST_ASSERT_TRUE(g_ring.init(g_storage, sizeof(g_storage), kSlots, kText));
}

// Unity hook (nothing to clean up).
void tearDown() {}

// init() refuses missing storage, zero slots or text, too little memory and a misaligned buffer.
void test_init_rejects_bad_parameters()
{
  logring::LogRing r;
  TEST_ASSERT_FALSE(r.init(nullptr, 100, 2, 8));
  TEST_ASSERT_FALSE(r.init(g_storage, sizeof(g_storage), 0, 8));
  TEST_ASSERT_FALSE(r.init(g_storage, sizeof(g_storage), 2, 0));
  TEST_ASSERT_FALSE(r.init(g_storage, 8, 2, 8)); // za mało pamięci
  TEST_ASSERT_FALSE(r.init(g_storage + 1, sizeof(g_storage) - 1, 2, 8)); // brak wyrównania
  TEST_ASSERT_FALSE(r.ready());
  TEST_ASSERT_EQUAL_UINT32(0, r.push(0, 0, "x", 1));
}

// A fresh ring is empty: next id 1, no oldest id, nothing to read.
void test_empty_ring()
{
  TEST_ASSERT_EQUAL_size_t(0, g_ring.size());
  TEST_ASSERT_EQUAL_UINT32(1, g_ring.next_id());
  TEST_ASSERT_EQUAL_UINT32(0, g_ring.oldest_id());
  TEST_ASSERT_EQUAL_size_t(0, collect(0).size());
}

// Pushed entries get ids 1, 2, ... and keep their timestamp, level and text.
void test_push_assigns_increasing_ids_and_keeps_fields()
{
  TEST_ASSERT_EQUAL_UINT32(1, g_ring.push(100, 2, "alpha", 5));
  TEST_ASSERT_EQUAL_UINT32(2, g_ring.push(200, 4, "beta", 4));
  std::vector<logring::EntryView> seen;
  g_ring.for_each_since(0, [&](const logring::EntryView &e) { seen.push_back(e); });
  TEST_ASSERT_EQUAL_size_t(2, seen.size());
  TEST_ASSERT_EQUAL_UINT32(1, seen[0].id);
  TEST_ASSERT_EQUAL_UINT32(100, seen[0].timestamp_ms);
  TEST_ASSERT_EQUAL_UINT8(2, seen[0].level);
  TEST_ASSERT_EQUAL_STRING("alpha", seen[0].text);
  TEST_ASSERT_EQUAL_UINT32(2, seen[1].id);
  TEST_ASSERT_EQUAL_STRING("beta", seen[1].text);
}

// A full ring replaces its oldest entry.
void test_overflow_drops_oldest()
{
  for (int i = 0; i < 6; ++i)
  {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "m%d", i);
    push_str(buf);
  }
  TEST_ASSERT_EQUAL_size_t(kSlots, g_ring.size());
  TEST_ASSERT_EQUAL_UINT32(3, g_ring.oldest_id());
  TEST_ASSERT_EQUAL_UINT32(7, g_ring.next_id());
  auto all = collect(0);
  TEST_ASSERT_EQUAL_size_t(4, all.size());
  TEST_ASSERT_EQUAL_STRING("m2", all[0].c_str());
  TEST_ASSERT_EQUAL_STRING("m5", all[3].c_str());
}

// Reading since an id returns only the newer entries.
void test_since_id_returns_only_newer()
{
  push_str("a");
  push_str("b");
  push_str("c");
  auto newer = collect(3);
  TEST_ASSERT_EQUAL_size_t(1, newer.size());
  TEST_ASSERT_EQUAL_STRING("c", newer[0].c_str());
  TEST_ASSERT_EQUAL_size_t(0, collect(g_ring.next_id()).size());
}

// The max_entries argument limits the visited entries.
void test_max_entries_limits_visit()
{
  push_str("a");
  push_str("b");
  push_str("c");
  auto two = collect(0, 2);
  TEST_ASSERT_EQUAL_size_t(2, two.size());
  TEST_ASSERT_EQUAL_STRING("a", two[0].c_str());
}

// Text over the slot capacity is cut and NUL-terminated.
void test_long_text_is_truncated_and_terminated()
{
  const char *longText = "0123456789ABCDEFGHIJ"; // 20 > kText
  push_str(longText);
  auto all = collect(0);
  TEST_ASSERT_EQUAL_size_t(1, all.size());
  TEST_ASSERT_EQUAL_size_t(kText, all[0].size());
  TEST_ASSERT_EQUAL_STRING("0123456789ABCDEF", all[0].c_str());
}

// A null text is stored as an empty one.
void test_null_text_stored_as_empty()
{
  TEST_ASSERT_EQUAL_UINT32(1, g_ring.push(0, 1, nullptr, 10));
  auto all = collect(0);
  TEST_ASSERT_EQUAL_size_t(1, all.size());
  TEST_ASSERT_EQUAL_size_t(0, all[0].size());
}

// clear() empties the ring but ids keep counting.
void test_clear_keeps_numbering()
{
  push_str("a");
  push_str("b");
  g_ring.clear();
  TEST_ASSERT_EQUAL_size_t(0, g_ring.size());
  TEST_ASSERT_EQUAL_UINT32(3, g_ring.push(0, 0, "c", 1));
  auto all = collect(0);
  TEST_ASSERT_EQUAL_size_t(1, all.size());
  TEST_ASSERT_EQUAL_STRING("c", all[0].c_str());
}

// No write lands outside the storage given to init().
void test_does_not_write_outside_storage()
{
  const size_t need = logring::LogRing::storage_size(kSlots, kText);
  TEST_ASSERT_TRUE(need < sizeof(g_storage));
  for (int i = 0; i < 50; ++i)
  {
    push_str("XXXXXXXXXXXXXXXXXXXXXXXXXXXXXXXX");
  }
  for (size_t i = need; i < sizeof(g_storage); ++i)
  {
    TEST_ASSERT_EQUAL_HEX8(0xA5, g_storage[i]);
  }
}

// Entries a reader skipped: none when it got what it expected (or an older id), the gap otherwise.
void test_skipped_counts_overwritten_entries()
{
  TEST_ASSERT_EQUAL_UINT32(0, logring::skipped(5, 5));
  TEST_ASSERT_EQUAL_UINT32(0, logring::skipped(5, 4));
  TEST_ASSERT_EQUAL_UINT32(1, logring::skipped(5, 6));
  TEST_ASSERT_EQUAL_UINT32(95, logring::skipped(5, 100));
}

// Z-546: free stack exactly at the threshold formats; one byte less stores the raw text.
void test_idf_log_formats_at_threshold()
{
  TEST_ASSERT_TRUE(logring::idf_log_can_format(0x1000 + 1536, 0x1000, 1536));
  TEST_ASSERT_FALSE(logring::idf_log_can_format(0x1000 + 1535, 0x1000, 1536));
  TEST_ASSERT_TRUE(logring::idf_log_can_format(0x1000 + 1537, 0x1000, 1536));
}

// Z-546: a stack pointer at or below the stack start (overflow) or an unknown start (0) never formats.
void test_idf_log_raw_when_overflowed_or_unknown()
{
  TEST_ASSERT_FALSE(logring::idf_log_can_format(0x1000, 0x1000, 1536));
  TEST_ASSERT_FALSE(logring::idf_log_can_format(0x0F00, 0x1000, 1536));
  TEST_ASSERT_FALSE(logring::idf_log_can_format(0x9000, 0, 1536));
}

// Z-792 USB console: without a host the line is dropped whatever the driver would take (it is never written).
void test_console_write_dropped_without_host()
{
  TEST_ASSERT_EQUAL(static_cast<int>(logring::ConsoleWrite::Dropped),
                    static_cast<int>(logring::console_write_outcome(false, 0, 40)));
  TEST_ASSERT_EQUAL(static_cast<int>(logring::ConsoleWrite::Dropped),
                    static_cast<int>(logring::console_write_outcome(false, 40, 40)));
}

// Z-792 USB console: with a host, nothing taken by the full TX ring is a retry of the same line.
void test_console_write_retry_when_ring_full()
{
  TEST_ASSERT_EQUAL(static_cast<int>(logring::ConsoleWrite::Retry),
                    static_cast<int>(logring::console_write_outcome(true, 0, 40)));
  TEST_ASSERT_EQUAL(static_cast<int>(logring::ConsoleWrite::Retry),
                    static_cast<int>(logring::console_write_outcome(true, 0, 1)));
}

// Z-792 USB console: the whole line, a part of it (sending again would repeat that part) or an empty line is sent.
void test_console_write_sent_when_taken()
{
  TEST_ASSERT_EQUAL(static_cast<int>(logring::ConsoleWrite::Sent),
                    static_cast<int>(logring::console_write_outcome(true, 40, 40)));
  TEST_ASSERT_EQUAL(static_cast<int>(logring::ConsoleWrite::Sent),
                    static_cast<int>(logring::console_write_outcome(true, 39, 40)));
  TEST_ASSERT_EQUAL(static_cast<int>(logring::ConsoleWrite::Sent),
                    static_cast<int>(logring::console_write_outcome(true, 1, 40)));
  TEST_ASSERT_EQUAL(static_cast<int>(logring::ConsoleWrite::Sent),
                    static_cast<int>(logring::console_write_outcome(true, 0, 0)));
}

// Unity runner.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_init_rejects_bad_parameters);
  RUN_TEST(test_empty_ring);
  RUN_TEST(test_push_assigns_increasing_ids_and_keeps_fields);
  RUN_TEST(test_overflow_drops_oldest);
  RUN_TEST(test_since_id_returns_only_newer);
  RUN_TEST(test_max_entries_limits_visit);
  RUN_TEST(test_long_text_is_truncated_and_terminated);
  RUN_TEST(test_null_text_stored_as_empty);
  RUN_TEST(test_clear_keeps_numbering);
  RUN_TEST(test_does_not_write_outside_storage);
  RUN_TEST(test_skipped_counts_overwritten_entries);
  RUN_TEST(test_idf_log_formats_at_threshold);
  RUN_TEST(test_idf_log_raw_when_overflowed_or_unknown);
  RUN_TEST(test_console_write_dropped_without_host);
  RUN_TEST(test_console_write_retry_when_ring_full);
  RUN_TEST(test_console_write_sent_when_taken);
  return UNITY_END();
}
