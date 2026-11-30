#pragma once

// JSON text into a caller's fixed buffer (no heap), with an overflow flag instead of a cut that goes unnoticed. Part of
// lib/web. Strings are escaped exactly like JavaScript JSON.stringify of a well-formed string: \" \\ \b \f \n \r \t,
// every other byte below 0x20 as \u00XX with lower-case hex, nothing else (no '/', no byte >= 0x7F, no  ); the
// bytes of the text are copied as they are, so valid UTF-8 in gives valid UTF-8 out.
//
// The writer adds no separators of its own: the caller writes '{', ':' and ',' through raw(). The buffer always holds a
// NUL after the written bytes. Once a write does not fit, overflow() is true, the bytes that fitted stay and every
// later write is dropped; the text is then incomplete and must not be sent.
//
// Threads: one writer belongs to one task; writers on separate buffers are independent.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace json_buf
{

// Escape letter of `c` in a JSON string (one of " \ b f n r t), 0 when `c` needs none of these (it is written as it
// is, or as \u00XX when below 0x20). The one table of these letters; lib/web/json_stream uses it too.
char escape_letter(char c);

// Writer into `buf` of `cap` bytes; the buffer stays owned by the caller and must outlive the writer.
class Writer
{
public:
  // `cap` 0 (or `buf` nullptr) is a writer that has overflowed already.
  Writer(char *buf, std::size_t cap);

  // Appends `text` as it is (JSON punctuation, a key already escaped, a literal).
  void raw(std::string_view text);
  // Appends `text` quoted and escaped.
  void string(std::string_view text);
  // Appends a decimal integer.
  void integer(std::int64_t value);
  void unsigned_integer(std::uint64_t value);
  // Appends true or false.
  void boolean(bool value);

  // A write did not fit (or the writer had no buffer).
  bool overflow() const
  {
    return overflow_;
  }
  // Bytes written, without the NUL.
  std::size_t length() const
  {
    return len_;
  }
  // The NUL-ended text ("" for a writer without a buffer).
  const char *c_str() const
  {
    return buf_ != nullptr ? buf_ : "";
  }

private:
  // Appends one byte when it fits with the NUL, else marks the overflow.
  void put(char c);

  char *buf_;
  std::size_t cap_;
  std::size_t len_ = 0;
  bool overflow_ = false;
};

} // namespace json_buf
