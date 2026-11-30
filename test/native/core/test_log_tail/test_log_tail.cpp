// Native tests of lib/core/core_log_tail (log tail region across a software restart, Z-881).
// Run: pio test -e native -f native/core/test_log_tail

#include <unity.h>

#include <cstring>
#include <string>

#include "log_tail.h"

namespace
{
// Small text area so wrapping happens after a few lines.
constexpr std::size_t kCap = 32;

log_tail::Header s_h;
char s_text[kCap];

// Appends a C string.
void add(const char *line)
{
  log_tail::append(s_h, s_text, kCap, line, std::strlen(line));
}

// Every line of the tail joined with '|', oldest first.
std::string lines()
{
  std::string out;
  std::size_t pos = 0;
  char buf[64];
  while (log_tail::next_line(s_h, s_text, kCap, pos, buf, sizeof buf))
  {
    if (!out.empty())
    {
      out += '|';
    }
    out += buf;
  }
  return out;
}
} // namespace

// Region and text area emptied before every test.
void setUp()
{
  log_tail::clear(s_h);
  std::memset(s_text, 0, sizeof s_text);
}

// Nothing to clean.
void tearDown() {}

// CRC-32 check value of "123456789" (IEEE 802.3) and of no bytes.
void test_crc32_check_value()
{
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, log_tail::crc32(0, "123456789", 9));
  TEST_ASSERT_EQUAL_HEX32(0x00000000u, log_tail::crc32(0, "", 0));
}

// A cleared region is not valid and has no lines; sealed while empty it is valid with no lines.
void test_empty_region()
{
  TEST_ASSERT_FALSE(log_tail::valid(s_h, s_text, kCap));
  TEST_ASSERT_EQUAL_STRING("", lines().c_str());
  log_tail::seal(s_h, s_text, kCap, 3);
  TEST_ASSERT_TRUE(log_tail::valid(s_h, s_text, kCap));
  TEST_ASSERT_EQUAL_UINT16(0, s_h.lines);
  TEST_ASSERT_EQUAL_UINT8(3, s_h.reason);
  TEST_ASSERT_EQUAL_STRING("", lines().c_str());
}

// Lines come back in order and exactly; the reason is kept.
void test_round_trip()
{
  add("W 100 a: one");
  add("I 200 b: two");
  log_tail::seal(s_h, s_text, kCap, 7);
  TEST_ASSERT_TRUE(log_tail::valid(s_h, s_text, kCap));
  TEST_ASSERT_EQUAL_UINT16(2, s_h.lines);
  TEST_ASSERT_EQUAL_UINT16(26, s_h.used);
  TEST_ASSERT_EQUAL_STRING("W 100 a: one|I 200 b: two", lines().c_str());
}

// Filling past the area drops the oldest whole lines; the text wraps and the newest lines stay exact.
void test_wrap_drops_oldest()
{
  add("line-1 aaaa"); // 12 bytes with '\n'
  add("line-2 bbbb"); // 24
  add("line-3 cccc"); // 36 > 32: line-1 dropped
  TEST_ASSERT_EQUAL_UINT16(2, s_h.lines);
  // line-3 was written across the end of the area (offsets 24..31 and 0..3).
  TEST_ASSERT_TRUE(s_h.start + s_h.used > kCap);
  TEST_ASSERT_EQUAL_STRING("line-2 bbbb|line-3 cccc", lines().c_str());
  add("line-4 dddd");
  add("line-5 eeee");
  TEST_ASSERT_EQUAL_UINT16(2, s_h.lines);
  TEST_ASSERT_EQUAL_UINT16(24, s_h.used);
  TEST_ASSERT_EQUAL_STRING("line-4 dddd|line-5 eeee", lines().c_str());
  log_tail::seal(s_h, s_text, kCap, 1);
  TEST_ASSERT_TRUE(log_tail::valid(s_h, s_text, kCap));
}

// A line that exactly fills the area (cap - 1 bytes + '\n') replaces everything; one byte more is cut to that size.
void test_oversize_line_cut()
{
  add("short");
  const std::string fit(kCap - 1, 'x');
  add(fit.c_str());
  TEST_ASSERT_EQUAL_UINT16(1, s_h.lines);
  TEST_ASSERT_EQUAL_UINT16(kCap, s_h.used);
  TEST_ASSERT_EQUAL_STRING(fit.c_str(), lines().c_str());
  const std::string over(kCap, 'y');
  add(over.c_str());
  TEST_ASSERT_EQUAL_UINT16(1, s_h.lines);
  TEST_ASSERT_EQUAL_STRING(std::string(kCap - 1, 'y').c_str(), lines().c_str());
}

