#pragma once

// Retry gate: decides when a failed operation (e.g. a chip that did not answer at start) may be tried again.  The
// first try is due at once; after a try the next one is due `interval_ms` later on a wrapping millisecond clock.
// Pure logic, no clock of its own (times come from the caller).
//
// Threads: one object belongs to one task; not shared.

#include <cstdint>

namespace retry_gate
{

// Gate of one retried operation with a fixed interval.
class RetryGate
{
public:
  // Gate that allows one try per `interval_ms`.
  explicit constexpr RetryGate(uint32_t interval_ms) : interval_ms_(interval_ms) {}

  // True when a try is due at `now_ms`: never tried since the last reset, or `interval_ms` passed since the last try.
  bool due(uint32_t now_ms) const { return !tried_ || now_ms - last_ms_ >= interval_ms_; }

  // Records a try at `now_ms`; the next one is due `interval_ms` later.
  void mark(uint32_t now_ms)
  {
    tried_ = true;
    last_ms_ = now_ms;
  }

  // Forgets the last try (the operation succeeded); the next failure may be retried at once.
  void reset() { tried_ = false; }

private:
  uint32_t interval_ms_;
  uint32_t last_ms_ = 0;
  bool tried_ = false;
};

} // namespace retry_gate
