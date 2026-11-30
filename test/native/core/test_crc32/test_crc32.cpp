// Tests of lib/core/core_crc crc32: the IEEE check value, empty input and continuation over blocks.
// Run: pio test -e native -f native/core/test_crc32
#include <crc32.h>
#include <unity.h>

// No state to reset.
void setUp()
{
}

// Nothing to release.
void tearDown()
{
}

// The catalogue check value of CRC-32/ISO-HDLC.
void test_check_value()
{
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, core_crc::crc32(0, "123456789", 9));
}

// No bytes leave the start value 0 (and any continued value) unchanged.
void test_empty()
{
  TEST_ASSERT_EQUAL_HEX32(0, core_crc::crc32(0, nullptr, 0));
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, core_crc::crc32(0xCBF43926u, nullptr, 0));
}

// Two blocks continued give the CRC of the whole.
void test_continued()
{
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, core_crc::crc32(core_crc::crc32(0, "1234", 4), "56789", 5));
}

// A single zero byte (known value 0xD202EF8D).
void test_zero_byte()
{
  const unsigned char zero = 0;
  TEST_ASSERT_EQUAL_HEX32(0xD202EF8Du, core_crc::crc32(0, &zero, 1));
}

// Runs every case.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_check_value);
  RUN_TEST(test_empty);
  RUN_TEST(test_continued);
  RUN_TEST(test_zero_byte);
  return UNITY_END();
}
