// Tests of lib/core/core_text base64: RFC 4648 section 10 vectors both ways, sizes, buffer limits, malformed input.
// Run: pio test -e native -f native/core/test_base64
#include <base64.h>
#include <cstring>
#include <string_view>
#include <unity.h>

using namespace std::string_view_literals;

namespace
{

// RFC 4648 section 10 test vectors.
constexpr const char *kPlain[] = {"", "f", "fo", "foo", "foob", "fooba", "foobar"};
constexpr const char *kCoded[] = {"", "Zg==", "Zm8=", "Zm9v", "Zm9vYg==", "Zm9vYmE=", "Zm9vYmFy"};

// Output buffers, filled with a marker before each test.
char s_text[16];
std::uint8_t s_bytes[8];

// Decodes `text` into s_bytes (whole buffer); returns the result and sets `len`.
bool decode(std::string_view text, std::size_t &len)
{
  return core_text::base64_decode(text, s_bytes, sizeof s_bytes, len);
}

} // namespace

// Fills both buffers with a marker.
void setUp()
{
  std::memset(s_text, 'x', sizeof s_text);
  std::memset(s_bytes, 0xAA, sizeof s_bytes);
}

// Nothing to release.
void tearDown()
{
}

// Every RFC vector encodes exactly.
void test_encode_vectors()
{
  for (std::size_t i = 0; i < 7; ++i)
  {
    const std::size_t n = std::strlen(kPlain[i]);
    TEST_ASSERT_EQUAL_UINT(std::strlen(kCoded[i]), core_text::base64_encoded_len(n));
    TEST_ASSERT_TRUE(core_text::base64_encode(reinterpret_cast<const std::uint8_t *>(kPlain[i]), n, s_text,
                                              sizeof s_text));
    TEST_ASSERT_EQUAL_STRING(kCoded[i], s_text);
  }
}

// Every RFC vector decodes exactly.
void test_decode_vectors()
{
  for (std::size_t i = 0; i < 7; ++i)
  {
    std::size_t len = 99;
    TEST_ASSERT_TRUE(decode(kCoded[i], len));
    TEST_ASSERT_EQUAL_UINT(std::strlen(kPlain[i]), len);
    if (len > 0)
    {
      TEST_ASSERT_EQUAL_MEMORY(kPlain[i], s_bytes, len);
    }
  }
}

// Encode needs room for the text and the NUL: below fails with an empty output, at fits.
void test_encode_capacity()
{
  const auto *foo = reinterpret_cast<const std::uint8_t *>("foo");
  TEST_ASSERT_FALSE(core_text::base64_encode(foo, 3, s_text, 4));
  TEST_ASSERT_EQUAL_CHAR('\0', s_text[0]);
  TEST_ASSERT_TRUE(core_text::base64_encode(foo, 3, s_text, 5));
  TEST_ASSERT_EQUAL_STRING("Zm9v", s_text);
  TEST_ASSERT_FALSE(core_text::base64_encode(nullptr, 1, s_text, sizeof s_text));
  TEST_ASSERT_TRUE(core_text::base64_encode(nullptr, 0, s_text, 1));
  TEST_ASSERT_EQUAL_STRING("", s_text);
}

// Decode needs room for the bytes: below fails with length 0, at fits.
void test_decode_capacity()
{
  std::size_t len = 99;
  TEST_ASSERT_FALSE(core_text::base64_decode("Zm9vYg=="sv, s_bytes, 3, len));
  TEST_ASSERT_EQUAL_UINT(0, len);
  TEST_ASSERT_TRUE(core_text::base64_decode("Zm9vYg=="sv, s_bytes, 4, len));
  TEST_ASSERT_EQUAL_UINT(4, len);
  TEST_ASSERT_EQUAL_UINT(6, core_text::base64_decoded_max(8));
}

// Lengths that are no multiple of 4 are refused.
void test_decode_bad_length()
{
  std::size_t len = 99;
  TEST_ASSERT_FALSE(decode("Zg="sv, len));
  TEST_ASSERT_EQUAL_UINT(0, len);
  TEST_ASSERT_FALSE(decode("Zm9vY"sv, len));
  TEST_ASSERT_FALSE(decode("Z"sv, len));
}

// Characters outside the alphabet are refused (URL-safe ones, blanks, line breaks).
void test_decode_bad_characters()
{
  std::size_t len = 0;
  TEST_ASSERT_FALSE(decode("Zm9-"sv, len));
  TEST_ASSERT_FALSE(decode("Zm9_"sv, len));
  TEST_ASSERT_FALSE(decode("Zm 9"sv, len));
  TEST_ASSERT_FALSE(decode("Zm9\n"sv, len));
  TEST_ASSERT_TRUE(decode("+/+/"sv, len));
  TEST_ASSERT_EQUAL_HEX8(0xFB, s_bytes[0]);
}

// '=' only in the last one or two places; three, inner or a whole group of '=' are refused.
void test_decode_bad_padding()
{
  std::size_t len = 0;
  TEST_ASSERT_FALSE(decode("Z==="sv, len));
  TEST_ASSERT_FALSE(decode("===="sv, len));
  TEST_ASSERT_FALSE(decode("Zg==Zg=="sv, len));
  TEST_ASSERT_FALSE(decode("Z=g="sv, len));
}

// Non-zero bits under the padding are refused (only the canonical form).
void test_decode_noncanonical()
{
  std::size_t len = 0;
  TEST_ASSERT_FALSE(decode("Zh=="sv, len));
  TEST_ASSERT_FALSE(decode("Zm9="sv, len));
}

// Runs every case.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_encode_vectors);
  RUN_TEST(test_decode_vectors);
  RUN_TEST(test_encode_capacity);
  RUN_TEST(test_decode_capacity);
  RUN_TEST(test_decode_bad_length);
  RUN_TEST(test_decode_bad_characters);
  RUN_TEST(test_decode_bad_padding);
  RUN_TEST(test_decode_noncanonical);
  return UNITY_END();
}
