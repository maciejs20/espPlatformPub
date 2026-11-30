// Native tests of lib/web/web_body: body size check and buffer size, whole-body receive deadline, end of a stalled
// body before the request watchdog, parse error mapping (Z-861).  Run: pio test -e native -f native/web/test_web_body
#include <unity.h>

#include <ArduinoJson.h>

#include <cstdint>

#include "web_body.h"

using web_body::Check;
using web_body::Parse;

// Unity hooks; the tests share no state.
void setUp() {}
void tearDown() {}

// A2-04: an empty body is refused before allocation; a body below the limit passes, at and above it is too big.
void test_check_boundaries()
{
  TEST_ASSERT_EQUAL(static_cast<int>(Check::Empty), static_cast<int>(web_body::check(0, 6144)));
  TEST_ASSERT_EQUAL(static_cast<int>(Check::Ok), static_cast<int>(web_body::check(1, 6144)));
  TEST_ASSERT_EQUAL(static_cast<int>(Check::Ok), static_cast<int>(web_body::check(6143, 6144)));
  TEST_ASSERT_EQUAL(static_cast<int>(Check::TooBig), static_cast<int>(web_body::check(6144, 6144)));
  TEST_ASSERT_EQUAL(static_cast<int>(Check::TooBig), static_cast<int>(web_body::check(6145, 6144)));
}

// A2-04: the buffer is the declared body plus its terminator, not the limit.
void test_alloc_bytes_follow_body()
{
  TEST_ASSERT_EQUAL_size_t(3, web_body::alloc_bytes(2));
  TEST_ASSERT_EQUAL_size_t(6144, web_body::alloc_bytes(6143));
}

// A2-05: base plus transfer time at the minimum rate, rounded up; rate 0 counts as 1 B/s; saturated at UINT32_MAX.
void test_deadline_ms()
{
  TEST_ASSERT_EQUAL_UINT32(10000, web_body::deadline_ms(0, 10000, 1024));
  TEST_ASSERT_EQUAL_UINT32(10001, web_body::deadline_ms(1, 10000, 1024));
  TEST_ASSERT_EQUAL_UINT32(11000, web_body::deadline_ms(1024, 10000, 1024));
  TEST_ASSERT_EQUAL_UINT32(11001, web_body::deadline_ms(1025, 10000, 1024));
  TEST_ASSERT_EQUAL_UINT32(12000, web_body::deadline_ms(2, 10000, 0));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, web_body::deadline_ms(5000000, 0, 1));
}

// A2-05: the deadline passes at exactly `deadline` ms after the start, also across the millis() wrap.
void test_deadline_passed()
{
  TEST_ASSERT_FALSE(web_body::deadline_passed(1000, 10999, 10000));
  TEST_ASSERT_TRUE(web_body::deadline_passed(1000, 11000, 10000));
  TEST_ASSERT_TRUE(web_body::deadline_passed(1000, 11001, 10000));
  TEST_ASSERT_FALSE(web_body::deadline_passed(0xFFFFFF00U, 100, 10000));
  TEST_ASSERT_TRUE(web_body::deadline_passed(0xFFFFFF00U, 10000, 10000));
}

// A2-11: NoMemory is a memory shortage; Ok passes; every other error (syntax, cut short, too deep, empty) is bad JSON.
void test_parse_result()
{
  TEST_ASSERT_EQUAL(static_cast<int>(Parse::Ok), static_cast<int>(web_body::parse_result(DeserializationError::Ok)));
  TEST_ASSERT_EQUAL(static_cast<int>(Parse::NoMemory),
                    static_cast<int>(web_body::parse_result(DeserializationError::NoMemory)));
  TEST_ASSERT_EQUAL(static_cast<int>(Parse::BadJson),
                    static_cast<int>(web_body::parse_result(DeserializationError::InvalidInput)));
  TEST_ASSERT_EQUAL(static_cast<int>(Parse::BadJson),
                    static_cast<int>(web_body::parse_result(DeserializationError::IncompleteInput)));
  TEST_ASSERT_EQUAL(static_cast<int>(Parse::BadJson),
                    static_cast<int>(web_body::parse_result(DeserializationError::TooDeep)));
  TEST_ASSERT_EQUAL(static_cast<int>(Parse::BadJson),
                    static_cast<int>(web_body::parse_result(DeserializationError::EmptyInput)));
}

