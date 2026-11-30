// Native tests of lib/net/mqtt_queue: the byte-bounded FIFO of the direct MQTT sender.
// Run: pio test -e native -f net/test_mqtt_queue

#include <unity.h>

#include <array>
#include <cstdint>
#include <string>

#include "mqtt_queue.h"

namespace
{

std::array<std::uint8_t, 64> s_storage{};
mqtt_queue::Queue s_queue;

// The oldest message as "topic|payload|retain", "" while empty.
std::string front_text()
{
  const std::optional<mqtt_queue::Message> m = s_queue.front();
  if (!m)
  {
    return "";
  }
  return std::string(m->topic) + "|" + std::string(m->payload) + "|" + (m->retain ? "r" : "-");
}

} // namespace

// Fresh 64-byte storage, empty queue.
void setUp()
{
  s_storage.fill(0xAA);
  s_queue.bind(s_storage);
}

// Nothing to clean up.
void tearDown()
{
}

// Messages come out in the order they went in, with topic, payload and retain intact; counts follow.
void test_fifo_order()
{
  TEST_ASSERT_TRUE(s_queue.push("/a/DOU/DOU1", "{\"v\":1}", false));
  TEST_ASSERT_TRUE(s_queue.push("/a/status", "online", true));
  TEST_ASSERT_EQUAL(2, s_queue.count());
  const std::size_t both =
      mqtt_queue::record_bytes("/a/DOU/DOU1", "{\"v\":1}") + mqtt_queue::record_bytes("/a/status", "online");
  TEST_ASSERT_EQUAL(both, s_queue.bytes());
  TEST_ASSERT_EQUAL_STRING("/a/DOU/DOU1|{\"v\":1}|-", front_text().c_str());
  s_queue.pop();
  TEST_ASSERT_EQUAL_STRING("/a/status|online|r", front_text().c_str());
  s_queue.pop();
  TEST_ASSERT_EQUAL(0, s_queue.count());
  TEST_ASSERT_EQUAL(0, s_queue.bytes());
  TEST_ASSERT_EQUAL_STRING("", front_text().c_str());
  s_queue.pop();
  TEST_ASSERT_EQUAL(0, s_queue.count());
}

// A message that fills the storage exactly is taken; one byte more is refused and changes nothing.
void test_capacity_bounds()
{
  const std::string payload(64 - mqtt_queue::kHeaderBytes - 1, 'x');
  TEST_ASSERT_FALSE(s_queue.push("t", payload + "y", false));
  TEST_ASSERT_EQUAL(0, s_queue.count());
  TEST_ASSERT_TRUE(s_queue.push("t", payload, false));
  TEST_ASSERT_EQUAL(64, s_queue.bytes());
  TEST_ASSERT_FALSE(s_queue.push("t", "", false));
  TEST_ASSERT_EQUAL(1, s_queue.count());
}

// The space of popped records is reused: the remaining records move to the front when the tail has no room.
void test_reuses_space_after_pop()
{
  const std::string twenty(20, 'a');
  TEST_ASSERT_TRUE(s_queue.push("1", twenty, false)); // 26 bytes
  TEST_ASSERT_TRUE(s_queue.push("2", twenty, false)); // 52 bytes
  TEST_ASSERT_FALSE(s_queue.push("3", twenty, false));
  s_queue.pop();
  TEST_ASSERT_TRUE(s_queue.push("3", twenty, false));
  TEST_ASSERT_EQUAL_STRING(("2|" + twenty + "|-").c_str(), front_text().c_str());
  s_queue.pop();
  TEST_ASSERT_EQUAL_STRING(("3|" + twenty + "|-").c_str(), front_text().c_str());
}

// An empty topic, a part over 65535 bytes and a queue without storage refuse the message.
void test_refused_inputs()
{
  TEST_ASSERT_FALSE(s_queue.push("", "x", false));
  std::string big(mqtt_queue::kMaxPartBytes + 1, 'b');
  std::array<std::uint8_t, 70000> large{};
  mqtt_queue::Queue wide;
  wide.bind(large);
  TEST_ASSERT_FALSE(wide.push("t", big, false));
  TEST_ASSERT_FALSE(wide.push(big, "x", false));
  mqtt_queue::Queue unbound;
  TEST_ASSERT_FALSE(unbound.push("t", "x", false));
  TEST_ASSERT_EQUAL(0, unbound.capacity());
}

// clear() drops everything; bind() of new storage empties the queue.
void test_clear_and_rebind()
{
  TEST_ASSERT_TRUE(s_queue.push("t", "1", false));
  s_queue.clear();
  TEST_ASSERT_EQUAL(0, s_queue.count());
  TEST_ASSERT_TRUE(s_queue.push("t", "2", true));
  std::array<std::uint8_t, 16> other{};
  s_queue.bind(other);
  TEST_ASSERT_EQUAL(0, s_queue.count());
  TEST_ASSERT_EQUAL(16, s_queue.capacity());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_fifo_order);
  RUN_TEST(test_capacity_bounds);
  RUN_TEST(test_reuses_space_after_pop);
  RUN_TEST(test_refused_inputs);
  RUN_TEST(test_clear_and_rebind);
  return UNITY_END();
}
