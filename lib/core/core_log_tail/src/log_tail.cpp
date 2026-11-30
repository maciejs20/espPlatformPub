// Log tail region across a software restart (log_tail.h).

#include "log_tail.h"

#include <crc32.h>

namespace log_tail
{
namespace
{
// Byte at logical offset `i` (0 = oldest) of the circular text area.
char at(const Header &h, const char *text, std::size_t cap, std::size_t i)
{
  return text[(h.start + i) % cap];
}

// Drops the oldest whole line: start moves past its '\n'.
void drop_oldest(Header &h, const char *text, std::size_t cap)
{
  std::size_t n = 0;
  while (n < h.used && at(h, text, cap, n) != '\n')
  {
    ++n;
  }
  const std::size_t gone = n < h.used ? n + 1 : h.used;
  h.start = static_cast<std::uint16_t>((h.start + gone) % cap);
  h.used = static_cast<std::uint16_t>(h.used - gone);
  if (h.lines > 0)
  {
    --h.lines;
  }
}

// CRC of the header fields after `crc` and of the whole text area.
std::uint32_t region_crc(const Header &h, const char *text, std::size_t cap)
{
  const std::uint8_t fields[8] = {
      static_cast<std::uint8_t>(h.start),      static_cast<std::uint8_t>(h.start >> 8),
      static_cast<std::uint8_t>(h.used),       static_cast<std::uint8_t>(h.used >> 8),
      static_cast<std::uint8_t>(h.lines),      static_cast<std::uint8_t>(h.lines >> 8),
      h.reason,                                h.reserved,
  };
  return crc32(crc32(0, fields, sizeof fields), text, cap);
}
} // namespace

// The shared CRC-32 of lib/core/core_crc (the tail is sealed once per restart and checked once per boot).
std::uint32_t crc32(std::uint32_t crc, const void *data, std::size_t len)
{
  return core_crc::crc32(crc, data, len);
}

// All fields zero: no lines, not valid.
void clear(Header &h)
{
  h = Header{};
}

// Cut, make room by dropping whole old lines, then copy with the wrap.
void append(Header &h, char *text, std::size_t cap, const char *line, std::size_t len)
{
  if (cap < 2 || cap > 0xFFFFu || (line == nullptr && len > 0))
  {
    return;
  }
  if (h.start >= cap || h.used > cap)
  {
    clear(h);
  }
  if (len > cap - 1)
  {
    len = cap - 1;
  }
  while (h.used + len + 1 > cap)
  {
    drop_oldest(h, text, cap);
  }
  std::size_t w = (h.start + h.used) % cap;
  for (std::size_t i = 0; i < len; ++i)
  {
    // A '\n' inside the line would split it in two on replay and break the line count.
    text[w] = line[i] == '\n' ? ' ' : line[i];
    w = (w + 1) % cap;
  }
  text[w] = '\n';
  h.used = static_cast<std::uint16_t>(h.used + len + 1);
  ++h.lines;
}

// Reason, magic, then the CRC over the final fields.
void seal(Header &h, const char *text, std::size_t cap, std::uint8_t reason)
{
  h.reason = reason;
  h.magic = kMagic;
  h.crc = region_crc(h, text, cap);
}

// Magic, offsets within the area, CRC.
bool valid(const Header &h, const char *text, std::size_t cap)
{
  return h.magic == kMagic && cap > 0 && h.start < cap && h.used <= cap && h.crc == region_crc(h, text, cap);
}

// Never after a power-on; otherwise only a sealed, intact region.
bool should_replay(const Header &h, const char *text, std::size_t cap, bool power_on)
{
  return !power_on && valid(h, text, cap);
}

// One line out of the circular area, cut to the output buffer.
bool next_line(const Header &h, const char *text, std::size_t cap, std::size_t &pos, char *out, std::size_t out_cap)
{
  if (out_cap == 0 || pos >= h.used || cap == 0)
  {
    return false;
  }
  std::size_t n = 0;
  while (pos < h.used)
  {
    const char c = at(h, text, cap, pos);
    ++pos;
    if (c == '\n')
    {
      break;
    }
    if (n + 1 < out_cap)
    {
      out[n++] = c;
    }
  }
  out[n] = '\0';
  return true;
}

} // namespace log_tail
