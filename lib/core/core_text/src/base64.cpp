// Base64 encode and decode (base64.h). Pure functions, any thread.

#include "base64.h"

namespace core_text
{

namespace
{

// RFC 4648 table 1.
constexpr char kAlphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// Value 0-63 of an alphabet character, -1 for any other byte ('=' included).
int value_of(char c)
{
  if (c >= 'A' && c <= 'Z')
  {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z')
  {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9')
  {
    return c - '0' + 52;
  }
  if (c == '+')
  {
    return 62;
  }
  return c == '/' ? 63 : -1;
}

// Number of '=' at the end of a text whose length is a multiple of 4 (0-2), or -1 when '=' stands elsewhere.
int padding_of(std::string_view text)
{
  const std::size_t n = text.size();
  int pad = 0;
  if (n >= 1 && text[n - 1] == '=')
  {
    pad = (n >= 2 && text[n - 2] == '=') ? 2 : 1;
  }
  for (std::size_t i = 0; i + static_cast<std::size_t>(pad) < n; ++i)
  {
    if (text[i] == '=')
    {
      return -1;
    }
  }
  return pad;
}

} // namespace

// Groups of 3 bytes to 4 characters; the last group padded.
bool base64_encode(const std::uint8_t *data, std::size_t len, char *out, std::size_t cap)
{
  if (out == nullptr || cap < base64_encoded_len(len) + 1 || (data == nullptr && len > 0))
  {
    if (out != nullptr && cap > 0)
    {
      out[0] = '\0';
    }
    return false;
  }
  std::size_t o = 0;
  for (std::size_t i = 0; i < len; i += 3)
  {
    const std::size_t left = len - i;
    const std::uint32_t v = (static_cast<std::uint32_t>(data[i]) << 16) |
                            (left > 1 ? static_cast<std::uint32_t>(data[i + 1]) << 8 : 0u) |
                            (left > 2 ? static_cast<std::uint32_t>(data[i + 2]) : 0u);
    out[o++] = kAlphabet[(v >> 18) & 0x3Fu];
    out[o++] = kAlphabet[(v >> 12) & 0x3Fu];
    out[o++] = left > 1 ? kAlphabet[(v >> 6) & 0x3Fu] : '=';
    out[o++] = left > 2 ? kAlphabet[v & 0x3Fu] : '=';
  }
  out[o] = '\0';
  return true;
}

// Checks the shape first (length, padding place, size), then decodes group by group.
bool base64_decode(std::string_view text, std::uint8_t *out, std::size_t cap, std::size_t &out_len)
{
  out_len = 0;
  if (text.size() % 4 != 0)
  {
    return false;
  }
  const int pad = padding_of(text);
  if (pad < 0)
  {
    return false;
  }
  const std::size_t total = base64_decoded_max(text.size()) - static_cast<std::size_t>(pad);
  if (total > cap || (out == nullptr && total > 0))
  {
    return false;
  }
  std::size_t o = 0;
  for (std::size_t i = 0; i < text.size(); i += 4)
  {
    std::uint32_t v = 0;
    for (std::size_t k = 0; k < 4; ++k)
    {
      const char c = text[i + k];
      const int d = c == '=' ? 0 : value_of(c);
      if (d < 0)
      {
        return false;
      }
      v = (v << 6) | static_cast<std::uint32_t>(d);
    }
    const std::size_t bytes = i + 4 == text.size() ? 3 - static_cast<std::size_t>(pad) : 3;
    if ((bytes == 1 && (v & 0xFFFFu) != 0) || (bytes == 2 && (v & 0xFFu) != 0))
    {
      return false;
    }
    for (std::size_t k = 0; k < bytes; ++k)
    {
      out[o++] = static_cast<std::uint8_t>(v >> (16 - 8 * k));
    }
  }
  out_len = o;
  return true;
}

} // namespace core_text
