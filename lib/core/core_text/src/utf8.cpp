// UTF-8 validation, decoding and cuts (utf8.h). Pure functions, any thread.

#include "utf8.h"

namespace core_text
{

namespace
{

// A continuation byte 10xxxxxx.
constexpr bool is_cont(std::uint8_t b)
{
  return (b & 0xC0u) == 0x80u;
}

// Bytes of the sequence starting at `pos`: the valid length, or 1 for an invalid byte (a character of its own).
std::size_t step_len(std::string_view text, std::size_t pos)
{
  const std::size_t n = utf8_char_len(text, pos);
  return n != 0 ? n : 1;
}

// UTF-16 units of the character of `n` bytes: only a 4-byte sequence (above U+FFFF) takes a surrogate pair.
constexpr std::size_t units_of(std::size_t n)
{
  return n == 4 ? 2 : 1;
}

} // namespace

// RFC 3629 table 4 ("UTF8-octets"): the second byte range depends on the lead byte (E0, ED, F0, F4 narrowed).
std::size_t utf8_char_len(std::string_view text, std::size_t pos)
{
  if (pos >= text.size())
  {
    return 0;
  }
  const auto b0 = static_cast<std::uint8_t>(text[pos]);
  if (b0 < 0x80u)
  {
    return 1;
  }
  std::size_t len = 0;
  std::uint8_t lo = 0x80u;
  std::uint8_t hi = 0xBFu;
  if (b0 >= 0xC2u && b0 <= 0xDFu)
  {
    len = 2;
  }
  else if (b0 >= 0xE0u && b0 <= 0xEFu)
  {
    len = 3;
    lo = b0 == 0xE0u ? 0xA0u : 0x80u; // overlong below U+0800
    hi = b0 == 0xEDu ? 0x9Fu : 0xBFu; // surrogates U+D800-U+DFFF
  }
  else if (b0 >= 0xF0u && b0 <= 0xF4u)
  {
    len = 4;
    lo = b0 == 0xF0u ? 0x90u : 0x80u; // overlong below U+10000
    hi = b0 == 0xF4u ? 0x8Fu : 0xBFu; // above U+10FFFF
  }
  else
  {
    return 0; // continuation byte, C0/C1 (overlong) or F5-FF
  }
  if (text.size() - pos < len)
  {
    return 0;
  }
  const auto b1 = static_cast<std::uint8_t>(text[pos + 1]);
  if (b1 < lo || b1 > hi)
  {
    return 0;
  }
  for (std::size_t i = 2; i < len; ++i)
  {
    if (!is_cont(static_cast<std::uint8_t>(text[pos + i])))
    {
      return 0;
    }
  }
  return len;
}

// Walks the text sequence by sequence.
bool utf8_valid(std::string_view text)
{
  std::size_t pos = 0;
  while (pos < text.size())
  {
    const std::size_t n = utf8_char_len(text, pos);
    if (n == 0)
    {
      return false;
    }
    pos += n;
  }
  return true;
}

// Payload bits: 7 of a single byte, 5/4/3 of a lead byte, 6 of each continuation byte.
bool utf8_next(std::string_view text, std::size_t &pos, std::uint32_t &cp)
{
  const std::size_t n = utf8_char_len(text, pos);
  if (n == 0)
  {
    return false;
  }
  constexpr std::uint8_t kLeadMask[5] = {0, 0x7Fu, 0x1Fu, 0x0Fu, 0x07u};
  std::uint32_t value = static_cast<std::uint8_t>(text[pos]) & kLeadMask[n];
  for (std::size_t i = 1; i < n; ++i)
  {
    value = (value << 6) | (static_cast<std::uint8_t>(text[pos + i]) & 0x3Fu);
  }
  cp = value;
  pos += n;
  return true;
}

// Stops before the first character that would pass `max_bytes`.
std::size_t utf8_cut(std::string_view text, std::size_t max_bytes)
{
  std::size_t pos = 0;
  while (pos < text.size())
  {
    const std::size_t n = step_len(text, pos);
    if (pos + n > max_bytes)
    {
      break;
    }
    pos += n;
  }
  return pos;
}

// Sum of the units of every character.
std::size_t utf16_length(std::string_view text)
{
  std::size_t units = 0;
  for (std::size_t pos = 0; pos < text.size(); pos += step_len(text, pos))
  {
    units += units_of(utf8_char_len(text, pos));
  }
  return units;
}

// Stops before the first character whose units would pass `max_units`.
std::size_t utf16_cut(std::string_view text, std::size_t max_units)
{
  std::size_t pos = 0;
  std::size_t units = 0;
  while (pos < text.size())
  {
    const std::size_t n = step_len(text, pos);
    const std::size_t u = units_of(utf8_char_len(text, pos));
    if (units + u > max_units)
    {
      break;
    }
    units += u;
    pos += n;
  }
  return pos;
}

} // namespace core_text
