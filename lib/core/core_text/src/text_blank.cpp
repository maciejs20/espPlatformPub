// Blank sets, trimming and character tests (text_blank.h). Pure functions, any thread.

#include "text_blank.h"

#include "utf8.h"

namespace core_text
{

namespace
{

// Byte length of the JS blank that ends just before `end`, 0 when the text before `end` does not end with one. A
// blank is 1 to 3 bytes long, so only those starts are tried.
std::size_t blank_before(std::string_view text, std::size_t end)
{
  for (std::size_t n = 1; n <= 3 && n <= end; ++n)
  {
    std::size_t pos = end - n;
    std::uint32_t cp = 0;
    if (utf8_char_len(text, pos) == n && utf8_next(text, pos, cp) && is_js_blank(cp))
    {
      return n;
    }
  }
  return 0;
}

} // namespace

// The "C" locale isspace() set.
bool is_ascii_blank(char c)
{
  return c == ' ' || (c >= '\t' && c <= '\r');
}

// ECMAScript WhiteSpace (TAB VT FF ZWNBSP USP: Zs) + LineTerminator (LF CR LS PS), Unicode 15 Zs list.
bool is_js_blank(std::uint32_t cp)
{
  return (cp >= 0x09u && cp <= 0x0Du) || cp == 0x20u || cp == 0xA0u || cp == 0x1680u ||
         (cp >= 0x2000u && cp <= 0x200Au) || cp == 0x2028u || cp == 0x2029u || cp == 0x202Fu || cp == 0x205Fu ||
         cp == 0x3000u || cp == 0xFEFFu;
}

// Moves both ends inward over ASCII blanks.
std::string_view trim_ascii_view(std::string_view text)
{
  std::size_t first = 0;
  std::size_t last = text.size();
  while (first < last && is_ascii_blank(text[first]))
  {
    ++first;
  }
  while (last > first && is_ascii_blank(text[last - 1]))
  {
    --last;
  }
  return text.substr(first, last - first);
}

// Decodes forward from the start, then steps back over blanks from the end.
std::string_view trim_js_view(std::string_view text)
{
  std::size_t first = 0;
  for (;;)
  {
    std::size_t pos = first;
    std::uint32_t cp = 0;
    if (!utf8_next(text, pos, cp) || !is_js_blank(cp))
    {
      break;
    }
    first = pos;
  }
  std::size_t last = text.size();
  while (last > first)
  {
    const std::size_t n = blank_before(text, last);
    if (n == 0 || last - n < first)
    {
      break;
    }
    last -= n;
  }
  return text.substr(first, last - first);
}

// Rejects the empty text first.
bool all_digits(std::string_view text)
{
  if (text.empty())
  {
    return false;
  }
  for (const char c : text)
  {
    if (c < '0' || c > '9')
    {
      return false;
    }
  }
  return true;
}

// Three ranges, else -1.
int hex_value(char c)
{
  if (c >= '0' && c <= '9')
  {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f')
  {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F')
  {
    return c - 'A' + 10;
  }
  return -1;
}

} // namespace core_text
