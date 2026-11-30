#pragma once

// A JSON string escaped byte for byte as JavaScript JSON.stringify writes it, for the writers json_buf::Writer does not
// fit (a std::string, or a writer that also counts the bytes beyond its buffer): the short escapes come from
// json_buf::escape_letter, every other byte below 0x20 is \u00xx in lower case, every other byte stays as it is.
// Part of lib/web/json_buf (contract §30). Header only, no state: any thread.

#include <string>
#include <string_view>

#include "json_buf.h"

namespace json_escape
{

// Hands `sink` (callable with a std::string_view) the escaped bytes of `text`, without quotes, in order.
template <typename Sink> void write(std::string_view text, Sink &&sink)
{
  static constexpr char kHex[] = "0123456789abcdef";
  for (const char &c : text)
  {
    const auto byte = static_cast<unsigned char>(c);
    const char letter = json_buf::escape_letter(c);
    if (letter != 0)
    {
      const char pair[2] = { '\\', letter };
      sink(std::string_view(pair, 2));
    }
    else if (byte < 0x20)
    {
      const char code[6] = { '\\', 'u', '0', '0', kHex[byte >> 4], kHex[byte & 0x0F] };
      sink(std::string_view(code, 6));
    }
    else
    {
      sink(std::string_view(&c, 1));
    }
  }
}

// `text` as a quoted JSON string literal, JSON.stringify(text).
inline std::string quoted(std::string_view text)
{
  std::string out = "\"";
  write(text, [&out](std::string_view part) { out += part; });
  out += '"';
  return out;
}

} // namespace json_escape
