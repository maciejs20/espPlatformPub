// Tests of the HTTP status lines (lib/web/web_http_status) – pio test -e native -f native/web/test_web_http_status
#include <unity.h>

#include "web_http_status.h"

// Nothing to reset: the function is pure.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// Every listed code has its exact line.
void test_every_listed_code_has_its_line()
{
  const struct
  {
    int code;
    const char *text;
  } kLines[] = {{200, "200 OK"},
                {202, "202 Accepted"},
                {204, "204 No Content"},
                {302, "302 Found"},
                {304, "304 Not Modified"},
                {400, "400 Bad Request"},
                {401, "401 Unauthorized"},
                {403, "403 Forbidden"},
                {404, "404 Not Found"},
                {405, "405 Method Not Allowed"},
                {408, "408 Request Timeout"},
                {409, "409 Conflict"},
                {411, "411 Length Required"},
                {413, "413 Payload Too Large"},
                {414, "414 URI Too Long"},
                {429, "429 Too Many Requests"},
                {431, "431 Request Header Fields Too Large"},
                {500, "500 Internal Server Error"},
                {503, "503 Service Unavailable"}};
  for (const auto &l : kLines)
  {
    TEST_ASSERT_EQUAL_STRING(l.text, http_status::line(l.code));
  }
}

// 202, the answer of a started Wi-Fi setup trial, has its own line (it was sent as 500 before 0.32.0).
void test_202_accepted()
{
  TEST_ASSERT_EQUAL_STRING("202 Accepted", http_status::line(202));
}

// A code outside the table has no line.
void test_unknown_code_is_null()
{
  TEST_ASSERT_NULL(http_status::line(201));
  TEST_ASSERT_NULL(http_status::line(0));
  TEST_ASSERT_NULL(http_status::line(999));
}

// Runs the status line tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_every_listed_code_has_its_line);
  RUN_TEST(test_202_accepted);
  RUN_TEST(test_unknown_code_is_null);
  return UNITY_END();
}
