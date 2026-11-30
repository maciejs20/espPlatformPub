// Native tests of lib/web/stream_scan: the pattern search over a chunked stream (stream_scanner.h) and the firmware
// image marker (firmware_marker.h: build, tail parse, chunked reader, OTA verdict, refusal text).  pio test -e native
#include <unity.h>

#include <cstring>
#include <string>
#include <vector>

#include "firmware_marker.h"
#include "stream_scanner.h"

namespace
{

const char *kMarker = "#FW:TOUCH-PANEL#";
using Scanner = streamscan::StreamScanner<64>;

// Feeds `stream` to a scanner in chunks of the lengths in `sizes` (repeated) and returns whether it found the marker.
bool scan(const std::string &stream, const std::vector<size_t> &sizes)
{
  Scanner s(kMarker, std::strlen(kMarker));
  size_t pos = 0;
  size_t i = 0;
  while (pos < stream.size())
  {
    size_t n = sizes[i++ % sizes.size()];
    if (n > stream.size() - pos)
    {
      n = stream.size() - pos;
    }
    s.feed(stream.data() + pos, n);
    pos += n;
  }
  return s.found();
}

// Returns a stream of `total` bytes 'x' with the marker at `offset`.
std::string with_marker_at(size_t offset, size_t total)
{
  std::string s(total, 'x');
  s.replace(offset, std::strlen(kMarker), kMarker);
  return s;
}

} // namespace

// Unity hooks: no shared state.
void setUp() {}
void tearDown() {}

// find(): first position, absent needle, short haystack, empty needle.
void test_find_basic()
{
  const uint8_t hay[] = {'a', 'b', 'c', 'a', 'b', 'd'};
  const uint8_t n1[] = {'a', 'b', 'd'};
  const uint8_t n2[] = {'z'};
  TEST_ASSERT_EQUAL_INT32(3, streamscan::find(hay, sizeof(hay), n1, sizeof(n1)));
  TEST_ASSERT_EQUAL_INT32(-1, streamscan::find(hay, sizeof(hay), n2, sizeof(n2)));
  TEST_ASSERT_EQUAL_INT32(-1, streamscan::find(hay, 2, n1, sizeof(n1)));
  TEST_ASSERT_EQUAL_INT32(-1, streamscan::find(hay, sizeof(hay), n1, 0));
}

// A marker inside one chunk is found.
void test_marker_inside_single_chunk()
{
  TEST_ASSERT_TRUE(scan(with_marker_at(100, 4096), {4096}));
}

// No marker: not found with large or one-byte chunks.
void test_marker_absent()
{
  TEST_ASSERT_FALSE(scan(std::string(10000, 'x'), {4096}));
  TEST_ASSERT_FALSE(scan(std::string(10000, 'x'), {1}));
}

// A marker cut at every position of a chunk boundary is found.
void test_marker_split_across_every_boundary()
{
  const size_t len = std::strlen(kMarker);
  // The marker cut at every possible place of the 4096 B chunk boundary.
  for (size_t cut = 1; cut < len; ++cut)
  {
    const std::string s = with_marker_at(4096 - cut, 8192);
    TEST_ASSERT_TRUE_MESSAGE(scan(s, {4096}), "rozcięcie na granicy");
  }
}

// Chunks shorter than the marker, also of mixed lengths.
void test_marker_with_tiny_chunks()
{
  const std::string s = with_marker_at(37, 200);
  for (size_t chunk = 1; chunk <= 7; ++chunk)
  {
    TEST_ASSERT_TRUE_MESSAGE(scan(s, {chunk}), "małe fragmenty");
  }
  TEST_ASSERT_TRUE(scan(s, {3, 1, 5, 2}));
}

// A marker at the very start and the very end of the stream.
void test_marker_at_stream_edges()
{
  const size_t len = std::strlen(kMarker);
  TEST_ASSERT_TRUE(scan(with_marker_at(0, 500), {64}));
  TEST_ASSERT_TRUE(scan(with_marker_at(500 - len, 500), {64}));
}

