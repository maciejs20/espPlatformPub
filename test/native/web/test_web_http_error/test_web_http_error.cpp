// Tests of the server error replies (lib/web/web_http_error) – pio test -e native -f native/web/test_web_http_error
#include <unity.h>

#include "web_http_error.h"

// Nothing to reset: every test builds its own guard.
void setUp() {}
// Nothing to clean up.
void tearDown() {}

// Every known httpd error status has its exact Polish text.
void test_text_for_known_codes()
{
  TEST_ASSERT_EQUAL_STRING("błędne żądanie (HTTP 400)", http_error::text(400));
  TEST_ASSERT_EQUAL_STRING("nie ma takiego adresu (HTTP 404)", http_error::text(404));
  TEST_ASSERT_EQUAL_STRING("ta metoda nie jest obsługiwana (HTTP 405)", http_error::text(405));
  TEST_ASSERT_EQUAL_STRING("urządzenie nie dostało całego żądania na czas (HTTP 408)", http_error::text(408));
  TEST_ASSERT_EQUAL_STRING("adres żądania za długi (HTTP 414)", http_error::text(414));
  TEST_ASSERT_EQUAL_STRING("nagłówki żądania za duże (HTTP 431)", http_error::text(431));
  TEST_ASSERT_EQUAL_STRING("błąd wewnętrzny urządzenia (HTTP 500), spróbuj ponownie", http_error::text(500));
}

// Any other status has no text.
void test_text_for_unknown_code_is_null()
{
  TEST_ASSERT_NULL(http_error::text(401));
  TEST_ASSERT_NULL(http_error::text(501));
  TEST_ASSERT_NULL(http_error::text(0));
}

// The first call per code is true, every further one false.
void test_once_per_code()
{
  http_error::OncePerCode once;
  TEST_ASSERT_TRUE(once.first(404));
  TEST_ASSERT_FALSE(once.first(404));
  TEST_ASSERT_TRUE(once.first(408));
  TEST_ASSERT_FALSE(once.first(408));
}

// 16 codes fill the table; the 17th is never reported, the known ones stay false.
void test_once_per_code_full()
{
  http_error::OncePerCode once;
  for (uint16_t c = 0; c < 16; ++c)
  {
    TEST_ASSERT_TRUE(once.first(static_cast<uint16_t>(400 + c)));
  }
  TEST_ASSERT_FALSE(once.first(500));
  TEST_ASSERT_FALSE(once.first(400));
}

// Runs the server error reply tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_text_for_known_codes);
  RUN_TEST(test_text_for_unknown_code_is_null);
  RUN_TEST(test_once_per_code);
  RUN_TEST(test_once_per_code_full);
  return UNITY_END();
}
