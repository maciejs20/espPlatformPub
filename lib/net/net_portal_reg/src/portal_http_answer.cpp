// Incremental reader of the startupPortal HTTP answer (see portal_http_answer.h).

#include "portal_http_answer.h"

#include <cstring>

namespace portal_reg
{

namespace
{

// ASCII lower case of `c`.
char lower(char c)
{
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

// True when `line` (length `len`) starts with the header name `name` (lower case) followed by ':'; `value` then
// points after the colon and leading spaces.
bool header_is(const char *line, std::size_t len, const char *name, const char **value)
{
  const std::size_t n = std::strlen(name);
  if (len <= n || line[n] != ':')
  {
    return false;
  }
  for (std::size_t i = 0; i < n; ++i)
  {
    if (lower(line[i]) != name[i])
    {
      return false;
    }
  }
  const char *v = line + n + 1;
  while (v < line + len && (*v == ' ' || *v == '\t'))
  {
    ++v;
  }
  *value = v;
  return true;
}

// True when [v, end) starts with `word` (lower case), compared case-insensitively.
bool starts_with_lower(const char *v, const char *end, const char *word)
{
  for (; *word != '\0'; ++word, ++v)
  {
    if (v >= end || lower(*v) != *word)
    {
      return false;
    }
  }
  return true;
}

// Parses the decimal number in [v, end) (trailing spaces allowed) into `out`; false when not a number or too large.
bool parse_length(const char *v, const char *end, uint32_t *out)
{
  uint64_t n = 0;
  const char *p = v;
  while (p < end && *p >= '0' && *p <= '9')
  {
    n = n * 10u + static_cast<uint64_t>(*p - '0');
    if (n > UINT32_MAX)
    {
      return false;
    }
    ++p;
  }
  if (p == v)
  {
    return false;
  }
  while (p < end && (*p == ' ' || *p == '\t'))
  {
    ++p;
  }
  *out = static_cast<uint32_t>(n);
  return p == end;
}

// Parses "HTTP/1.x NNN[ reason]" into `status` (100-599); false otherwise.
bool parse_status_line(const char *line, std::size_t len, uint16_t *status)
{
  static constexpr char kPrefix[] = "HTTP/1.";
  constexpr std::size_t kPre = sizeof kPrefix - 1;
  if (len < kPre + 5 || std::memcmp(line, kPrefix, kPre) != 0 || line[kPre] < '0' || line[kPre] > '9' ||
      line[kPre + 1] != ' ')
  {
    return false;
  }
  const char *d = line + kPre + 2;
  uint16_t s = 0;
  for (int i = 0; i < 3; ++i)
  {
    if (d[i] < '0' || d[i] > '9')
    {
      return false;
    }
    s = static_cast<uint16_t>(s * 10u + static_cast<uint16_t>(d[i] - '0'));
  }
  if ((len > kPre + 5 && d[3] != ' ') || s < 100 || s > 599)
  {
    return false;
  }
  *status = s;
  return true;
}

} // namespace

// Starts with an empty body.
HttpAnswerReader::HttpAnswerReader(char *answer, std::size_t cap) : answer_(answer), cap_(cap)
{
  if (cap_ > 0)
  {
    answer_[0] = '\0';
  }
}

// Header bytes one by one, then the body in one copy.
AnswerState HttpAnswerReader::feed(const char *data, std::size_t len)
{
  std::size_t i = 0;
  while (state_ == AnswerState::NeedMore && !in_body_ && i < len)
  {
    state_ = header_byte(data[i++]);
  }
  if (state_ == AnswerState::NeedMore && in_body_ && i < len)
  {
    body_bytes(data + i, len - i);
  }
  return state_;
}

// The body ends at the peer close; a header cut short is a bad answer.
AnswerState HttpAnswerReader::finish()
{
  if (state_ == AnswerState::NeedMore)
  {
    state_ = in_body_ ? AnswerState::Done : AnswerState::Bad;
  }
  return state_;
}

// See header.
uint16_t HttpAnswerReader::status() const
{
  return status_;
}

// See header.
std::size_t HttpAnswerReader::body_len() const
{
  return kept_;
}

// One header byte: counted against kHeaderMax, kept (up to kLineKeep) until the line ends.
AnswerState HttpAnswerReader::header_byte(char ch)
{
  if (++header_bytes_ > kHeaderMax)
  {
    return AnswerState::Bad;
  }
  if (ch == '\n')
  {
    return end_of_line();
  }
  if (line_len_ < kLineKeep)
  {
    line_[line_len_] = ch;
  }
  if (line_len_ < UINT8_MAX)
  {
    ++line_len_;
  }
  return AnswerState::NeedMore;
}

// A complete line (CR stripped): the status line, a header of interest, or the empty line ending the header.
AnswerState HttpAnswerReader::end_of_line()
{
  std::size_t len = line_len_ < kLineKeep ? line_len_ : kLineKeep;
  const bool cut = line_len_ > kLineKeep;
  line_len_ = 0;
  if (!cut && len > 0 && line_[len - 1] == '\r')
  {
    --len;
  }
  if (!status_read_)
  {
    status_read_ = true;
    return !cut && parse_status_line(line_, len, &status_) ? AnswerState::NeedMore : AnswerState::Bad;
  }
  if (len == 0 && !cut)
  {
    return end_of_header();
  }
  return cut ? AnswerState::NeedMore : header_field(len);
}

// A complete header line of `len` kept bytes: Content-Length (malformed: Bad) and Transfer-Encoding are noted.
AnswerState HttpAnswerReader::header_field(std::size_t len)
{
  const char *v = nullptr;
  const char *end = line_ + len;
  if (header_is(line_, len, "content-length", &v))
  {
    if (!parse_length(v, end, &content_length_))
    {
      return AnswerState::Bad;
    }
    has_length_ = true;
  }
  else if (header_is(line_, len, "transfer-encoding", &v))
  {
    chunked_ = starts_with_lower(v, end, "chunked");
  }
  return AnswerState::NeedMore;
}

// Header complete: a chunked answer or Content-Length 0 is done; otherwise the body follows.
AnswerState HttpAnswerReader::end_of_header()
{
  if (chunked_ || (has_length_ && content_length_ == 0))
  {
    return AnswerState::Done;
  }
  in_body_ = true;
  return AnswerState::NeedMore;
}

// Body bytes: kept up to cap - 1, the rest discarded; done when Content-Length bytes arrived.
void HttpAnswerReader::body_bytes(const char *data, std::size_t len)
{
  if (has_length_)
  {
    const uint32_t want = content_length_ - body_seen_;
    if (len >= want)
    {
      len = want;
      state_ = AnswerState::Done;
    }
    body_seen_ += static_cast<uint32_t>(len);
  }
  const std::size_t room = cap_ > 0 ? cap_ - 1 - kept_ : 0;
  const std::size_t take = len < room ? len : room;
  if (take > 0)
  {
    std::memcpy(answer_ + kept_, data, take);
    kept_ += take;
    answer_[kept_] = '\0';
  }
}

} // namespace portal_reg
