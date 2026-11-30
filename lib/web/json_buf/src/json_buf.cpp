// JSON text into a fixed buffer (json_buf.h). Pure logic; one writer per task.

#include "json_buf.h"

#include <cstdio>

namespace json_buf
{

// The short escapes of JSON (RFC 8259 section 7), the ones JSON.stringify uses.
char escape_letter(char c)
{
  switch (c)
  {
  case '"': return '"';
  case '\\': return '\\';
  case '\b': return 'b';
  case '\f': return 'f';
  case '\n': return 'n';
  case '\r': return 'r';
  case '\t': return 't';
  default: return 0;
  }
}

// Terminates the empty text when there is room for it.
Writer::Writer(char *buf, std::size_t cap) : buf_(buf), cap_(buf != nullptr ? cap : 0)
{
  if (cap_ == 0)
  {
    overflow_ = true;
    buf_ = nullptr;
    return;
  }
  buf_[0] = '\0';
}

// Keeps one byte for the NUL; after an overflow nothing more is written.
void Writer::put(char c)
{
  if (overflow_ || len_ + 1 >= cap_)
  {
    overflow_ = true;
    return;
  }
  buf_[len_++] = c;
  buf_[len_] = '\0';
}

// Byte by byte.
void Writer::raw(std::string_view text)
{
  for (const char c : text)
  {
    put(c);
  }
}

// Short escape, \u00XX below 0x20, else the byte itself.
void Writer::string(std::string_view text)
{
  static constexpr char kHex[] = "0123456789abcdef";
  put('"');
  for (const char c : text)
  {
    const char e = escape_letter(c);
    const auto b = static_cast<unsigned char>(c);
    if (e != 0)
    {
      put('\\');
      put(e);
    }
    else if (b < 0x20u)
    {
      raw("\\u00");
      put(kHex[b >> 4]);
      put(kHex[b & 0x0Fu]);
    }
    else
    {
      put(c);
    }
  }
  put('"');
}

// snprintf into a local buffer (20 digits and a sign at most), then raw().
void Writer::integer(std::int64_t value)
{
  char t[24];
  const int n = std::snprintf(t, sizeof t, "%lld", static_cast<long long>(value));
  raw(std::string_view(t, static_cast<std::size_t>(n)));
}

// Same for the unsigned range.
void Writer::unsigned_integer(std::uint64_t value)
{
  char t[24];
  const int n = std::snprintf(t, sizeof t, "%llu", static_cast<unsigned long long>(value));
  raw(std::string_view(t, static_cast<std::size_t>(n)));
}

// The two literals.
void Writer::boolean(bool value)
{
  raw(value ? "true" : "false");
}

} // namespace json_buf