// Only the start of the marker is not a match.
void test_partial_marker_is_not_a_match()
{
  std::string s(300, 'x');
  s.replace(100, 10, std::string(kMarker, 10)); // only the start of the marker
  TEST_ASSERT_FALSE(scan(s, {7}));
}

// A pattern longer than the scanner capacity is never found.
void test_pattern_longer_than_capacity_never_matches()
{
  streamscan::StreamScanner<4> s(kMarker, std::strlen(kMarker));
  s.feed(kMarker, std::strlen(kMarker));
  TEST_ASSERT_FALSE(s.found());
}

// Feeds `stream` to a marker reader in chunks of `chunk` bytes and returns it.
fwmarker::Reader read_marker(const std::string &stream, size_t chunk)
{
  fwmarker::Reader r;
  for (size_t pos = 0; pos < stream.size(); pos += chunk)
  {
    const size_t n = chunk < stream.size() - pos ? chunk : stream.size() - pos;
    r.feed(stream.data() + pos, n);
  }
  return r;
}

// build(): the exact marker text of the spec strings, sized by marker_size().
void test_marker_build()
{
  constexpr size_t n = fwmarker::marker_size("waveshare-s3-lcd43", "n16r8", "esp32s3");
  constexpr auto m = fwmarker::build<n>("waveshare-s3-lcd43", "n16r8", "esp32s3");
  TEST_ASSERT_EQUAL_STRING("#FW:TOUCH-PANEL:board=waveshare-s3-lcd43;variant=n16r8;chip=esp32s3#", m.data());
  TEST_ASSERT_EQUAL_size_t(n - 1, std::strlen(m.data()));
}

// Defined below test_marker_with_tail.
void check_marker_with_tail(const std::string &s);

// A marker with the new tail, split over chunk boundaries, gives board, variant and chip; the verdict for the same
// board is Match, also after a false start.
void test_marker_with_tail()
{
  for (const char *prefix : {"#FW:TOUCH-PANEL:", "#FW:T#FW:TOUCH-PANEL:"})
  {
    const std::string s = std::string(300, '\0') + prefix + "board=esp32s3-devkit;variant=n16r8;chip=esp32s3#" +
                          std::string(50, 'x');
    check_marker_with_tail(s);
  }
}

// Reads `s` in several chunk sizes and expects the esp32s3-devkit n16r8 identity (test_marker_with_tail).
void check_marker_with_tail(const std::string &s)
{
  for (size_t chunk : {1u, 7u, 64u, 4096u})
  {
    const fwmarker::Reader r = read_marker(s, chunk);
    TEST_ASSERT_TRUE(r.found());
    TEST_ASSERT_EQUAL_STRING("esp32s3-devkit", r.identity().board);
    TEST_ASSERT_EQUAL_STRING("n16r8", r.identity().variant);
    TEST_ASSERT_EQUAL_STRING("esp32s3", r.identity().chip);
    TEST_ASSERT_EQUAL(static_cast<int>(fwmarker::Verdict::Match),
                      static_cast<int>(fwmarker::judge(r, "esp32s3-devkit", "n16r8")));
  }
}

// The vendor-named prefix of images up to 0.3.5 is not read any more (0.9.24).
void test_marker_old_prefix_refused()
{
  const char old[] = {'#', 'F', 'W', ':', 'G', 'R', 'E', 'N', 'T', 'O', 'N', '-', 'P', 'A', 'N', 'E', 'L', ':', '\0'};
  const fwmarker::Reader r = read_marker(std::string(old) + "board=esp32s3-devkit;variant=n16r8;chip=esp32s3#", 3);
  TEST_ASSERT_FALSE(r.found());
}

