#pragma once

// Bus analysis pipeline of the TF-Bus: UART chunks -> frame splitter (tfbus_split.h) -> transaction tracker
// (tfbus_txn.h) -> error log (tfbus_errlog.h), the run totals, and the observers that receive every part,
// transaction and error (a product's capture file and catalogue, a monitor's statistics).  The receive task only reads
// the UART and feeds the chunks in.
//
// Time order: the tracker's reply windows are checked only up to the oldest byte the splitter still holds, so a reply
// held in the splitter (a frame with a pause inside) is never reported missing before it is complete; and while the
// UART still holds unread input (the caller's `line_quiet` false) only up to the end of the last byte taken, so a
// reply that is in the driver but not yet read is never reported missing when the receive task ran late.
//
// Value class over the caller's error log (PSRAM in the firmware); owned by the receive task, which holds the lock
// that also guards the log and the observers' data for their readers.  Pure logic, tested in
// test/native/diag/test_tfbus_analysis.

#include <cstddef>
#include <cstdint>

#include "tfbus_errlog.h"
#include "tfbus_events.h"
#include "tfbus_line.h"
#include "tfbus_split.h"
#include "tfbus_txn.h"

namespace diag_tfbus_analysis
{

// Receiver of the analysis results; every method has an empty default, so an observer overrides only what it needs.
// The byte pointers are valid only during the call.  Called in the analysis owner's task.
class Observer
{
public:
  // A part of the byte stream (every kind), before the tracker pairs it.
  virtual void part(const Part &) {}
  // A closed transaction (a request with its first reply or none, or a module broadcast).
  virtual void transaction(const Transaction &) {}
  // A bus error, after the error log counted it.
  virtual void error(const ErrorEvent &) {}

protected:
  ~Observer() = default;
};

// Observers one analysis can hold (a capture and a monitor, with room to spare).
constexpr std::size_t kMaxObservers = 4;

// Totals of the run.
struct Counts
{
  uint64_t bytes = 0;          // bytes received
  uint64_t frames = 0;         // valid TF-Bus frames
  uint64_t parts = 0;          // parts of every kind
  uint32_t transactions = 0;   // closed transactions
  uint32_t latency_min_us = 0; // reply latency (request end -> reply start) over the transactions with a reply
  uint32_t latency_max_us = 0;
  uint32_t replies_timed = 0;  // transactions those two values cover
  uint32_t replies_fast = 0;   // replies within the receive time-out (same UART chunk, latency_bounded): not timed
};

// The pipeline (see the file comment).
class Analyzer final : private PartSink, private TrackerSink
{
public:
  // Works on `log`.
  explicit Analyzer(ErrorLog &log) : log_(log) {}

  // Adds `o` to the observers (called in the order added); false when it is already there or kMaxObservers are held.
  bool add_observer(Observer &o);

  // New run: splitter, tracker (with its module table), counts and error log start empty.
  void start();

  // A reset of the results while idle: the error log, the counts and the module counts start from zero; the learned
  // module identities stay.
  void reset_analysis();

  // A UART chunk of `n` bytes taken at time `event_us`; `timeout_flag` = the receive time-out ended it.
  void bytes(const uint8_t *d, std::size_t n, uint64_t event_us, bool timeout_flag);

  // A UART line error of kind `kind` (Framing, Break, FifoOverflow, BufferFull) at `t_us`: reported with the bytes
  // held as context and marked on the part being collected; an overflow (the driver input is dropped) also ends the
  // held bytes.
  void line_error(ErrorKind kind, uint64_t t_us);

  // Time checks at `now_us`: the splitter on a quiet line (`line_quiet`: nothing in the UART FIFO or driver ring),
  // then the tracker up to its horizon (see the file comment).
  void poll(uint64_t now_us, bool line_quiet);

  // End of the run at `now_us`: everything held is handed out.
  void finish(uint64_t now_us);

  // Earliest time a poll() has work to do; 0 when nothing waits.
  uint64_t deadline_us() const;

  // Totals since start().
  const Counts &counts() const { return counts_; }

  // Learned module type of bus address `addr` (0 = unknown).
  uint8_t module_of(uint8_t addr) const { return tracker_.module_of(addr); }

  // The module table (types, SNs, counts and last reply per bus address).
  const ModuleTable &modules() const { return tracker_.modules(); }

  // Seeds address `addr` (1..254) with serial `sn` and hwType `hw` (0 = unknown) of a map a product kept from an
  // earlier run (ModuleTable::seed); false for an address outside 1..254.
  bool seed_module(uint8_t addr, uint32_t sn, uint8_t hw) { return tracker_.seed_module(addr, sn, hw); }

private:
  // PartSink: counts, observers, tracker.
  void part(const Part &p) override;
  // TrackerSink: counts, observers.
  void transaction(const Transaction &t) override;
  // TrackerSink: error log, observers.
  void error(const ErrorEvent &e) override;

  ErrorLog &log_;
  Splitter splitter_;
  Tracker tracker_;
  Counts counts_;
  Observer *observers_[kMaxObservers] = {};
  std::size_t observer_count_ = 0;
};

} // namespace diag_tfbus_analysis
