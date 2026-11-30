// Transaction tracker of the TF-Bus analysis: request/reply pairing and bus errors (see tfbus_txn.h).

#include "tfbus_txn.h"

#include <cstring>

#include "tfbus_facts.h"

namespace diag_tfbus_analysis
{

namespace
{

namespace link = ::diag_tfbus_analysis::tf;

// Distance from `from` to `to`, 0 when `to` is earlier, capped to 32 bits.
uint32_t span_us(uint64_t from, uint64_t to)
{
  if (to <= from)
  {
    return 0;
  }
  const uint64_t d = to - from;
  return d > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(d);
}

// Error kind of a damaged part; garbage while a broadcast is open is a collision.
ErrorKind damage_kind(PartKind kind, bool broadcast_open)
{
  switch (kind)
  {
  case PartKind::BadXor: return ErrorKind::BadXor;
  case PartKind::Truncated: return ErrorKind::Truncated;
  case PartKind::Garbage:
  case PartKind::Frame: break;
  }
  return broadcast_open ? ErrorKind::Collision : ErrorKind::Garbage;
}

} // namespace

// Every field back to its start value.
void Tracker::reset()
{
  open_ = Open{};
  last_len_ = 0;
  last_answered_ = false;
  last_expected_ = false;
  last_end_us_ = 0;
  retries_ = 0;
  modules_.reset();
}

// Frames by direction; every other part is damage.
void Tracker::part(const Part &p, TrackerSink &sink)
{
  if (p.kind != PartKind::Frame)
  {
    on_damage(p, sink);
    return;
  }
  if (is_reply(p.bytes, p.len))
  {
    on_reply(p, sink);
    return;
  }
  if (is_module_broadcast(p.bytes, p.len))
  {
    // A module's DL event: a transaction of its own without a reply; the open request is not touched.
    Transaction t;
    t.req = p.bytes;
    t.req_len = p.len;
    t.req_end_us = p.end_us;
    sink.transaction(t);
    return;
  }
  on_request(p, sink);
}

// The line error marks the open request damaged, so it is not also reported as missing.
void Tracker::line_error(ErrorKind kind, uint64_t t_us, const uint8_t *bytes, uint8_t len, TrackerSink &sink)
{
  report(kind, 0, t_us, bytes, len, sink);
  open_.damaged = open_.damaged || open_.active;
}

// The window of the open request ended.
void Tracker::poll(uint64_t now_us, TrackerSink &sink)
{
  if (open_.active && now_us >= deadline_us())
  {
    close(deadline_us(), sink);
  }
}

// The window check, then whatever is still open.
void Tracker::flush(uint64_t now_us, TrackerSink &sink)
{
  poll(now_us, sink);
  if (open_.active)
  {
    // Still inside its window: closed without a MissingReply (the capture ended, not the window).
    open_.damaged = true;
    close(now_us, sink);
  }
}

// Request end plus its window.
uint64_t Tracker::deadline_us() const
{
  return open_.active ? open_.req_end_us + reply_window_us(open_.req, open_.req_len) : 0;
}

// The previous request is closed first (at the earlier of its window end and this start), then the retry check.
void Tracker::on_request(const Part &p, TrackerSink &sink)
{
  if (open_.active)
  {
    const uint64_t end = deadline_us();
    close(p.start_us < end ? p.start_us : end, sink);
  }
  const bool same = last_len_ == p.len && std::memcmp(last_req_, p.bytes, p.len) == 0;
  if (same && last_expected_ && !last_answered_)
  {
    retries_ = static_cast<uint8_t>(retries_ < UINT8_MAX ? retries_ + 1u : retries_);
    report(ErrorKind::Retry, retries_, p.start_us, p.bytes, p.len, sink);
  }
  else
  {
    retries_ = 0;
  }
  modules_.note_request(p.bytes, p.len);
  open_request(p);
}

// Window first: a reply after it closes the request; then first reply, broadcast answers, extra replies.
void Tracker::on_reply(const Part &p, TrackerSink &sink)
{
  if (open_.active && p.start_us >= deadline_us())
  {
    close(deadline_us(), sink);
  }
  if (!open_.active)
  {
    const bool late = last_len_ != 0 && last_expected_ && !last_answered_;
    report(late ? ErrorKind::LateReply : ErrorKind::OrphanReply, late ? last_req_[2] : 0, p.start_us, p.bytes, p.len,
           sink);
    last_answered_ = last_answered_ || late;
    return;
  }
  if (open_.replies == 0)
  {
    attach_first(p, sink);
    return;
  }
  if (open_.req[1] == link::kBroadcast)
  {
    // Another module answered the broadcast: its own transaction with the same request.
    Open again = open_;
    close(p.start_us, sink);
    open_ = again;
    open_.replies = 0;
    open_.damaged = false;
    open_.active = true;
    attach_first(p, sink);
    return;
  }
  open_.replies = static_cast<uint8_t>(open_.replies < UINT8_MAX ? open_.replies + 1u : open_.replies);
  if (!is_record_code(open_.req[2]))
  {
    report(ErrorKind::ExtraReply, open_.req[2], p.start_us, p.bytes, p.len, sink);
  }
  check_reply(p, sink);
}

// Damage is an error; it marks the open request.
void Tracker::on_damage(const Part &p, TrackerSink &sink)
{
  const bool broadcast = open_.active && open_.req[1] == link::kBroadcast;
  report(damage_kind(p.kind, broadcast), 0, p.start_us, p.bytes, p.len, sink);
  open_.damaged = open_.damaged || open_.active;
}

// A fresh open request.
void Tracker::open_request(const Part &p)
{
  open_ = Open{};
  std::memcpy(open_.req, p.bytes, p.len);
  open_.req_len = p.len;
  open_.req_end_us = p.end_us;
  open_.active = true;
}

// Copies the reply, its latency and pause, then checks it and learns from a SEEK reply.
void Tracker::attach_first(const Part &p, TrackerSink &sink)
{
  std::memcpy(open_.rep, p.bytes, p.len);
  open_.rep_len = p.len;
  open_.replies = 1;
  // Without an idle line before the reply its bytes and the request's share one UART chunk: the gap is below the
  // receive time-out and the chunk's byte times cannot show it (they assume back-to-back bytes).
  open_.latency_bounded = !p.after_idle;
  open_.latency_us = open_.latency_bounded ? 0u : span_us(open_.req_end_us, p.start_us);
  open_.pause_us = p.pause_us;
  modules_.note_reply(open_.req, open_.req_len, p.bytes, p.len, p.start_us);
  check_reply(p, sink);
}

// Layout first, then what the module reports.
void Tracker::check_reply(const Part &p, TrackerSink &sink)
{
  const uint8_t code = open_.req[2];
  if (!reply_shape_ok(code, p.bytes, p.len))
  {
    report(ErrorKind::BadLength, code, p.start_us, p.bytes, p.len, sink);
  }
  ModuleError errs[kMaxModuleErrors];
  const std::size_t n = module_errors(code, p.bytes, p.len, errs);
  for (std::size_t i = 0; i < n; ++i)
  {
    report(errs[i].kind, errs[i].detail, p.start_us, p.bytes, p.len, sink);
  }
}

// Hands the transaction over and keeps the request as the previous one.
void Tracker::close(uint64_t t_us, TrackerSink &sink)
{
  const bool expected = expects_reply(open_.req, open_.req_len);
  if (expected && open_.replies == 0 && !open_.damaged)
  {
    report(ErrorKind::MissingReply, open_.req[2], t_us, nullptr, 0, sink);
  }
  Transaction t;
  t.req = open_.req;
  t.req_len = open_.req_len;
  t.rep = open_.rep;
  t.rep_len = open_.rep_len;
  t.replies = open_.replies;
  t.damaged = open_.damaged && open_.replies == 0;
  t.module = open_.req[1] == link::kBroadcast ? 0 : modules_.at(open_.req[1]).hw;
  t.req_end_us = open_.req_end_us;
  t.latency_us = open_.latency_us;
  t.latency_bounded = open_.latency_bounded;
  t.pause_us = open_.pause_us;
  open_.active = false;
  std::memcpy(last_req_, open_.req, open_.req_len);
  last_len_ = open_.req_len;
  last_answered_ = open_.replies != 0;
  last_expected_ = expected;
  last_end_us_ = open_.req_end_us;
  sink.transaction(t);
}

// The open request is the context; without one the previous request.
void Tracker::report(ErrorKind kind, uint8_t detail, uint64_t t_us, const uint8_t *bytes, uint8_t len,
                     TrackerSink &sink)
{
  ErrorEvent e;
  e.kind = kind;
  e.detail = detail;
  e.t_us = t_us;
  e.bytes = bytes;
  e.len = len;
  if (open_.active)
  {
    e.req = open_.req;
    e.req_len = open_.req_len;
    e.req_end_us = open_.req_end_us;
  }
  else if (last_len_ != 0)
  {
    e.req = last_req_;
    e.req_len = last_len_;
    e.req_end_us = last_end_us_;
  }
  // The module of the context request (an addressed one): counted for it and named in the error.
  modules_.note_error(kind, e.req, e.req_len);
  e.addr = ModuleTable::request_address(e.req, e.req_len);
  e.hw = modules_.at(e.addr).hw;
  e.family = static_cast<uint8_t>(modules_.at(e.addr).family);
  sink.error(e);
}

} // namespace diag_tfbus_analysis
