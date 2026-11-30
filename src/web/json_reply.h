#pragma once

// Streamed JSON reply of one HTTP request (Z-743).  The reply is written through a chunk buffer of
// cfg::kHttpChunkBytes (board limit): a reply that never fills it goes out as one plain response with Content-Length
// (as before 0.5.4), a longer one as a chunked response, a buffer at a time, so the whole reply text is never held.
// A handler fills the reply in sections: it writes values into doc() and calls put() (members of the open object) or
// put_element() (one element of the open array), and opens containers for long lists, so only one small document is
// alive at a time.  The bytes equal serializeJson() of one document with the same values in the same order
// (lib/web/json_stream, tested on the board's replies).
//
// Errors: no chunk buffer, a section document that ran out of memory (counted in json_overflow_count()) or a call
// that does not fit the open container: 500 with a fixed text while nothing was sent yet; abort(): the handler's own
// error reply while nothing was sent yet; after the first chunk the connection is dropped instead (finish() returns
// ESP_FAIL, the client sees a cut reply).  A client gone mid-reply ends the writing the same way.
//
// A capture reply (status push) goes through the same writes into its kept copy only, nothing is sent.
//
// Threads: the httpd task only (one reply per request, the request's own object).  Memory: the chunk buffer and the
// section document come from psram:: (internal RAM on a board without PSRAM); both are freed with the object.

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include <cstddef>

#include "core/psram.h"
#include "json_stream.h"

namespace web
{

class JsonReply
{
public:
  // A reply with HTTP `status` (200, 400, ...) to `req`; takes the chunk buffer.  `etag` (default nullptr = no-store)
  // makes the reply revalidated (set_json_headers()); it must outlive finish().  A failed reply (500) never carries it.
  JsonReply(httpd_req_t *req, int status, const char *etag = nullptr);
  // Tag of the capture constructor.
  struct Capture
  {
  };
  // A reply that sends nothing and keeps its text only, at most `cap` bytes (the WebSocket status push, ws_push.cpp):
  // the same section writes as an HTTP reply, then finish_capture() and take_copy().  `label` is a request that only
  // names the reply in the log lines of a failure (its uri); it is never sent to and must outlive the object.
  JsonReply(Capture, const httpd_req_t *label, std::size_t cap);
  JsonReply(const JsonReply &) = delete;
  JsonReply &operator=(const JsonReply &) = delete;

  // The section document the handler fills next (empty after every put).
  JsonDocument &doc()
  {
    return doc_;
  }
  // Writes the members of doc() into the open object (the root object on the first call) and empties doc(); an
  // untouched doc() writes nothing.
  void put();
  // Writes doc() as the next element of the open array and empties doc().
  void put_element();
  // Writes member `key` (a literal) of the open object with the whole document `value` (a document the caller built
  // with its own allocator, written without a copy into doc()).
  void put_member(const char *key, const JsonDocument &value);
  // Opens member `key` (a literal) of the open object as an array or object (the root object first when nothing is
  // open); `key` nullptr opens it as the next element of the open array.
  void open_array(const char *key);
  void open_object(const char *key);
  // Closes the innermost open container.
  void close();
  // Writes `whole` as the reply body (send_json()); its overflow is checked first.
  void document(const JsonDocument &whole);
  // Keeps a copy of the reply text of at most `cap` bytes (the /api/status reply cache, Z-726), in blocks of the
  // chunk size; a longer reply keeps no copy.  Call before the first write.
  void keep_copy(std::size_t cap);
  // Gives the reply up with an error: finish() then answers `status` with {"error": message} (send_error()) while
  // nothing was sent, else drops the connection.  `message` must outlive finish() (a literal).
  void abort(int status, const char *message);
  // Closes every open container and sends the rest (see the header comment); returns the result of the last send.
  esp_err_t finish();
  // After finish(): hands over the kept copy and its length; false when none was kept (no keep_copy(), too long, out
  // of memory or the reply failed).
  bool take_copy(psram::Array<char> &out, std::size_t &len);
  // Ends a capture reply: closes every open container and keeps the rest of the text; true when the whole text is
  // kept (take_copy() then hands it over), false after a failure (no memory, overflow, misuse, above its cap).
  bool finish_capture();

private:
  enum class Fail : std::uint8_t
  {
    None = 0,
    NoMemory,
    Overflow,
    Misuse,
    Aborted,
  };

  static bool sink(void *ctx, const char *data, std::size_t len);
  static bool capture_sink(void *ctx, const char *data, std::size_t len);
  void headers();
  void copy(const char *data, std::size_t len);
  bool usable(const JsonDocument &d);
  bool started();
  void check(bool ok);
  esp_err_t fail_reply();

  httpd_req_t *req_;
  int status_;
  const char *etag_;
  psram::Array<char> buf_;
  char spare_[1] = {};
  json_stream::ChunkWriter w_;
  json_stream::Composer c_;
  JsonDocument doc_;
  Fail fail_ = Fail::None;
  int abort_status_ = 500;
  const char *abort_message_ = nullptr;
  bool headers_ = false;
  bool finished_ = false;
  psram::Array<char> copy_;
  std::size_t copy_len_ = 0;
  std::size_t copy_size_ = 0;
  std::size_t copy_cap_ = 0;
  bool copy_lost_ = false;
};

} // namespace web
