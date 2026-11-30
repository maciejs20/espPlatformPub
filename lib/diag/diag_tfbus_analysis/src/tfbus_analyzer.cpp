// Bus analysis pipeline of the TF-Bus: splitter, tracker, error log and observers (see tfbus_analyzer.h).

#include "tfbus_analyzer.h"

namespace diag_tfbus_analysis
{

namespace
{

// Line flag a line error marks on the part being collected.
uint8_t flag_of(ErrorKind kind)
{
  switch (kind)
  {
  case ErrorKind::Framing: return flag::kFraming;
  case ErrorKind::Break: return flag::kBreak;
  case ErrorKind::FifoOverflow: return flag::kFifoOverflow;
  case ErrorKind::BufferFull: return flag::kBufferFull;
  default: return 0;
  }
}

// The earlier of two deadlines, 0 meaning none.
uint64_t earliest(uint64_t a, uint64_t b)
{
  if (a == 0)
  {
    return b;
  }
  return b == 0 || a < b ? a : b;
}

} // namespace

// Appended once; the table is fixed in size.
bool Analyzer::add_observer(Observer &o)
{
  for (std::size_t i = 0; i < observer_count_; ++i)
  {
    if (observers_[i] == &o)
    {
      return false;
    }
  }
  if (observer_count_ == kMaxObservers)
  {
    return false;
  }
  observers_[observer_count_++] = &o;
  return true;
}

// Everything empty; the observers stay.
void Analyzer::start()
{
  splitter_.reset();
  tracker_.reset();
  counts_ = Counts{};
  log_.clear();
}

// Results go; the module identities stay.
void Analyzer::reset_analysis()
{
  log_.clear();
  counts_ = Counts{};
  tracker_.reset_module_counts();
}

// The chunk time is turned into the end of its last byte.
void Analyzer::bytes(const uint8_t *d, std::size_t n, uint64_t event_us, bool timeout_flag)
{
  counts_.bytes += n;
  splitter_.add(d, n, chunk_end_us(event_us, timeout_flag), timeout_flag, *this);
}

// Reported first (its context holds the bytes it hit), then marked; an overflow ends the held bytes.
void Analyzer::line_error(ErrorKind kind, uint64_t t_us)
{
  tracker_.line_error(kind, t_us, splitter_.held(), splitter_.held_len(), *this);
  splitter_.mark(flag_of(kind));
  if (kind == ErrorKind::FifoOverflow || kind == ErrorKind::BufferFull)
  {
    splitter_.flush(*this);
  }
}

// The tracker's horizon: one character before the oldest held byte, and on a line with unread input the end of the
// last byte taken (a reply may sit in the driver while the receive task was late).
void Analyzer::poll(uint64_t now_us, bool line_quiet)
{
  splitter_.poll(now_us, line_quiet, *this);
  uint64_t horizon = now_us;
  const uint64_t oldest = splitter_.oldest_us();
  if (oldest != UINT64_MAX)
  {
    const uint64_t before = oldest > kCharUs ? oldest - kCharUs : 0;
    horizon = before < horizon ? before : horizon;
  }
  if (!line_quiet)
  {
    const uint64_t last = splitter_.last_us();
    horizon = last < horizon ? last : horizon;
  }
  tracker_.poll(horizon, *this);
}

// Splitter first (its parts may still close requests), then the tracker.
void Analyzer::finish(uint64_t now_us)
{
  splitter_.flush(*this);
  tracker_.flush(now_us, *this);
}

// Splitter time-out or reply window, whichever comes first.
uint64_t Analyzer::deadline_us() const
{
  return earliest(splitter_.deadline_us(), tracker_.deadline_us());
}

// Every part is counted and handed to the observers; the tracker pairs it.
void Analyzer::part(const Part &p)
{
  ++counts_.parts;
  counts_.frames += p.kind == PartKind::Frame ? 1u : 0u;
  for (std::size_t i = 0; i < observer_count_; ++i)
  {
    observers_[i]->part(p);
  }
  tracker_.part(p, *this);
}

// Latency range, then the observers.
void Analyzer::transaction(const Transaction &t)
{
  ++counts_.transactions;
  if (t.latency_bounded)
  {
    ++counts_.replies_fast;
  }
  else if (t.latency_us != UINT32_MAX)
  {
    const bool first = counts_.replies_timed == 0;
    counts_.latency_min_us = first || t.latency_us < counts_.latency_min_us ? t.latency_us : counts_.latency_min_us;
    counts_.latency_max_us = t.latency_us > counts_.latency_max_us ? t.latency_us : counts_.latency_max_us;
    ++counts_.replies_timed;
  }
  for (std::size_t i = 0; i < observer_count_; ++i)
  {
    observers_[i]->transaction(t);
  }
}

// Every error is logged, then handed to the observers.
void Analyzer::error(const ErrorEvent &e)
{
  log_.add(e);
  for (std::size_t i = 0; i < observer_count_; ++i)
  {
    observers_[i]->error(e);
  }
}

} // namespace diag_tfbus_analysis
