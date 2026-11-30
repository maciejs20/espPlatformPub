// Firmware image marker (firmware_marker.h): tail parser, chunked stream reader, OTA verdict and the Polish refusal
// text.  Pure logic, tested natively (test/native/web/test_stream_scanner).

#include "firmware_marker.h"

#include <cstdio>
#include <cstring>

namespace fwmarker
{

namespace
{

// True for a character that may appear in a marker tail (ids, '=', ';').
bool tail_char(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '=' || c == ';' ||
         c == '-' || c == '_' || c == '.';
}

// Copies `len` bytes of `src` into `dst` of `cap` with a NUL; false when they do not fit or `len` is 0.
bool copy_value(char *dst, size_t cap, const char *src, size_t len)
{
  if (len == 0 || len >= cap)
  {
    return false;
  }
  std::memcpy(dst, src, len);
  dst[len] = '\0';
  return true;
}

// Stores one "key=value" pair of a tail in `out`; false for an unknown key, a repeated key or a value that does
// not fit.
bool take_pair(const char *pair, size_t len, Identity &out)
{
  const char *eq = static_cast<const char *>(std::memchr(pair, '=', len));
  if (eq == nullptr)
  {
    return false;
  }
  const size_t key_len = static_cast<size_t>(eq - pair);
  const char *value = eq + 1;
  const size_t value_len = len - key_len - 1;
  struct Field
  {
    const char *key;
    char *dst;
    size_t cap;
  };
  const Field fields[] = { { "board", out.board, sizeof out.board },
                           { "variant", out.variant, sizeof out.variant },
                           { "chip", out.chip, sizeof out.chip } };
  for (const Field &f : fields)
  {
    if (std::strlen(f.key) == key_len && std::memcmp(f.key, pair, key_len) == 0)
    {
      return f.dst[0] == '\0' && copy_value(f.dst, f.cap, value, value_len);
    }
  }
  return false;
}

// Parses the "key=value;key=value" form; false on any malformed pair.
bool parse_pairs(const char *tail, size_t len, Identity &out)
{
  size_t start = 0;
  while (start < len)
  {
    const char *semi = static_cast<const char *>(std::memchr(tail + start, ';', len - start));
    const size_t end = semi != nullptr ? static_cast<size_t>(semi - tail) : len;
    if (!take_pair(tail + start, end - start, out))
    {
      return false;
    }
    start = end + 1;
  }
  return out.board[0] != '\0' && out.variant[0] != '\0';
}

} // namespace

// Legacy tail or key=value pairs; a refused tail leaves `out` empty.
bool parse_tail(const char *tail, size_t len, Identity &out)
{
  out = Identity{};
  if (len == sizeof kLegacyTail - 1 && std::memcmp(tail, kLegacyTail, len) == 0)
  {
    std::snprintf(out.board, sizeof out.board, "%s", kLegacyBoard);
    std::snprintf(out.variant, sizeof out.variant, "%s", kLegacyVariant);
    std::snprintf(out.chip, sizeof out.chip, "%s", kLegacyChip);
    return true;
  }
  if (!parse_pairs(tail, len, out))
  {
    out = Identity{};
    return false;
  }
  return true;
}

// Feeds every byte until a marker is found.
void Reader::feed(const void *chunk, size_t n)
{
  const char *data = static_cast<const char *>(chunk);
  for (size_t i = 0; i < n && !found_; ++i)
  {
    take(data[i]);
  }
}

namespace
{

// Advances the match of one prefix by byte `c`; returns the new count.  A prefix has '#' only at its start, so a
// mismatch restarts at 1 when the byte is '#' and at 0 otherwise.
size_t advance(const char *prefix, size_t matched, char c)
{
  if (c == prefix[matched])
  {
    return matched + 1;
  }
  return c == '#' ? 1 : 0;
}

} // namespace

// Prefix matching, then tail collection up to the closing '#'.
void Reader::take(char c)
{
  if (!in_tail_)
  {
    matched_ = advance(kPrefix, matched_, c);
    if (matched_ == kPrefixLen)
    {
      in_tail_ = true;
      tail_len_ = 0;
    }
    return;
  }
  if (c == '#')
  {
    found_ = parse_tail(tail_, tail_len_, identity_);
    // A refused tail: this '#' may open the next marker.
    restart(1);
    return;
  }
  if (!tail_char(c) || tail_len_ == kTailMax)
  {
    restart(0);
    return;
  }
  tail_[tail_len_++] = c;
}

// Back to prefix matching with `matched` bytes ('#' already seen or not) of the prefix.
void Reader::restart(size_t matched)
{
  in_tail_ = false;
  matched_ = matched;
  tail_len_ = 0;
}

// Missing without a marker; Match only when board and variant both equal the running ones.
Verdict judge(const Reader &reader, const char *board, const char *variant)
{
  if (!reader.found())
  {
    return Verdict::Missing;
  }
  const Identity &id = reader.identity();
  return std::strcmp(id.board, board) == 0 && std::strcmp(id.variant, variant) == 0 ? Verdict::Match
                                                                                    : Verdict::OtherBoard;
}

// The refusal text of docs/api.md (POST /api/ota, 409).
bool format_other_board(const Identity &image, const char *board, const char *variant, char *out, size_t cap)
{
  if (out == nullptr || cap == 0)
  {
    return false;
  }
  const int n = std::snprintf(out, cap, "Obraz dla innej płytki (%s %s) – ta płytka: %s %s", image.board,
                              image.variant, board, variant);
  return n >= 0 && static_cast<size_t>(n) < cap;
}

} // namespace fwmarker
