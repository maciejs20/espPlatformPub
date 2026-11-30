// Native tests of the JSON object of the CPU load result (lib/core/core_cpu_load).
// Run: pio test -e native -f native/core/test_core_cpu_load
#include <unity.h>

#include <cstring>
#include <string>

#include "cpu_load_json.h"

using cpuload::Snapshot;
using cpuload::TaskLoad;

namespace
{

// Neutral label hook of the tests: "c0", "c1".
const char *test_label(uint8_t core)
{
  return core == 0 ? "c0" : "c1";
}

// Appends task `name` to `s` with its core, priority and load.
void add_task(Snapshot &s, const char *name, int8_t core, uint8_t prio, uint16_t permille)
{
  TaskLoad &t = s.tasks[s.task_count++];
  std::strncpy(t.name, name, sizeof(t.name) - 1);
  t.core = core;
  t.prio = prio;
  t.permille = permille;
}

// A valid window of 2003 ms, cores 87 and 412 per mille, three tasks (one without affinity).
Snapshot sample_snapshot()
{
  Snapshot s;
  s.valid = true;
  s.window_ms = 2003;
  s.core_permille[0] = 87;
  s.core_permille[1] = 412;
  add_task(s, "ui", 1, 4, 301);
  add_task(s, "IDLE0", 0, 0, 913);
  add_task(s, "loopTask", -1, 1, 5);
  return s;
}

// The serialized object fill_json() writes for `s` with `label`.
std::string render(const Snapshot &s, cpuload::CoreLabel label)
{
  JsonDocument doc;
  cpuload::fill_json(doc.to<JsonObject>(), s, label);
  std::string out;
  serializeJson(doc, out);
  return out;
}

} // namespace

// Nothing to reset: every test builds its own snapshot.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// A busy lock gives {"busy": true} alone, also when the result fields hold values.
void test_busy_alone()
{
  Snapshot s = sample_snapshot();
  s.read_ok = false;
  TEST_ASSERT_EQUAL_STRING("{\"busy\":true}", render(s, test_label).c_str());
  Snapshot empty;
  empty.read_ok = false;
  TEST_ASSERT_EQUAL_STRING("{\"busy\":true}", render(empty, nullptr).c_str());
}

// No window yet: an empty object.
void test_invalid_empty_object()
{
  TEST_ASSERT_EQUAL_STRING("{}", render(Snapshot{}, test_label).c_str());
}

// A valid result with the label hook: exact field order, types and the -1 core.
void test_valid_with_labels()
{
  TEST_ASSERT_EQUAL_STRING(
      "{\"window_ms\":2003,\"cores_permille\":[87,412],\"cores\":[{\"core\":0,\"label\":\"c0\",\"permille\":87},"
      "{\"core\":1,\"label\":\"c1\",\"permille\":412}],\"tasks\":[{\"name\":\"ui\",\"core\":1,\"prio\":4,"
      "\"permille\":301},{\"name\":\"IDLE0\",\"core\":0,\"prio\":0,\"permille\":913},{\"name\":\"loopTask\","
      "\"core\":-1,\"prio\":1,\"permille\":5}]}",
      render(sample_snapshot(), test_label).c_str());
}

// Without the hook the core rows carry no label.
void test_valid_without_labels()
{
  TEST_ASSERT_EQUAL_STRING(
      "{\"window_ms\":2003,\"cores_permille\":[87,412],\"cores\":[{\"core\":0,\"permille\":87},"
      "{\"core\":1,\"permille\":412}],\"tasks\":[{\"name\":\"ui\",\"core\":1,\"prio\":4,\"permille\":301},"
      "{\"name\":\"IDLE0\",\"core\":0,\"prio\":0,\"permille\":913},{\"name\":\"loopTask\",\"core\":-1,\"prio\":1,"
      "\"permille\":5}]}",
      render(sample_snapshot(), nullptr).c_str());
}

// A valid window without tasks keeps the empty task array.
void test_valid_without_tasks()
{
  Snapshot s;
  s.valid = true;
  TEST_ASSERT_EQUAL_STRING("{\"window_ms\":0,\"cores_permille\":[0,0],\"cores\":[{\"core\":0,\"permille\":0},"
                           "{\"core\":1,\"permille\":0}],\"tasks\":[]}",
                           render(s, nullptr).c_str());
}