// A changed text byte or header field after sealing makes the region invalid.
void test_damaged_crc_rejected()
{
  add("W 1 x: abc");
  log_tail::seal(s_h, s_text, kCap, 2);
  TEST_ASSERT_TRUE(log_tail::valid(s_h, s_text, kCap));
  s_text[2] ^= 0x01;
  TEST_ASSERT_FALSE(log_tail::valid(s_h, s_text, kCap));
  s_text[2] ^= 0x01;
  TEST_ASSERT_TRUE(log_tail::valid(s_h, s_text, kCap));
  s_h.reason = 9;
  TEST_ASSERT_FALSE(log_tail::valid(s_h, s_text, kCap));
  s_h.reason = 2;
  s_h.magic = 0;
  TEST_ASSERT_FALSE(log_tail::valid(s_h, s_text, kCap));
}

// Random contents (as after a power-on) with the magic but offsets out of range are rejected without reading past
// the area, and an append on such a header starts from empty.
void test_garbage_header()
{
  s_h.magic = log_tail::kMagic;
  s_h.start = 500;
  s_h.used = 900;
  s_h.lines = 77;
  TEST_ASSERT_FALSE(log_tail::valid(s_h, s_text, kCap));
  add("fresh");
  TEST_ASSERT_EQUAL_UINT16(1, s_h.lines);
  TEST_ASSERT_EQUAL_STRING("fresh", lines().c_str());
}

// A '\n' inside a line becomes a space; an empty line is kept as an empty line.
void test_inner_newline_and_empty_line()
{
  add("a\nb");
  add("");
  TEST_ASSERT_EQUAL_UINT16(2, s_h.lines);
  TEST_ASSERT_EQUAL_STRING("a b|", lines().c_str());
}

// Bad arguments change nothing: an area below 2 or above 65535 bytes, a null line with a length; a null line of
// length 0 is an empty line; valid() and next_line() refuse an area of 0 bytes.
void test_bad_arguments()
{
  log_tail::append(s_h, s_text, 1, "x", 1);
  log_tail::append(s_h, s_text, 70000, "x", 1);
  log_tail::append(s_h, s_text, kCap, nullptr, 3);
  TEST_ASSERT_EQUAL_UINT16(0, s_h.lines);
  TEST_ASSERT_EQUAL_UINT16(0, s_h.used);
  log_tail::append(s_h, s_text, kCap, nullptr, 0);
  TEST_ASSERT_EQUAL_UINT16(1, s_h.lines);
  log_tail::seal(s_h, s_text, kCap, 0);
  TEST_ASSERT_FALSE(log_tail::valid(s_h, s_text, 0));
  std::size_t pos = 0;
  char out[8];
  TEST_ASSERT_FALSE(log_tail::next_line(s_h, s_text, 0, pos, out, sizeof out));
}

// Replay only for a sealed region and a reset that is not a power-on; an unsealed region never.
void test_should_replay()
{
  add("W 5 x: y");
  TEST_ASSERT_FALSE(log_tail::should_replay(s_h, s_text, kCap, false));
  log_tail::seal(s_h, s_text, kCap, 1);
  TEST_ASSERT_TRUE(log_tail::should_replay(s_h, s_text, kCap, false));
  TEST_ASSERT_FALSE(log_tail::should_replay(s_h, s_text, kCap, true));
  log_tail::clear(s_h);
  TEST_ASSERT_FALSE(log_tail::should_replay(s_h, s_text, kCap, false));
}

// next_line cuts a line to the output buffer and still advances past the whole line; out_cap 0 reads nothing.
void test_next_line_cut_to_buffer()
{
  add("abcdef");
  add("gh");
  std::size_t pos = 0;
  char out[4];
  TEST_ASSERT_TRUE(log_tail::next_line(s_h, s_text, kCap, pos, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("abc", out);
  TEST_ASSERT_EQUAL_size_t(7, pos);
  TEST_ASSERT_TRUE(log_tail::next_line(s_h, s_text, kCap, pos, out, sizeof out));
  TEST_ASSERT_EQUAL_STRING("gh", out);
  TEST_ASSERT_FALSE(log_tail::next_line(s_h, s_text, kCap, pos, out, sizeof out));
  pos = 0;
  TEST_ASSERT_FALSE(log_tail::next_line(s_h, s_text, kCap, pos, out, 0));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_crc32_check_value);
  RUN_TEST(test_empty_region);
  RUN_TEST(test_round_trip);
  RUN_TEST(test_wrap_drops_oldest);
  RUN_TEST(test_oversize_line_cut);
  RUN_TEST(test_damaged_crc_rejected);
  RUN_TEST(test_garbage_header);
  RUN_TEST(test_inner_newline_and_empty_line);
  RUN_TEST(test_bad_arguments);
  RUN_TEST(test_should_replay);
  RUN_TEST(test_next_line_cut_to_buffer);
  return UNITY_END();
}
