// Streamed JSON reply of one HTTP request (json_reply.h, Z-743): the chunk sink with the response headers, the
// section writes through lib/web/json_stream, the error replies and the optional copy for the /api/status cache; and
// the capture reply of the status push, which only keeps the copy.
// httpd task only.

#include "web/json_reply.h"

#include <atomic>
#include <cstring>
#include <utility>

#include "app/app_config.h"
#include "core/log.h"
#include "web/http_util.h"

namespace web
{
namespace
{

constexpr const char *kTag = "http";
// Replies refused or cut because a document overflowed (json_overflow_count()); internal RAM, relaxed counter.
std::atomic<uint32_t> s_json_overflow{0};
// Fixed replies of the error paths: no document of their own, which could run out of memory again.
constexpr const char *kOverflowText = "{\"error\":\"za mało pamięci na odpowiedź\"}";
constexpr const char *kNoMemoryText = "{\"error\":\"out of memory\"}";

} // namespace

// Responses refused or cut since start because their document overflowed.
uint32_t json_overflow_count()
{
  return s_json_overflow.load(std::memory_order_relaxed);
}

// The chunk buffer first: without it the reply fails at once (the writer then points at a spare byte it never
// uses, every write path checks fail_ first).
JsonReply::JsonReply(httpd_req_t *req, int status, const char *etag)
    : req_(req), status_(status), etag_(etag), buf_(psram::make_array<char>(cfg::kHttpChunkBytes)),
      w_(buf_ ? buf_.get() : spare_, buf_ ? cfg::kHttpChunkBytes : sizeof spare_, &JsonReply::sink, this), c_(w_),
      doc_(psram::json())
{
  if (!buf_)
  {
    fail_ = Fail::NoMemory;
  }
}

// A capture reply: the chunk buffer like an HTTP reply, its sink keeps the text instead of sending it; `label` only
// names it in the failure logs.
JsonReply::JsonReply(Capture, const httpd_req_t *label, std::size_t cap)
    : req_(const_cast<httpd_req_t *>(label)), status_(200), etag_(nullptr),
      buf_(psram::make_array<char>(cfg::kHttpChunkBytes)),
      w_(buf_ ? buf_.get() : spare_, buf_ ? cfg::kHttpChunkBytes : sizeof spare_, &JsonReply::capture_sink, this),
      c_(w_), doc_(psram::json()), copy_cap_(cap)
{
  if (!buf_)
  {
    fail_ = Fail::NoMemory;
  }
}

// The headers of every JSON reply (set_json_headers, with the ETag when given), set once before the first byte goes
// out.
void JsonReply::headers()
{
  if (headers_)
  {
    return;
  }
  headers_ = true;
  set_json_headers(req_, status_, etag_);
}

// Appends to the kept copy, growing it by whole chunks up to its cap; a reply that does not fit (or no memory)
// keeps no copy.
void JsonReply::copy(const char *data, std::size_t len)
{
  if (copy_cap_ == 0 || copy_lost_)
  {
    return;
  }
  if (copy_len_ + len + 1 > copy_cap_)
  {
    copy_lost_ = true;
    copy_.reset();
    return;
  }
  if (copy_len_ + len + 1 > copy_size_)
  {
    std::size_t size = copy_size_ + cfg::kHttpChunkBytes;
    size = size < copy_len_ + len + 1 ? copy_len_ + len + 1 : size;
    size = size > copy_cap_ ? copy_cap_ : size;
    void *grown = psram::reallocate(copy_.get(), size);
    if (grown == nullptr)
    {
      copy_lost_ = true;
      copy_.reset();
      return;
    }
    (void)copy_.release();
    copy_.reset(static_cast<char *>(grown));
    copy_size_ = size;
  }
  std::memcpy(copy_.get() + copy_len_, data, len);
  copy_len_ += len;
  copy_[copy_len_] = '\0';
}

// One full chunk buffer: the headers before the first chunk, the copy, then the chunk send; the free RAM is sampled
// before and after it for the route's peak (lwIP holds the data until the client acknowledges it).
bool JsonReply::sink(void *ctx, const char *data, std::size_t len)
{
  JsonReply &r = *static_cast<JsonReply *>(ctx);
  r.headers();
  r.copy(data, len);
  note_reply_free();
  const esp_err_t err = httpd_resp_send_chunk(r.req_, data, static_cast<ssize_t>(len));
  note_reply_free();
  return err == ESP_OK;
}

// One full chunk buffer of a capture reply into the kept copy; false (the writer stops) once the text is above its
// cap or the copy could not grow.
bool JsonReply::capture_sink(void *ctx, const char *data, std::size_t len)
{
  JsonReply &r = *static_cast<JsonReply *>(ctx);
  r.copy(data, len);
  return !r.copy_lost_;
}

// A document that ran out of memory lacks fields without any other sign, so it fails the reply (counted, logged);
// true while the reply may go on with `d`.
bool JsonReply::usable(const JsonDocument &d)
{
  if (fail_ != Fail::None)
  {
    return false;
  }
  if (d.overflowed())
  {
    fail_ = Fail::Overflow;
    s_json_overflow.fetch_add(1, std::memory_order_relaxed);
    LOGW(kTag, "json overflow (out of memory) in %s", req_->uri);
    return false;
  }
  return true;
}

// The root object opens on the first write when the handler did not open a container itself.
bool JsonReply::started()
{
  if (fail_ != Fail::None)
  {
    return false;
  }
  if (c_.depth() == 0)
  {
    check(c_.begin_object());
  }
  return fail_ == Fail::None;
}

// A composer call that failed while the writer still works is a call that does not fit the open container.
void JsonReply::check(bool ok)
{
  if (ok || fail_ != Fail::None)
  {
    return;
  }
  if (!w_.failed())
  {
    fail_ = Fail::Misuse;
    LOGE(kTag, "json reply misuse in %s", req_->uri);
  }
}

// Members of the section document into the open object; the free RAM is sampled while the document is alive.  A
// section the handler left empty (a fill that had nothing to add) writes nothing.
void JsonReply::put()
{
  if (doc_.isNull())
  {
    return;
  }
  if (usable(doc_) && started())
  {
    note_reply_free();
    check(c_.members(doc_.as<JsonObjectConst>()));
  }
  doc_.clear();
}

// The section document as one element of the open array.
void JsonReply::put_element()
{
  if (usable(doc_))
  {
    note_reply_free();
    check(c_.element(doc_.as<JsonVariantConst>()));
  }
  doc_.clear();
}

// A whole document as member of the open object; its overflow fails the reply like a section's.
void JsonReply::put_member(const char *key, const JsonDocument &value)
{
  if (usable(value) && started())
  {
    note_reply_free();
    check(c_.member(key, value.as<JsonVariantConst>()));
  }
}

// Member (or element) array of the open container.
void JsonReply::open_array(const char *key)
{
  if (started())
  {
    check(c_.open_array(key));
  }
}

// Member (or element) object of the open container.
void JsonReply::open_object(const char *key)
{
  if (started())
  {
    check(c_.open_object(key));
  }
}

// Innermost container closed.
void JsonReply::close()
{
  if (fail_ == Fail::None)
  {
    check(c_.close());
  }
}

// A whole document as the body: its overflow fails the reply before anything is written.
void JsonReply::document(const JsonDocument &whole)
{
  if (!usable(whole))
  {
    return;
  }
  note_reply_free();
  serializeJson(whole, w_);
  finished_ = true;
}

// The handler's error; the first failure stays.
void JsonReply::abort(int status, const char *message)
{
  if (fail_ != Fail::None)
  {
    return;
  }
  fail_ = Fail::Aborted;
  abort_status_ = status;
  abort_message_ = message;
}

// Copy cap of the reply; 0 keeps none.
void JsonReply::keep_copy(std::size_t cap)
{
  copy_cap_ = cap;
}

// The handler's error or the fixed 500 replies while nothing was sent; afterwards the connection is dropped (ESP_FAIL
// makes httpd close it).
esp_err_t JsonReply::fail_reply()
{
  copy_.reset();
  copy_lost_ = true;
  if (w_.sends() > 0 || w_.failed())
  {
    LOGW(kTag, "reply of %s cut after %u B", req_->uri, static_cast<unsigned>(w_.total()));
    return ESP_FAIL;
  }
  w_.discard();
  if (fail_ == Fail::Aborted)
  {
    return send_error(req_, abort_status_, abort_message_);
  }
  set_json_headers(req_, 500);
  return httpd_resp_send(req_, fail_ == Fail::NoMemory ? kNoMemoryText : kOverflowText, HTTPD_RESP_USE_STRLEN);
}

// The open containers closed, then one plain response when nothing was sent yet, else the last chunk and the end of
// the chunked body.
esp_err_t JsonReply::finish()
{
  if (fail_ == Fail::None && !finished_)
  {
    // A reply without any write is the empty object.
    if (w_.total() == 0)
    {
      check(c_.begin_object());
    }
    check(c_.finish());
  }
  if (fail_ != Fail::None || w_.failed())
  {
    return fail_reply();
  }
  note_reply_free();
  if (w_.sends() == 0)
  {
    headers();
    copy(w_.data(), w_.pending());
    const esp_err_t err = httpd_resp_send(req_, w_.data(), static_cast<ssize_t>(w_.pending()));
    note_reply_free();
    w_.discard();
    return err;
  }
  if (!w_.flush())
  {
    return fail_reply();
  }
  return httpd_resp_send_chunk(req_, nullptr, 0);
}

// The open containers closed and the buffered rest kept; a failure drops the copy.
bool JsonReply::finish_capture()
{
  if (fail_ == Fail::None && !finished_)
  {
    // A reply without any write is the empty object.
    if (w_.total() == 0)
    {
      check(c_.begin_object());
    }
    check(c_.finish());
  }
  if (fail_ != Fail::None || !w_.flush() || copy_lost_)
  {
    copy_.reset();
    copy_lost_ = true;
    return false;
  }
  return copy_ != nullptr;
}

// The copy is complete only after a reply that did not fail.
bool JsonReply::take_copy(psram::Array<char> &out, std::size_t &len)
{
  if (copy_cap_ == 0 || copy_lost_ || !copy_ || fail_ != Fail::None || w_.failed())
  {
    return false;
  }
  out = std::move(copy_);
  len = copy_len_;
  return true;
}

} // namespace web