// A task name of the full kernel length (15 characters) is written whole; a count above the table writes only the
// table (kTopTasks rows).
void test_task_name_length_and_count_bound()
{
  Snapshot s;
  s.valid = true;
  for (size_t i = 0; i < cpuload::kTopTasks; ++i)
  {
    add_task(s, "abcdefghijklmno", 0, 1, 2);
  }
  s.task_count = cpuload::kTopTasks + 1;
  JsonDocument doc;
  cpuload::fill_json(doc.to<JsonObject>(), s, nullptr);
  TEST_ASSERT_EQUAL_UINT(cpuload::kTopTasks, doc["tasks"].size());
  TEST_ASSERT_EQUAL_STRING("abcdefghijklmno", doc["tasks"][11]["name"].as<const char *>());
}

// A null object (a document member that could not be created) takes no writes and nothing breaks.
void test_null_object_ignored()
{
  JsonObject none;
  cpuload::fill_json(none, sample_snapshot(), test_label);
  Snapshot busy;
  busy.read_ok = false;
  cpuload::fill_json(none, busy, nullptr);
  TEST_ASSERT_TRUE(none.isNull());
  TEST_ASSERT_EQUAL_UINT(0, none.size());
}

// A document without memory ends empty and reports the overflow; nothing breaks.
void test_out_of_memory_reports_overflow()
{
  struct NoAlloc : ArduinoJson::Allocator
  {
    void *allocate(size_t) override { return nullptr; }
    void deallocate(void *) override {}
    void *reallocate(void *, size_t) override { return nullptr; }
  } alloc;
  JsonDocument doc(&alloc);
  cpuload::fill_json(doc.to<JsonObject>(), sample_snapshot(), test_label);
  TEST_ASSERT_TRUE(doc.overflowed());
  TEST_ASSERT_EQUAL_UINT(0, doc.size());
  JsonDocument busy_doc(&alloc);
  Snapshot busy;
  busy.read_ok = false;
  cpuload::fill_json(busy_doc.to<JsonObject>(), busy, nullptr);
  TEST_ASSERT_TRUE(busy_doc.overflowed());
}

// With the averages each core row gets "avg_permille" {"m1", "m15", "h1"} and "avg_covered_s" after "permille"; the
// rest of the object is unchanged (0.11.0).
void test_valid_with_averages()
{
  Snapshot s;
  s.valid = true;
  s.window_ms = 2000;
  s.core_permille[0] = 87;
  s.core_permille[1] = 412;
  s.avg_valid = true;
  s.avg_permille[0][0] = 90;
  s.avg_permille[0][1] = 80;
  s.avg_permille[0][2] = 70;
  s.avg_permille[1][0] = 400;
  s.avg_permille[1][1] = 300;
  s.avg_permille[1][2] = 200;
  s.avg_covered_s = 1830;
  TEST_ASSERT_EQUAL_STRING("{\"window_ms\":2000,\"cores_permille\":[87,412],\"cores\":["
                           "{\"core\":0,\"label\":\"c0\",\"permille\":87,"
                           "\"avg_permille\":{\"m1\":90,\"m15\":80,\"h1\":70},\"avg_covered_s\":1830},"
                           "{\"core\":1,\"label\":\"c1\",\"permille\":412,"
                           "\"avg_permille\":{\"m1\":400,\"m15\":300,\"h1\":200},\"avg_covered_s\":1830}],"
                           "\"tasks\":[]}",
                           render(s, test_label).c_str());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_busy_alone);
  RUN_TEST(test_invalid_empty_object);
  RUN_TEST(test_valid_with_labels);
  RUN_TEST(test_valid_without_labels);
  RUN_TEST(test_valid_without_tasks);
  RUN_TEST(test_valid_with_averages);
  RUN_TEST(test_task_name_length_and_count_bound);
  RUN_TEST(test_null_object_ignored);
  RUN_TEST(test_out_of_memory_reports_overflow);
  return UNITY_END();
}