// A2-11: a real parse into a document without room for the members reports NoMemory, not bad JSON.
void test_parse_result_real_no_memory()
{
  struct NoAlloc : ArduinoJson::Allocator
  {
    void *allocate(size_t) override { return nullptr; }
    void deallocate(void *) override {}
    void *reallocate(void *, size_t) override { return nullptr; }
  } alloc;
  JsonDocument doc(&alloc);
  const DeserializationError err = deserializeJson(doc, "{\"a\":\"long string value\"}");
  TEST_ASSERT_EQUAL(static_cast<int>(Parse::NoMemory), static_cast<int>(web_body::parse_result(err)));
}

// A wait that would end below the watchdog limit may start; at and above the limit it must not.
void test_wait_must_not_start_boundaries()
{
  TEST_ASSERT_FALSE(web_body::wait_must_not_start(4999, 5000, 10000));
  TEST_ASSERT_TRUE(web_body::wait_must_not_start(5000, 5000, 10000));
  TEST_ASSERT_TRUE(web_body::wait_must_not_start(5001, 5000, 10000));
}

// Right after a feed a receive timeout at or above the watchdog limit still must not start; a shorter one may.
void test_wait_must_not_start_from_feed()
{
  TEST_ASSERT_FALSE(web_body::wait_must_not_start(0, 9999, 10000));
  TEST_ASSERT_TRUE(web_body::wait_must_not_start(0, 10000, 10000));
  TEST_ASSERT_TRUE(web_body::wait_must_not_start(0, 10001, 10000));
}

// The sum does not wrap at the top of the 32-bit range.
void test_wait_must_not_start_no_wrap()
{
  TEST_ASSERT_TRUE(web_body::wait_must_not_start(UINT32_MAX, UINT32_MAX, 10000));
  TEST_ASSERT_FALSE(web_body::wait_must_not_start(UINT32_MAX - 1, 0, UINT32_MAX));
  TEST_ASSERT_TRUE(web_body::wait_must_not_start(UINT32_MAX, 0, UINT32_MAX));
}

// No timeout yet: the clock alone counts, also across the millis() wrap.
void test_since_feed_clock_only()
{
  TEST_ASSERT_EQUAL_UINT32(0, web_body::since_feed_ms(1000, 1000, 0, 5000));
  TEST_ASSERT_EQUAL_UINT32(1234, web_body::since_feed_ms(1000, 2234, 0, 5000));
  TEST_ASSERT_EQUAL_UINT32(200, web_body::since_feed_ms(UINT32_MAX - 99, 100, 0, 5000));
}

// The longer of the clock and the nominal waits: below, at and above the nominal time.
void test_since_feed_longer_of_two()
{
  TEST_ASSERT_EQUAL_UINT32(5000, web_body::since_feed_ms(0, 4999, 1, 5000));
  TEST_ASSERT_EQUAL_UINT32(5000, web_body::since_feed_ms(0, 5000, 1, 5000));
  TEST_ASSERT_EQUAL_UINT32(5001, web_body::since_feed_ms(0, 5001, 1, 5000));
}

// A wait returning a tick early with the panel values still ends the stall after the first timeout.
void test_since_feed_early_timeout_ends_stall()
{
  const std::uint32_t since = web_body::since_feed_ms(1000, 5999, 1, 5000);
  TEST_ASSERT_TRUE(web_body::wait_must_not_start(since, 5000, 10000));
}

// The nominal time saturates at UINT32_MAX: at the limit exact, above it saturated.
void test_since_feed_saturates()
{
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, web_body::since_feed_ms(0, 0, UINT32_MAX, 1));
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, web_body::since_feed_ms(0, 0, 0x10000U, 0x10000U));
}

// Runs the tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_check_boundaries);
  RUN_TEST(test_alloc_bytes_follow_body);
  RUN_TEST(test_deadline_ms);
  RUN_TEST(test_deadline_passed);
  RUN_TEST(test_wait_must_not_start_boundaries);
  RUN_TEST(test_wait_must_not_start_from_feed);
  RUN_TEST(test_wait_must_not_start_no_wrap);
  RUN_TEST(test_since_feed_clock_only);
  RUN_TEST(test_since_feed_longer_of_two);
  RUN_TEST(test_since_feed_early_timeout_ends_stall);
  RUN_TEST(test_since_feed_saturates);
  RUN_TEST(test_parse_result);
  RUN_TEST(test_parse_result_real_no_memory);
  return UNITY_END();
}
