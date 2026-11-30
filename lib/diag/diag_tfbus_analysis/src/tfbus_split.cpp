// Frame splitter of the TF-Bus analysis: length and XOR framing with pause-tolerant time-out (see tfbus_split.h).

#include "tfbus_split.h"

#include <cstring>

#include "tfbus_facts.h"

namespace diag_tfbus_analysis
{

namespace
{

// Pause between two bytes ending at `prev_us` and `t_us`: the distance less one character; 0 within one character
// time and the rounding of the chunk times (one microsecond).
uint32_t pause_between(uint64_t prev_us, uint64_t t_us)
{
  if (t_us <= prev_us + kCharUs + 1u)
  {
    return 0;
  }
  const uint64_t pause = t_us - prev_us - kCharUs;
  return pause > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(pause);
}

} // namespace

// Nothing held; the next chunk counts as following an idle line.
void Splitter::reset()
{
  len_ = 0;
  junk_len_ = 0;
  junk_pause_us_ = 0;
  flags_ = 0;
  last_us_ = 0;
  idle_ = true;
}

// Byte i of the chunk ended (n - 1 - i) characters before the last one; times never go back (event jitter).
void Splitter::add(const uint8_t *d, std::size_t n, uint64_t t_last_us, bool idle_after, PartSink &sink)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    const uint64_t back = static_cast<uint64_t>(n - 1u - i) * kCharNs / 1000u;
    uint64_t t = t_last_us > back ? t_last_us - back : 0;
    t = t < last_us_ ? last_us_ : t;
    push(d[i], t, i == 0 && idle_, sink);
  }
  idle_ = idle_after;
  // The line went idle with no frame start held: the garbage run is complete.
  if (idle_after && len_ == 0)
  {
    emit_junk(sink);
  }
}

// A pause before a byte while only garbage is held closes the garbage run first.
void Splitter::push(uint8_t b, uint64_t t_us, bool gap, PartSink &sink)
{
  if (gap && len_ == 0)
  {
    emit_junk(sink);
  }
  if (len_ == kMaxFrame)
  {
    // Not reached: scan_frame decides every start within kMaxFrame bytes; kept as a bound for the buffer.
    to_junk(1, sink);
  }
  buf_[len_] = b;
  t_[len_] = t_us;
  gap_[len_] = gap;
  ++len_;
  last_us_ = t_us;
  extract(sink);
}

// Garbage bytes go to the run one by one; a bad XOR is cut at a resync point first.
void Splitter::extract(PartSink &sink)
{
  while (len_ > 0)
  {
    const ScanResult r = scan_frame(buf_, len_);
    if (r.what == Scan::NeedMore)
    {
      return;
    }
    if (r.what == Scan::NoFrame)
    {
      to_junk(1, sink);
      continue;
    }
    const std::size_t cut = r.what == Scan::BadXor ? resync_point(r.len) : 0u;
    emit_junk(sink);
    if (cut != 0)
    {
      emit(PartKind::Truncated, cut, sink);
      continue;
    }
    emit(r.what == Scan::Frame ? PartKind::Frame : PartKind::BadXor, r.len, sink);
  }
}

// The run holds at most kMaxFrame bytes; a full run is emitted first.
void Splitter::to_junk(std::size_t n, PartSink &sink)
{
  for (std::size_t i = 0; i < n; ++i)
  {
    if (junk_len_ == kMaxFrame)
    {
      emit_junk(sink);
    }
    if (junk_len_ == 0)
    {
      junk_first_us_ = t_[i];
      junk_pause_us_ = 0;
    }
    else
    {
      const uint32_t pause = pause_between(junk_last_us_, t_[i]);
      junk_pause_us_ = pause > junk_pause_us_ ? pause : junk_pause_us_;
    }
    junk_[junk_len_++] = buf_[i];
    junk_last_us_ = t_[i];
  }
  drop(n);
}

// One Garbage part with the line flags collected so far.
void Splitter::emit_junk(PartSink &sink)
{
  if (junk_len_ == 0)
  {
    return;
  }
  Part p;
  p.kind = PartKind::Garbage;
  p.flags = flags_;
  p.len = junk_len_;
  p.bytes = junk_;
  p.start_us = junk_first_us_ > kCharUs ? junk_first_us_ - kCharUs : 0;
  p.end_us = junk_last_us_;
  p.pause_us = junk_pause_us_;
  flags_ = 0;
  junk_len_ = 0;
  sink.part(p);
}

// The part's times and longest inner pause from the byte times.
void Splitter::emit(PartKind kind, std::size_t n, PartSink &sink)
{
  Part p;
  p.kind = kind;
  p.flags = flags_;
  p.len = static_cast<uint8_t>(n);
  p.bytes = buf_;
  p.start_us = t_[0] > kCharUs ? t_[0] - kCharUs : 0;
  p.end_us = t_[n - 1u];
  p.after_idle = gap_[0];
  for (std::size_t i = 1; i < n; ++i)
  {
    const uint32_t pause = pause_between(t_[i - 1u], t_[i]);
    p.pause_us = pause > p.pause_us ? pause : p.pause_us;
  }
  flags_ = 0;
  sink.part(p);
  drop(n);
}

// Shifts the rest to the front.
void Splitter::drop(std::size_t n)
{
  const std::size_t rest = len_ - n;
  std::memmove(buf_, buf_ + n, rest);
  std::memmove(t_, t_ + n, rest * sizeof t_[0]);
  std::memmove(gap_, gap_ + n, rest * sizeof gap_[0]);
  len_ = static_cast<uint8_t>(rest);
}

// The first frame start after a pause inside the held bytes.
std::size_t Splitter::resync_point(std::size_t limit) const
{
  for (std::size_t i = 1; i < limit && i < len_; ++i)
  {
    if (gap_[i] && buf_[i] == ::diag_tfbus_analysis::tf::kSync)
    {
      return i;
    }
  }
  return 0;
}

// Only on a quiet line: a timed-out start is cut at a resync point (the rest is scanned again) or ends whole.
void Splitter::poll(uint64_t now_us, bool line_quiet, PartSink &sink)
{
  if (!line_quiet)
  {
    return;
  }
  // Each pass removes at least one byte, so the loop ends; a start after a cut may have timed out too.
  while (len_ != 0 && now_us >= deadline_us())
  {
    const std::size_t cut = resync_point(len_);
    emit_junk(sink);
    emit(PartKind::Truncated, cut != 0 ? cut : len_, sink);
    extract(sink);
  }
  if (len_ == 0)
  {
    emit_junk(sink);
  }
}

// Garbage first (it came before the held start), then the start as Truncated.
void Splitter::flush(PartSink &sink)
{
  emit_junk(sink);
  if (len_ != 0)
  {
    emit(PartKind::Truncated, len_, sink);
  }
  idle_ = true;
}

// Last held byte plus the time-out.
uint64_t Splitter::deadline_us() const
{
  return len_ != 0 ? t_[len_ - 1u] + kPartialTimeoutUs : 0;
}

// The garbage run is older than the held start.
uint64_t Splitter::oldest_us() const
{
  if (junk_len_ != 0)
  {
    return junk_first_us_;
  }
  return len_ != 0 ? t_[0] : UINT64_MAX;
}

} // namespace diag_tfbus_analysis
