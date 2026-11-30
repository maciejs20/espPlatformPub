#pragma once

// Incremental reader of the startupPortal HTTP answer (hardware-free, R02-03): the portal task reads the socket itself
// with its own deadline and watchdog feed and hands every received piece to this reader, so a peer that drips bytes
// or sends an endless header can no longer keep a blocking SDK call running.  It parses the status line
// "HTTP/1.x NNN ...", the header lines (split across any feed boundary; CRLF or a bare LF end a line), a
// case-insensitive Content-Length and Transfer-Encoding: chunked, and copies the body into a caller buffer.
// startupPortal always sends Content-Length (src/web/server.js sendJson); a chunked answer keeps its status with an
// empty body.
//
// Threads: one owner per object (the portal task); no heap, a few dozen bytes of state.

#include <cstddef>
#include <cstdint>

namespace portal_reg
{

// Result of feeding the reader.
enum class AnswerState : uint8_t
{
  NeedMore, // header or body not complete yet
  Done,     // status known, body complete (Content-Length reached, chunked, or peer close via finish())
  Bad,      // malformed status line, header over kHeaderMax, or header incomplete at finish()
};

// Reader of one HTTP/1.x answer.  Transitions:
//   Header -- complete status line and header, no body expected  --> Done
//   Header -- complete header, Content-Length > 0 or no length   --> Body
//   Header -- bad status line or more than kHeaderMax bytes       --> Bad
//   Body   -- Content-Length bytes received                       --> Done
//   Header -- finish() --> Bad;  Body -- finish() --> Done
//   Done / Bad: every further call returns the same state.
class HttpAnswerReader
{
public:
  // Longest accepted header (status line up to and including the empty line ending the header).
  static constexpr std::size_t kHeaderMax = 1024;

  // `answer` receives at most `cap - 1` body bytes, always NUL-terminated (cap 0: body discarded).
  HttpAnswerReader(char *answer, std::size_t cap);
  // Takes the next `len` received bytes; returns the state after them.
  AnswerState feed(const char *data, std::size_t len);
  // The peer closed the connection: the body ends here.  Returns the final state.
  AnswerState finish();
  // HTTP status of the status line (0 until it was read).
  uint16_t status() const;
  // Body bytes kept in the caller buffer.
  std::size_t body_len() const;

private:
  // Bytes of a header line kept for parsing ("Transfer-Encoding: chunked" and a 10-digit length fit).
  static constexpr std::size_t kLineKeep = 48;

  AnswerState header_byte(char ch);
  AnswerState end_of_line();
  AnswerState header_field(std::size_t len);
  AnswerState end_of_header();
  void body_bytes(const char *data, std::size_t len);

  char *answer_;
  std::size_t cap_;
  std::size_t kept_ = 0;
  std::size_t header_bytes_ = 0;
  uint32_t content_length_ = 0;
  uint32_t body_seen_ = 0;
  char line_[kLineKeep] = {};
  uint8_t line_len_ = 0;
  uint16_t status_ = 0;
  bool status_read_ = false;
  bool has_length_ = false;
  bool chunked_ = false;
  bool in_body_ = false;
  AnswerState state_ = AnswerState::NeedMore;
};

} // namespace portal_reg