// The legacy tail of images up to 0.2.34 stands for the Waveshare n16r8 board.
void test_marker_legacy_tail()
{
  const fwmarker::Reader r = read_marker(std::string("abc#FW:TOUCH-PANEL:WS-ESP32S3-LCD43#def"), 5);
  TEST_ASSERT_TRUE(r.found());
  TEST_ASSERT_EQUAL_STRING("waveshare-s3-lcd43", r.identity().board);
  TEST_ASSERT_EQUAL_STRING("n16r8", r.identity().variant);
  TEST_ASSERT_EQUAL_STRING("esp32s3", r.identity().chip);
  TEST_ASSERT_EQUAL(static_cast<int>(fwmarker::Verdict::Match),
                    static_cast<int>(fwmarker::judge(r, "waveshare-s3-lcd43", "n16r8")));
}

// An image for another board or another variant is OtherBoard; the refusal text is the exact Polish text.
void test_marker_other_board()
{
  const fwmarker::Reader r =
      read_marker(std::string("#FW:TOUCH-PANEL:board=esp32s3-devkit;variant=n16r8;chip=esp32s3#"), 3);
  TEST_ASSERT_EQUAL(static_cast<int>(fwmarker::Verdict::OtherBoard),
                    static_cast<int>(fwmarker::judge(r, "waveshare-s3-lcd43", "n16r8")));
  TEST_ASSERT_EQUAL(static_cast<int>(fwmarker::Verdict::OtherBoard),
                    static_cast<int>(fwmarker::judge(r, "esp32s3-devkit", "n4")));
  char text[128];
  TEST_ASSERT_TRUE(fwmarker::format_other_board(r.identity(), "waveshare-s3-lcd43", "n16r8", text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("Obraz dla innej płytki (esp32s3-devkit n16r8) – ta płytka: waveshare-s3-lcd43 n16r8",
                           text);
  char small[16];
  TEST_ASSERT_FALSE(fwmarker::format_other_board(r.identity(), "waveshare-s3-lcd43", "n16r8", small, sizeof small));
}

// No marker, the bare prefix followed by a NUL (the prefix literal of the reader in an image), a tail without
// board or variant, an unknown key and a tail longer than kTailMax are all Missing.
void test_marker_missing_or_malformed()
{
  const char *cases[] = { "no marker here", "#FW:TOUCH-PANEL:", "#FW:TOUCH-PANEL:board=x;chip=esp32s3#",
                          "#FW:TOUCH-PANEL:board=x;variant=y;foo=z#", "#FW:TOUCH-PANEL:board=x;board=y;variant=z#",
                          "#FW:TOUCH-PANEL:WS-ESP32S3-LCD4#" };
  for (const char *c : cases)
  {
    const fwmarker::Reader r = read_marker(std::string(c, std::strlen(c) + 1), 4);
    TEST_ASSERT_EQUAL_MESSAGE(static_cast<int>(fwmarker::Verdict::Missing),
                              static_cast<int>(fwmarker::judge(r, "x", "y")), c);
  }
  const std::string long_tail = "#FW:TOUCH-PANEL:board=" + std::string(fwmarker::kTailMax, 'a') + ";variant=y#";
  TEST_ASSERT_FALSE(read_marker(long_tail, 16).found());
}

// A malformed marker before a valid one: the reader skips it and finds the valid one (also when the bad tail's
// closing '#' starts the next marker).
void test_marker_after_malformed()
{
  const std::string s = std::string("#FW:TOUCH-PANEL:\0junk", 23) +
                        "#FW:TOUCH-PANEL:bad#FW:TOUCH-PANEL:board=b;variant=v;chip=esp32#";
  const fwmarker::Reader r = read_marker(s, 2);
  TEST_ASSERT_TRUE(r.found());
  TEST_ASSERT_EQUAL_STRING("b", r.identity().board);
  TEST_ASSERT_EQUAL_STRING("v", r.identity().variant);
}

// A small scanner (capacity 4) with a pattern that fits: found across a chunk boundary; an empty chunk and chunks
// after the find change nothing; an empty pattern is never found.
void test_small_scanner_and_empty_input()
{
  streamscan::StreamScanner<4> s("abc", 3);
  s.feed("xxa", 3);
  s.feed("", 0);
  TEST_ASSERT_FALSE(s.found());
  s.feed("b", 1);
  s.feed("cyy", 3);
  TEST_ASSERT_TRUE(s.found());
  s.feed("zzz", 3);
  TEST_ASSERT_TRUE(s.found());
  streamscan::StreamScanner<4> empty("abc", 0);
  empty.feed("abc", 3);
  TEST_ASSERT_FALSE(empty.found());
}

// Tail characters of every allowed kind (upper case, digits, '-', '_', '.') make a valid marker; the keys in another
// order are accepted.
void test_marker_tail_character_kinds()
{
  const fwmarker::Reader r =
      read_marker(std::string("..#FW:TOUCH-PANEL:variant=N16R8;chip=esp32-s3;board=Kc_868.A8#"), 5);
  TEST_ASSERT_TRUE(r.found());
  TEST_ASSERT_EQUAL_STRING("Kc_868.A8", r.identity().board);
  TEST_ASSERT_EQUAL_STRING("N16R8", r.identity().variant);
  TEST_ASSERT_EQUAL_STRING("esp32-s3", r.identity().chip);
}

// parse_tail() refusals leave the identity empty: an empty value, a value that does not fit its field, a pair without
// '=', an empty pair, a key of the right length but another name, and a text as long as the legacy tail but not it.
void test_parse_tail_refusals()
{
  const std::string too_long = "board=" + std::string(fwmarker::kBoardMax, 'b') + ";variant=v";
  const std::string cases[] = { "board=;variant=v", too_long, "board;variant=v", "board=b;;variant=v",
                                "boarx=b;variant=v", "WS-ESP32S3-LCD44" };
  for (const std::string &c : cases)
  {
    fwmarker::Identity id;
    TEST_ASSERT_FALSE_MESSAGE(fwmarker::parse_tail(c.data(), c.size(), id), c.c_str());
    TEST_ASSERT_EQUAL_STRING("", id.board);
    TEST_ASSERT_EQUAL_STRING("", id.variant);
  }
  fwmarker::Identity ok;
  const char legacy[] = "WS-ESP32S3-LCD43";
  TEST_ASSERT_TRUE(fwmarker::parse_tail(legacy, sizeof legacy - 1, ok));
  TEST_ASSERT_EQUAL_STRING("waveshare-s3-lcd43", ok.board);
}

// The refusal text without an output buffer or with a zero-size one: false.
void test_format_other_board_no_buffer()
{
  const fwmarker::Identity id;
  char c = 'x';
  TEST_ASSERT_FALSE(fwmarker::format_other_board(id, "b", "v", nullptr, 16));
  TEST_ASSERT_FALSE(fwmarker::format_other_board(id, "b", "v", &c, 0));
  TEST_ASSERT_EQUAL_CHAR('x', c);
}

// Runs every test of the suite.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_find_basic);
  RUN_TEST(test_marker_inside_single_chunk);
  RUN_TEST(test_marker_absent);
  RUN_TEST(test_marker_split_across_every_boundary);
  RUN_TEST(test_marker_with_tiny_chunks);
  RUN_TEST(test_marker_at_stream_edges);
  RUN_TEST(test_partial_marker_is_not_a_match);
  RUN_TEST(test_pattern_longer_than_capacity_never_matches);
  RUN_TEST(test_marker_build);
  RUN_TEST(test_marker_with_tail);
  RUN_TEST(test_marker_old_prefix_refused);
  RUN_TEST(test_marker_legacy_tail);
  RUN_TEST(test_marker_other_board);
  RUN_TEST(test_marker_missing_or_malformed);
  RUN_TEST(test_marker_after_malformed);
  RUN_TEST(test_small_scanner_and_empty_input);
  RUN_TEST(test_marker_tail_character_kinds);
  RUN_TEST(test_parse_tail_refusals);
  RUN_TEST(test_format_other_board_no_buffer);
  return UNITY_END();
}
