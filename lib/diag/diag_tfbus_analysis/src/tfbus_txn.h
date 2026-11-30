#pragma once

// Transaction tracker of the TF-Bus analysis: pairs every master request with the reply it got and reports the bus
// errors of the request/reply flow and the errors the modules report.
//
// Rules (the CLU keeps one request in flight, as the 24-module bus capture of 2026-10-23 shows; time-outs in
// tfbus_proto.h):
//   - a request is open until the next master frame or until its reply window (kReplyTimeoutUs, SEEK
//     kSeekCollectUs) has passed; the first valid reply in the window belongs to it;
//   - MissingReply: a request that expects a reply (expects_reply) got neither a reply nor a damaged part in its
//     window, or before the next request; LateReply: a reply after the window of a request that got none;
//     OrphanReply: any other reply without an open request;
//   - Retry: a request equal byte for byte to the previous one, which got no valid reply (detail = retry number);
//   - ExtraReply: a further reply to an addressed request that is no record frame (a record frame may get one reply
//     per record, IO8 / NACK + ACK, tfbus2-protocol.md §2.3, analog-din.md:92); a further reply to a broadcast starts
//     a transaction of its own with the same request (SEEK, FORCEASK, SETLOCADDR answers of several modules);
//   - BadLength: a reply whose kind or length does not fit the request (reply_shape_ok); module errors
//     (module_errors: NACK, 1-Wire and DALI state records) for every reply;
//   - damaged parts (bad XOR, truncated, garbage) and line errors are errors with the open request as context; garbage
//     while a broadcast is open is a Collision; a damaged part marks the open request, so it gets no MissingReply;
//   - the module of every request, reply and error is kept in the module table (tfbus_modules.h: type learned from
//     SEEK + SETLOCADDR or inferred from the frames, counts per address); every error carries the address, hwType and
//     family of its context request.
//
// Value class, no heap (≈ 10 KB with the module table), owned by the receive task.  Pure logic, tested in
// test/native/diag/test_tfbus_analysis.

#include <cstddef>
#include <cstdint>

#include "tfbus_events.h"
#include "tfbus_modules.h"
#include "tfbus_proto.h"

namespace diag_tfbus_analysis
{

// Receiver of the tracker's transactions and errors; their byte pointers are valid only during the call.
class TrackerSink
{
public:
  // A closed transaction.
  virtual void transaction(const Transaction &t) = 0;
  // A bus error with its context.
  virtual void error(const ErrorEvent &e) = 0;

protected:
  ~TrackerSink() = default;
};

// Request/reply pairing (see the file comment).
class Tracker
{
public:
  // Forgets the open request, the previous request and the learned module types.
  void reset();

  // Takes one part of the splitter.
  void part(const Part &p, TrackerSink &sink);

  // A UART line error of kind `kind` at `t_us` with the bytes held at that moment (`bytes`, `len`).
  void line_error(ErrorKind kind, uint64_t t_us, const uint8_t *bytes, uint8_t len, TrackerSink &sink);

  // Closes the open request when its reply window ended before `now_us` (the caller passes no time beyond the
  // oldest byte still held by the splitter).
  void poll(uint64_t now_us, TrackerSink &sink);

  // End of the capture at `now_us`: the window check of poll(), then the open request is closed.
  void flush(uint64_t now_us, TrackerSink &sink);

  // Seeds the module table (ModuleTable::seed); false for an address outside 1..254.
  bool seed_module(uint8_t addr, uint32_t sn, uint8_t hw) { return modules_.seed(addr, sn, hw); }

  // Zeroes the module counts and keeps the module identities (ModuleTable::reset_counts).
  void reset_module_counts() { modules_.reset_counts(); }

  // End of the open request's reply window; 0 when none is open.
  uint64_t deadline_us() const;

  // hwType learned for bus address `addr`; 0 when unknown.
  uint8_t module_of(uint8_t addr) const { return modules_.at(addr).hw; }

  // The module table.
  const ModuleTable &modules() const { return modules_; }

private:
  // The request being answered.
  struct Open
  {
    uint8_t req[kMaxFrame] = {};
    uint8_t req_len = 0;
    uint8_t rep[kMaxFrame] = {};
    uint8_t rep_len = 0;
    uint8_t replies = 0;
    bool damaged = false;
    bool active = false;
    uint64_t req_end_us = 0;
    uint32_t latency_us = UINT32_MAX;
    bool latency_bounded = false;
    uint32_t pause_us = 0;
  };

  // A master request part.
  void on_request(const Part &p, TrackerSink &sink);
  // A module reply part.
  void on_reply(const Part &p, TrackerSink &sink);
  // A damaged part (bad XOR, truncated, garbage).
  void on_damage(const Part &p, TrackerSink &sink);
  // Opens request `p`.
  void open_request(const Part &p);
  // Makes reply `p` the first reply of the open request; checks it and learns from it.
  void attach_first(const Part &p, TrackerSink &sink);
  // Shape and module error checks of reply `p` to the open request.
  void check_reply(const Part &p, TrackerSink &sink);
  // Closes the open request at `t_us` (MissingReply when it expected a reply and got nothing) and hands it over.
  void close(uint64_t t_us, TrackerSink &sink);
  // Reports error `kind` with `detail` at `t_us` and bytes `bytes`/`len`; context = the open or previous request.
  void report(ErrorKind kind, uint8_t detail, uint64_t t_us, const uint8_t *bytes, uint8_t len, TrackerSink &sink);

  Open open_;
  uint8_t last_req_[kMaxFrame] = {}; // previous request (closed)
  uint8_t last_len_ = 0;
  bool last_answered_ = false;       // it got a valid reply
  bool last_expected_ = false;       // it expected one
  uint64_t last_end_us_ = 0;
  uint8_t retries_ = 0;              // retries of the same request in a row
  ModuleTable modules_;
};

} // namespace diag_tfbus_analysis
