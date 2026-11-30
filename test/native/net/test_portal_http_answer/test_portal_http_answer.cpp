// Tests of lib/net/net_portal_reg portal_http_answer.h: the incremental reader of the startupPortal HTTP answer.
// Run: pio test -e native -f native/net/test_portal_http_answer

#include <unity.h>

#include <cstring>
#include <string>

#include "portal_http_answer.h"

using portal_reg::AnswerState;
using portal_reg::HttpAnswerReader;

namespace
{

constexpr char kOk[] = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 11\r\n\r\n{\"ok\":true}";

// Feeds the whole string in one piece.
AnswerState feed_all(HttpAnswerReader &r, const std::string &s)
{
  return r.feed(s.data(), s.size());
}

// A header of exactly `total` bytes (status line, one padding header, empty line), Content-Length 0.
std::string header_of(std::size_t total)
{
  const std::string head = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nX: ";
  const std::string tail = "\r\n\r\n";
  return head + std::string(total - head.size() - tail.size(), 'a') + tail;
}

} // namespace

// Resets nothing: every test makes its own reader.
void setUp()
{
}

// Nothing to clean up.
void tearDown()
{
}

// 200 with Content-Length in one feed.
void test_ok_one_feed()
{
  char body[32];
  HttpAnswerReader r(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Done, feed_all(r, kOk));
  TEST_ASSERT_EQUAL_UINT16(200, r.status());
  TEST_ASSERT_EQUAL_UINT32(11, r.body_len());
  TEST_ASSERT_EQUAL_STRING("{\"ok\":true}", body);
}

// The same answer byte by byte.
void test_ok_byte_by_byte()
{
  char body[32];
  HttpAnswerReader r(body, sizeof body);
  const std::size_t n = std::strlen(kOk);
  for (std::size_t i = 0; i + 1 < n; ++i)
  {
    TEST_ASSERT_EQUAL(AnswerState::NeedMore, r.feed(kOk + i, 1));
  }
  TEST_ASSERT_EQUAL(AnswerState::Done, r.feed(kOk + n - 1, 1));
  TEST_ASSERT_EQUAL_STRING("{\"ok\":true}", body);
}

// A header of 1024 bytes is accepted, 1025 is bad.
void test_header_limit()
{
  char body[8];
  HttpAnswerReader a(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Done, feed_all(a, header_of(1024)));
  HttpAnswerReader b(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Bad, feed_all(b, header_of(1025)));
}

// Malformed status lines are bad.
void test_bad_status_lines()
{
  const char *lines[] = {"HTTP/1.1 2x\r\n", "FOO 200\r\n", "\r\n", "HTTP/1.1 099 X\r\n", "HTTP/1.1 600 X\r\n",
                         "HTTP/1.1 2000\r\n", "HTTP/2 200\r\n"};
  for (const char *l : lines)
  {
    char body[8];
    HttpAnswerReader r(body, sizeof body);
    TEST_ASSERT_EQUAL_MESSAGE(AnswerState::Bad, feed_all(r, l), l);
  }
}

// A status line without reason is fine.
void test_status_without_reason()
{
  char body[8];
  HttpAnswerReader r(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Done, feed_all(r, "HTTP/1.0 204\r\nContent-Length: 0\r\n\r\n"));
  TEST_ASSERT_EQUAL_UINT16(204, r.status());
}

// A body longer than the buffer is cut to cap - 1 and the rest discarded.
void test_body_truncated()
{
  char body[5];
  HttpAnswerReader r(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Done, feed_all(r, kOk));
  TEST_ASSERT_EQUAL_UINT32(4, r.body_len());
  TEST_ASSERT_EQUAL_STRING("{\"ok", body);
}

// Without Content-Length the body runs until the peer closes.
void test_body_until_finish()
{
  char body[16];
  HttpAnswerReader r(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::NeedMore, feed_all(r, "HTTP/1.1 200 OK\r\n\r\nab"));
  TEST_ASSERT_EQUAL(AnswerState::NeedMore, feed_all(r, "cd"));
  TEST_ASSERT_EQUAL(AnswerState::Done, r.finish());
  TEST_ASSERT_EQUAL_STRING("abcd", body);
}

// A peer close inside the header is a bad answer.
void test_finish_in_header_is_bad()
{
  char body[8];
  HttpAnswerReader r(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::NeedMore, feed_all(r, "HTTP/1.1 200 OK\r\nContent-Le"));
  TEST_ASSERT_EQUAL(AnswerState::Bad, r.finish());
}

// Content-Length 0 is done at the end of the header; bytes after it are ignored.
void test_content_length_zero()
{
  char body[8];
  HttpAnswerReader r(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Done, feed_all(r, "HTTP/1.1 200 OK\r\ncontent-length:0\r\n\r\nxyz"));
  TEST_ASSERT_EQUAL_UINT32(0, r.body_len());
  TEST_ASSERT_EQUAL_STRING("", body);
  TEST_ASSERT_EQUAL(AnswerState::Done, feed_all(r, "more"));
}

// A malformed Content-Length is bad.
void test_bad_content_length()
{
  char body[8];
  HttpAnswerReader r(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Bad, feed_all(r, "HTTP/1.1 200 OK\r\nContent-Length: 1x\r\n\r\n"));
  HttpAnswerReader big(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Bad, feed_all(big, "HTTP/1.1 200 OK\r\nContent-Length: 4294967296\r\n\r\n"));
}

// A chunked answer keeps its status with an empty body.
void test_chunked()
{
  char body[8];
  HttpAnswerReader r(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Done,
                    feed_all(r, "HTTP/1.1 200 OK\r\nTransfer-Encoding: Chunked\r\n\r\n5\r\nhello\r\n0\r\n\r\n"));
  TEST_ASSERT_EQUAL_UINT16(200, r.status());
  TEST_ASSERT_EQUAL_UINT32(0, r.body_len());
}

// Bare LF line ends are accepted.
void test_lf_only()
{
  char body[8];
  HttpAnswerReader r(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Done, feed_all(r, "HTTP/1.1 200 OK\nContent-Length: 2\n\nok"));
  TEST_ASSERT_EQUAL_STRING("ok", body);
}

// A 409 answer with its body.
void test_conflict()
{
  char body[32];
  HttpAnswerReader r(body, sizeof body);
  TEST_ASSERT_EQUAL(AnswerState::Done,
                    feed_all(r, "HTTP/1.1 409 Conflict\r\nContent-Length: 15\r\n\r\n{\"error\":\"x\"}  "));
  TEST_ASSERT_EQUAL_UINT16(409, r.status());
  TEST_ASSERT_EQUAL_UINT32(15, r.body_len());
}

// A long header line (over the kept part) is counted but not parsed.
void test_long_header_line()
{
  char body[8];
  HttpAnswerReader r(body, sizeof body);
  const std::string s = "HTTP/1.1 200 OK\r\nX-Long: " + std::string(300, 'b') + "\r\nContent-Length: 1\r\n\r\nz";
  TEST_ASSERT_EQUAL(AnswerState::Done, feed_all(r, s));
  TEST_ASSERT_EQUAL_STRING("z", body);
}

// A zero-size buffer discards the body.
void test_zero_cap()
{
  HttpAnswerReader r(nullptr, 0);
  TEST_ASSERT_EQUAL(AnswerState::Done, feed_all(r, kOk));
  TEST_ASSERT_EQUAL_UINT32(0, r.body_len());
}

// Runs every test.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_ok_one_feed);
  RUN_TEST(test_ok_byte_by_byte);
  RUN_TEST(test_header_limit);
  RUN_TEST(test_bad_status_lines);
  RUN_TEST(test_status_without_reason);
  RUN_TEST(test_body_truncated);
  RUN_TEST(test_body_until_finish);
  RUN_TEST(test_finish_in_header_is_bad);
  RUN_TEST(test_content_length_zero);
  RUN_TEST(test_bad_content_length);
  RUN_TEST(test_chunked);
  RUN_TEST(test_lf_only);
  RUN_TEST(test_conflict);
  RUN_TEST(test_long_header_line);
  RUN_TEST(test_zero_cap);
  return UNITY_END();
}
