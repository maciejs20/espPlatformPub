// Streamed JSON replies (json_stream.h): the bounded chunk writer, the key escape of ArduinoJson's serializer, the
// composer that joins small documents into one JSON value and the element finder of stored JSON text.

#include "json_stream.h"

#include <json_buf.h>

#include <cstring>

namespace json_stream
{
namespace
{

// Writer adapter that drops the first and the last byte of what it gets: the braces of a serialised object, so its
// members go into an object that is already open.  The last byte is held back until the next one arrives.
class StripOuter
{
public:
  explicit StripOuter(ChunkWriter &w) : w_(w)
  {
  }

  // Passes the byte before `c` on (the first byte of all is dropped); returns 1.
  std::size_t write(std::uint8_t c)
  {
    if (seen_ > 0 && has_held_)
    {
      w_.write(held_);
    }
    if (seen_ > 0)
    {
      held_ = c;
      has_held_ = true;
    }
    ++seen_;
    return 1;
  }

  // Byte by byte through write(c); returns `n`.
  std::size_t write(const std::uint8_t *s, std::size_t n)
  {
    for (std::size_t i = 0; i < n; ++i)
    {
      write(s[i]);
    }
    return n;
  }

private:
  ChunkWriter &w_;
  std::size_t seen_ = 0;
  std::uint8_t held_ = 0;
  bool has_held_ = false;
};

// Escape letter of `c` in ArduinoJson's serializer (EscapeSequence), 0 when `c` is written as it is: the same seven
// letters as JSON.stringify, from the one table in lib/web/json_buf (ArduinoJson writes the other control bytes as
// they are, so only the letters are shared).
char escape_of(char c)
{
  return json_buf::escape_letter(c);
}

// Position not found / malformed text in the scanner below.
constexpr std::size_t kBad = static_cast<std::size_t>(-1);

// First position at or after `pos` that is not JSON white space (`len` when none).
std::size_t skip_ws(const char *t, std::size_t len, std::size_t pos)
{
  while (pos < len && (t[pos] == ' ' || t[pos] == '\t' || t[pos] == '\n' || t[pos] == '\r'))
  {
    ++pos;
  }
  return pos;
}

// Position after the string that starts at `pos` (its opening quote); kBad when it does not end.
std::size_t skip_string(const char *t, std::size_t len, std::size_t pos)
{
  for (std::size_t i = pos + 1; i < len; ++i)
  {
    if (t[i] == '\\')
    {
      ++i;
    }
    else if (t[i] == '"')
    {
      return i + 1;
    }
  }
  return kBad;
}

// Position after the object or array that starts at `pos`, counting brackets outside strings; kBad when unclosed.
std::size_t skip_container(const char *t, std::size_t len, std::size_t pos)
{
  std::size_t depth = 0;
  for (std::size_t i = pos; i < len;)
  {
    const char c = t[i];
    if (c == '"')
    {
      i = skip_string(t, len, i);
      if (i == kBad)
      {
        return kBad;
      }
      continue;
    }
    if (c == '{' || c == '[')
    {
      ++depth;
    }
    else if ((c == '}' || c == ']') && --depth == 0)
    {
      return i + 1;
    }
    ++i;
  }
  return kBad;
}

// Position after the value that starts at `pos`: a string, a container, or a literal or number up to the next
// separator; kBad when malformed or empty.
std::size_t skip_value(const char *t, std::size_t len, std::size_t pos)
{
  if (pos >= len)
  {
    return kBad;
  }
  if (t[pos] == '"')
  {
    return skip_string(t, len, pos);
  }
  if (t[pos] == '{' || t[pos] == '[')
  {
    return skip_container(t, len, pos);
  }
  std::size_t i = pos;
  while (i < len && t[i] != ',' && t[i] != '}' && t[i] != ']' && t[i] != ' ' && t[i] != '\t' && t[i] != '\n' &&
         t[i] != '\r')
  {
    ++i;
  }
  return i == pos ? kBad : i;
}

// Position of the next item after the item that ends at `pos`: after its comma; kBad at the closing `close` of the
// container (`closed` true) or at anything else (`closed` false: malformed).
std::size_t after_item(const char *t, std::size_t len, std::size_t pos, char close, bool &closed)
{
  pos = skip_ws(t, len, pos);
  closed = pos < len && t[pos] == close;
  return pos < len && t[pos] == ',' ? skip_ws(t, len, pos + 1) : kBad;
}

// Position of the value of root member `key` (its first byte); kBad when the root is not an object, has no such
// member (`missing` true: the object ended cleanly before it) or is malformed before it.
std::size_t member_value(const char *t, std::size_t len, const char *key, bool &missing)
{
  missing = false;
  std::size_t pos = skip_ws(t, len, 0);
  if (pos >= len || t[pos] != '{')
  {
    return kBad;
  }
  const std::size_t key_len = std::strlen(key);
  pos = skip_ws(t, len, pos + 1);
  // An object without members ends at once; after a comma another member must follow.
  missing = pos < len && t[pos] == '}';
  while (pos < len && t[pos] == '"')
  {
    const std::size_t key_end = skip_string(t, len, pos);
    const std::size_t colon = key_end == kBad ? kBad : skip_ws(t, len, key_end);
    if (colon >= len || t[colon] != ':')
    {
      return kBad;
    }
    const std::size_t value = skip_ws(t, len, colon + 1);
    if (key_end - pos - 2 == key_len && std::memcmp(t + pos + 1, key, key_len) == 0)
    {
      return value;
    }
    pos = skip_value(t, len, value);
    pos = pos == kBad ? kBad : after_item(t, len, pos, '}', missing);
  }
  return kBad;
}

} // namespace

// Walks the elements of the array of `key` up to `index`; every step checks the separator after an element.
ElementFind array_element(const char *text, std::size_t len, const char *key, std::size_t index, std::size_t &begin,
                          std::size_t &end)
{
  begin = 0;
  end = 0;
  bool missing = false;
  std::size_t pos = text == nullptr || key == nullptr ? kBad : member_value(text, len, key, missing);
  if (pos >= len || text[pos] != '[')
  {
    return ElementFind::NoArray;
  }
  pos = skip_ws(text, len, pos + 1);
  if (pos < len && text[pos] == ']')
  {
    return ElementFind::End;
  }
  for (std::size_t i = 0; pos < len; ++i)
  {
    const std::size_t after = skip_value(text, len, pos);
    if (after == kBad)
    {
      return ElementFind::NoArray;
    }
    if (i == index)
    {
      begin = pos;
      end = after;
      return ElementFind::Found;
    }
    bool closed = false;
    pos = after_item(text, len, after, ']', closed);
    if (closed)
    {
      return ElementFind::End;
    }
  }
  return ElementFind::NoArray;
}

// The value span of root member `key`, or why there is none.
MemberFind member_span(const char *text, std::size_t len, const char *key, std::size_t &begin, std::size_t &end)
{
  begin = 0;
  end = 0;
  if (text == nullptr || key == nullptr)
  {
    return MemberFind::Malformed;
  }
  bool missing = false;
  const std::size_t pos = member_value(text, len, key, missing);
  if (pos == kBad)
  {
    return missing ? MemberFind::Missing : MemberFind::Malformed;
  }
  const std::size_t after = skip_value(text, len, pos);
  if (after == kBad)
  {
    return MemberFind::Malformed;
  }
  begin = pos;
  end = after;
  return MemberFind::Found;
}

// Starts empty with the caller's buffer.
ChunkWriter::ChunkWriter(char *buf, std::size_t cap, Sink sink, void *ctx)
    : buf_(buf), cap_(cap == 0 ? 1 : cap), sink_(sink), ctx_(ctx)
{
}

// A full buffer goes to the sink before the byte is stored, so the buffer never holds more than `cap` bytes.
std::size_t ChunkWriter::write(std::uint8_t c)
{
  if (failed_)
  {
    return 0;
  }
  if (len_ == cap_ && !flush())
  {
    return 0;
  }
  buf_[len_++] = static_cast<char>(c);
  ++total_;
  return 1;
}

// Copies as much as fits, sends the full buffer, repeats.
std::size_t ChunkWriter::write(const std::uint8_t *s, std::size_t n)
{
  for (std::size_t done = 0; done < n;)
  {
    if (failed_)
    {
      return 0;
    }
    if (len_ == cap_ && !flush())
    {
      return 0;
    }
    std::size_t part = cap_ - len_;
    part = part < n - done ? part : n - done;
    for (std::size_t i = 0; i < part; ++i)
    {
      buf_[len_ + i] = static_cast<char>(s[done + i]);
    }
    len_ += part;
    total_ += part;
    done += part;
  }
  return n;
}

// An empty buffer is not sent (the sink never gets zero bytes); a refusal marks the writer failed for good.
bool ChunkWriter::flush()
{
  if (failed_)
  {
    return false;
  }
  if (len_ == 0)
  {
    return true;
  }
  ++sends_;
  if (sink_ == nullptr || !sink_(ctx_, buf_, len_))
  {
    failed_ = true;
    len_ = 0;
    return false;
  }
  len_ = 0;
  return true;
}

// Drops the buffered bytes; the total keeps counting them.
void ChunkWriter::discard()
{
  len_ = 0;
}

// Quotes and escapes `key` byte by byte like ArduinoJson's TextFormatter::writeChar (no \u escapes for C strings).
void write_string(ChunkWriter &w, const char *key)
{
  w.write(static_cast<std::uint8_t>('"'));
  for (const char *p = key; p != nullptr && *p != '\0'; ++p)
  {
    const char e = escape_of(*p);
    if (e != 0)
    {
      w.write(static_cast<std::uint8_t>('\\'));
      w.write(static_cast<std::uint8_t>(e));
    }
    else
    {
      w.write(static_cast<std::uint8_t>(*p));
    }
  }
  w.write(static_cast<std::uint8_t>('"'));
}

// Writes into `w`; nothing is open yet.
Composer::Composer(ChunkWriter &w) : w_(w)
{
}

// Marks the composer failed; returns false for the caller to pass on.
bool Composer::fail()
{
  failed_ = true;
  return false;
}

// The comma before every item of a container but the first; false when the composer failed.
bool Composer::separate()
{
  if (failed())
  {
    return false;
  }
  if (items_[depth_ - 1])
  {
    w_.write(static_cast<std::uint8_t>(','));
  }
  items_[depth_ - 1] = true;
  return !w_.failed();
}

// Opens the root (depth 0, once) or a member (`key` in an object) or element (nullptr in an array) container.
bool Composer::open(const char *key, bool array)
{
  if (failed())
  {
    return false;
  }
  if (depth_ == 0)
  {
    if (started_ || key != nullptr)
    {
      return fail();
    }
    started_ = true;
  }
  else
  {
    // A key belongs to an object, no key to an array.
    if (depth_ >= kMaxDepth || array_[depth_ - 1] == (key != nullptr) || !separate())
    {
      return fail();
    }
    if (key != nullptr)
    {
      write_string(w_, key);
      w_.write(static_cast<std::uint8_t>(':'));
    }
  }
  w_.write(static_cast<std::uint8_t>(array ? '[' : '{'));
  array_[depth_] = array;
  items_[depth_] = false;
  ++depth_;
  return !failed();
}

// Root object.
bool Composer::begin_object()
{
  return depth_ == 0 ? open(nullptr, false) : fail();
}

// Root array.
bool Composer::begin_array()
{
  return depth_ == 0 ? open(nullptr, true) : fail();
}

// The serialised object without its braces, after a comma when the open object already has members.
bool Composer::members(JsonObjectConst o)
{
  if (failed() || depth_ == 0 || array_[depth_ - 1] || o.isNull())
  {
    return fail();
  }
  if (o.size() == 0)
  {
    return true;
  }
  if (!separate())
  {
    return fail();
  }
  StripOuter strip(w_);
  serializeJson(o, strip);
  return !failed();
}

// Member container of the open object, or element container of the open array.
bool Composer::open_object(const char *key)
{
  return depth_ == 0 ? fail() : open(key, false);
}

// Member array of the open object, or element array of the open array.
bool Composer::open_array(const char *key)
{
  return depth_ == 0 ? fail() : open(key, true);
}

// One element of the open array.
bool Composer::element(JsonVariantConst v)
{
  if (failed() || depth_ == 0 || !array_[depth_ - 1])
  {
    return fail();
  }
  if (!separate())
  {
    return fail();
  }
  serializeJson(v, w_);
  return !failed();
}

// `"key":` and the serialised value, after a comma when the open object already has members.
bool Composer::member(const char *key, JsonVariantConst v)
{
  if (failed() || depth_ == 0 || array_[depth_ - 1] || key == nullptr)
  {
    return fail();
  }
  if (!separate())
  {
    return fail();
  }
  write_string(w_, key);
  w_.write(static_cast<std::uint8_t>(':'));
  serializeJson(v, w_);
  return !failed();
}

// The closing bracket or brace of the innermost container.
bool Composer::close()
{
  if (failed() || depth_ == 0)
  {
    return fail();
  }
  --depth_;
  w_.write(static_cast<std::uint8_t>(array_[depth_] ? ']' : '}'));
  return !failed();
}

// Every open container closed, innermost first.
bool Composer::finish()
{
  if (failed() || !started_)
  {
    return fail();
  }
  while (depth_ > 0)
  {
    if (!close())
    {
      return false;
    }
  }
  return true;
}

namespace
{
// JSON white space between tokens.
bool is_space(char c)
{
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
} // namespace

// Starts before the root object with no value seen.
RootScan::RootScan(const char *const *keys, std::size_t count)
    : keys_(keys), count_(count < kMaxWatch ? count : kMaxWatch)
{
}

// Feeds every byte to the state machine.
void RootScan::feed(const char *data, std::size_t n)
{
  for (std::size_t i = 0; i < n && state_ != State::Failed && state_ != State::Done; ++i)
  {
    step(data[i]);
  }
}

// Read state of watched key `i`.
bool RootScan::seen(std::size_t i) const
{
  return i < count_ && seen_[i];
}

// First byte of watched key `i`, '\0' while not seen.
char RootScan::first(std::size_t i) const
{
  return i < count_ ? first_[i] : '\0';
}

// Raw scalar text of watched key `i`, nullptr unless it is a complete short scalar.
const char *RootScan::scalar(std::size_t i) const
{
  return i < count_ && seen_[i] && scalar_ok_[i] ? scalar_[i] : nullptr;
}

// One byte in the current state; every state but the two ends has its own step.
void RootScan::step(char c)
{
  switch (state_)
  {
  case State::Start: expect(c, '{', State::KeyOrEnd); break;
  case State::KeyOrEnd: on_key_or_end(c); break;
  case State::Key: on_key(c); break;
  case State::Colon: expect(c, ':', State::Value); break;
  case State::Value: on_value(c); break;
  case State::Scalar: on_scalar(c); break;
  case State::String:
    if (string_ends(c))
    {
      state_ = State::Comma;
    }
    break;
  case State::Nested: on_nested(c); break;
  case State::Comma: on_comma(c); break;
  case State::Done:
  case State::Failed: break;
  }
}

// Between tokens: white space stays, `want` moves to `next`, anything else fails.
void RootScan::expect(char c, char want, State next)
{
  if (c == want)
  {
    state_ = next;
  }
  else if (!is_space(c))
  {
    state_ = State::Failed;
  }
}

// Before a key or the root '}': a quote starts the key.
void RootScan::on_key_or_end(char c)
{
  if (c == '"')
  {
    key_len_ = 0;
    key_over_ = false;
    escape_ = false;
    state_ = State::Key;
  }
  else if (!is_space(c))
  {
    state_ = c == '}' ? State::Done : State::Failed;
  }
}

// After a value: a comma leads to the next key, the root '}' ends the scan.
void RootScan::on_comma(char c)
{
  if (!is_space(c))
  {
    state_ = c == ',' ? State::KeyOrEnd : c == '}' ? State::Done : State::Failed;
  }
}

// Inside a root key: collects it (an escape or a key longer than kKeyMax never matches); at its closing quote picks
// the watched index it names.
void RootScan::on_key(char c)
{
  if (escape_)
  {
    escape_ = false;
    return;
  }
  if (c == '\\')
  {
    escape_ = true;
    key_over_ = true;
    return;
  }
  if (c != '"')
  {
    if (key_len_ < kKeyMax)
    {
      key_[key_len_++] = c;
    }
    else
    {
      key_over_ = true;
    }
    return;
  }
  key_[key_len_] = '\0';
  current_ = -1;
  for (std::size_t i = 0; i < count_ && !key_over_; ++i)
  {
    if (std::strcmp(key_, keys_[i]) == 0)
    {
      current_ = static_cast<int8_t>(i);
    }
  }
  state_ = State::Colon;
}

// First byte of a value: a container is seen at once, a string at its end, anything else is a scalar token.
void RootScan::on_value(char c)
{
  if (is_space(c))
  {
    return;
  }
  if (current_ >= 0)
  {
    // A repeated key starts over: its last value counts.
    seen_[current_] = false;
    scalar_ok_[current_] = false;
    first_[current_] = c;
  }
  if (c == '{' || c == '[')
  {
    depth_ = 1;
    in_string_ = false;
    escape_ = false;
    state_ = State::Nested;
    if (current_ >= 0)
    {
      seen_[current_] = true;
    }
    return;
  }
  if (c == '"')
  {
    escape_ = false;
    state_ = State::String;
    if (current_ >= 0)
    {
      seen_[current_] = true; // a string never has a scalar text
    }
    return;
  }
  token_len_ = 0;
  token_over_ = false;
  state_ = State::Scalar;
  on_scalar(c);
}

// Inside a scalar token: it ends at a comma, the root '}' or white space.
void RootScan::on_scalar(char c)
{
  if (c == ',')
  {
    end_scalar(State::KeyOrEnd);
  }
  else if (c == '}')
  {
    end_scalar(State::Done);
  }
  else if (is_space(c))
  {
    end_scalar(State::Comma);
  }
  else if (token_len_ < kScalarMax)
  {
    token_[token_len_++] = c;
  }
  else
  {
    token_over_ = true;
  }
}

// Records the finished token for a watched key (a token longer than kScalarMax has no text) and moves on.
void RootScan::end_scalar(State next)
{
  if (current_ >= 0)
  {
    token_[token_len_] = '\0';
    std::memcpy(scalar_[current_], token_, static_cast<std::size_t>(token_len_) + 1);
    scalar_ok_[current_] = !token_over_;
    seen_[current_] = true;
  }
  state_ = next;
}

// Inside a nested container: strings are skipped, brackets counted until the value closes.
void RootScan::on_nested(char c)
{
  if (in_string_)
  {
    in_string_ = !string_ends(c);
    return;
  }
  if (c == '"')
  {
    in_string_ = true;
    escape_ = false;
  }
  else if (c == '{' || c == '[')
  {
    ++depth_;
  }
  else if ((c == '}' || c == ']') && --depth_ == 0)
  {
    state_ = State::Comma;
  }
}

// A quote ends a string unless escaped; a backslash escapes the next byte.
bool RootScan::string_ends(char c)
{
  if (escape_)
  {
    escape_ = false;
    return false;
  }
  if (c == '\\')
  {
    escape_ = true;
    return false;
  }
  return c == '"';
}

} // namespace json_stream
