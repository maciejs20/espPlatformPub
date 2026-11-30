#pragma once

// Streamed JSON replies of the web server (Z-743), pure logic for web/json_reply.cpp and web/http_util.cpp.
//
// A reply is written through a ChunkWriter: a caller-owned buffer of fixed size that hands every full buffer to a
// sink (the httpd chunk send in the firmware), so no reply is ever held whole.  The Composer writes one JSON value
// from many small ArduinoJson documents: the members of a document go into the open object without its braces, a
// document goes into the open array as one element, and containers are opened with a literal key.  The bytes equal
// serializeJson() of one document holding the same values in the same order (keys are escaped as ArduinoJson
// escapes them), so a reply built in sections reads exactly like the reply built whole.  array_element() finds one
// element of an array in stored JSON text, so a stored list is sent element by element without parsing it whole.
//
// RootScan reads chosen root members of JSON text that arrives in pieces (Z-772), so a request body can be judged by
// its first members while it streams in.
//
// Threads: no shared state; each object belongs to the task that writes the reply (the httpd task).
// Invariants: the sink is never called with zero bytes and never again after it returned false; a writer whose
// sink failed drops every further byte.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace json_stream
{

// Receives `len` (> 0) bytes of the reply; false = the receiver is gone, nothing more is sent.
using Sink = bool (*)(void *ctx, const char *data, std::size_t len);

// Bounded writer with the ArduinoJson writer interface (serializeJson(doc, writer)).
class ChunkWriter
{
public:
  // `buf` of `cap` bytes (at least 1) stays owned by the caller and must outlive the writer.
  ChunkWriter(char *buf, std::size_t cap, Sink sink, void *ctx);

  // Appends one byte, handing the buffer to the sink first when it is full; returns 1 (0 after a sink failure).
  std::size_t write(std::uint8_t c);
  // Appends `n` bytes the same way; returns `n` (0 after a sink failure).
  std::size_t write(const std::uint8_t *s, std::size_t n);
  // Hands the buffered bytes (if any) to the sink; false after a sink failure.
  bool flush();
  // Forgets the buffered bytes without sending them (the caller sent them another way or drops the reply).
  void discard();

  // The sink returned false once.
  bool failed() const
  {
    return failed_;
  }
  // Sink calls so far (0 = everything written is still in the buffer).
  std::size_t sends() const
  {
    return sends_;
  }
  // Bytes written so far, sent or buffered.
  std::size_t total() const
  {
    return total_;
  }
  // Buffered bytes not yet handed to the sink.
  const char *data() const
  {
    return buf_;
  }
  std::size_t pending() const
  {
    return len_;
  }

private:
  char *buf_;
  std::size_t cap_;
  std::size_t len_ = 0;
  std::size_t total_ = 0;
  std::size_t sends_ = 0;
  Sink sink_;
  void *ctx_;
  bool failed_ = false;
};

// Writes `key` as a JSON string with the escapes of ArduinoJson's serializer (\" \\ \b \f \n \r \t; every other
// byte as it is).
void write_string(ChunkWriter &w, const char *key);

// One JSON value written in parts.  Every call returns false once the composer failed: a call that does not fit the
// open container (a member outside an object, an element outside an array, a close with nothing open, more than
// kMaxDepth levels, a second root) or a sink failure; nothing is written after that.
class Composer
{
public:
  static constexpr std::size_t kMaxDepth = 8;

  explicit Composer(ChunkWriter &w);

  // Opens the root object or the root array (once).
  bool begin_object();
  bool begin_array();
  // Writes the members of `o` into the open object, in their order and without the braces; an empty `o` writes
  // nothing.
  bool members(JsonObjectConst o);
  // Opens an object or array as member `key` of the open object; `key` nullptr opens it as the next element of the
  // open array.
  bool open_object(const char *key);
  bool open_array(const char *key);
  // Writes `v` as the next element of the open array.
  bool element(JsonVariantConst v);
  // Writes member `key` of the open object with `v` as its value (a whole document under one key, without copying
  // it into another document first).
  bool member(const char *key, JsonVariantConst v);
  // Closes the innermost open container.
  bool close();
  // Closes every open container; false when nothing was opened or the composer failed.
  bool finish();

  bool failed() const
  {
    return failed_ || w_.failed();
  }
  // Open containers.
  std::size_t depth() const
  {
    return depth_;
  }

private:
  bool open(const char *key, bool array);
  bool separate();
  bool fail();

  ChunkWriter &w_;
  bool array_[kMaxDepth] = {};
  bool items_[kMaxDepth] = {};
  std::size_t depth_ = 0;
  bool started_ = false;
  bool failed_ = false;
};

// Result of array_element().
enum class ElementFind : std::uint8_t
{
  Found = 0, // [begin, end) is the element
  End,       // the array has no element of that index
  NoArray,   // the text is not an object with member `key` holding an array, or it is malformed before the element
};

// Finds element `index` of the array held by member `key` of the root object of JSON text `text` (`len` bytes, no
// NUL needed) without parsing it: strings (with their escapes) and nested containers are skipped by brackets.  Only
// the root members are searched; `key` is compared byte for byte with the raw key text.  The element span then
// parses on its own with deserializeJson(); the caller holds the text unchanged meanwhile.
ElementFind array_element(const char *text, std::size_t len, const char *key, std::size_t index, std::size_t &begin,
                          std::size_t &end);

// Result of member_span().
enum class MemberFind : std::uint8_t
{
  Found = 0, // [begin, end) is the value
  Missing,   // the root object has no member `key`
  Malformed, // the text is not a JSON object, or it is malformed before the member
};

// Finds the value of member `key` of the root object of JSON text `text` (`len` bytes) like array_element().
MemberFind member_span(const char *text, std::size_t len, const char *key, std::size_t &begin, std::size_t &end);

// Incremental scan of the root object of JSON text fed in pieces (Z-772: PUT /api/clu/devices reads `schema` and
// `rev` while the body streams in).  For each watched root key it records the first byte of the value and, for a
// number, true, false or null of at most kScalarMax bytes, the raw text.  Only root members are matched; strings
// (with their escapes) and nested containers are skipped by quotes and brackets; a key is compared byte for byte with
// the raw key text (a key with an escape never matches).  A key given twice keeps its last value.  The scan does not
// validate the text (the parser does): text that is not an object stops it (failed()).
class RootScan
{
public:
  static constexpr std::size_t kMaxWatch = 4;
  static constexpr std::size_t kKeyMax = 15;
  static constexpr std::size_t kScalarMax = 23;

  // Watches the first `count` (at most kMaxWatch) NUL-terminated root keys of `keys`; the array outlives the scan.
  RootScan(const char *const *keys, std::size_t count);

  // Scans the next `n` bytes of the text.
  void feed(const char *data, std::size_t n);

  // The value of watched key `i` is read: a scalar to its end, a string or container from its first byte on.
  bool seen(std::size_t i) const;
  // First byte of the value of watched key `i` ('[', '{', '"', 'n', a digit …); '\0' while not seen.
  char first(std::size_t i) const;
  // Raw text of the value of watched key `i` when it is a complete number, true, false or null of at most kScalarMax
  // bytes; nullptr otherwise (not seen yet, a string, a container, longer).
  const char *scalar(std::size_t i) const;
  // The root closed.
  bool done() const
  {
    return state_ == State::Done;
  }
  // The text is not a JSON object (the scan stopped).
  bool failed() const
  {
    return state_ == State::Failed;
  }

private:
  enum class State : std::uint8_t
  {
    Start,    // before the root '{'
    KeyOrEnd, // before a key or the root '}'
    Key,      // inside a root key
    Colon,    // after a key
    Value,    // before a value
    Scalar,   // inside a number, true, false or null
    String,   // inside a string value
    Nested,   // inside an object or array value
    Comma,    // after a value
    Done,
    Failed,
  };

  void step(char c);
  void expect(char c, char want, State next);
  void on_key_or_end(char c);
  void on_comma(char c);
  void on_key(char c);
  void on_value(char c);
  void on_scalar(char c);
  void on_nested(char c);
  // Ends a scalar value: records it for a watched key, then goes to `next`.
  void end_scalar(State next);
  // Whether `c` ends a string at the current escape state (and updates it).
  bool string_ends(char c);

  const char *const *keys_;
  std::size_t count_;
  State state_ = State::Start;
  char key_[kKeyMax + 1] = {};
  std::uint8_t key_len_ = 0;
  bool key_over_ = false;
  bool escape_ = false;
  bool in_string_ = false;
  std::uint16_t depth_ = 0;
  int8_t current_ = -1; // watched index of the value being read, -1 = not watched
  char token_[kScalarMax + 1] = {};
  std::uint8_t token_len_ = 0;
  bool token_over_ = false;
  bool seen_[kMaxWatch] = {};
  char first_[kMaxWatch] = {};
  bool scalar_ok_[kMaxWatch] = {};
  char scalar_[kMaxWatch][kScalarMax + 1] = {};
};

} // namespace json_stream
