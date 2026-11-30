#pragma once

// Sequence-counter copy (seqlock) of a trivially copyable object, e.g. a settings store, so that a reader
// whose lock wait timed out still gets a consistent copy of the last committed settings, never a torn one.
// Threads: writers must be serialised by the caller (one at a time, e.g. under a mutex); readers may run on any task
// at any time.  The counter is even while the object is stable and odd while a writer changes it.  Only plain atomic
// loads and stores are used (no read-modify-write), so the counter works on any memory, but keep it in internal RAM.
// The reader's byte copy may overlap a write; the counter check discards such a copy (the usual seqlock rule).

#include <atomic>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace seq_copy
{

// Runs `mutate()` on the protected object with the counter odd for its duration.  The caller holds its writer lock.
template <class Fn> void write(std::atomic<uint32_t> &seq, Fn &&mutate)
{
  const uint32_t start = seq.load(std::memory_order_relaxed);
  seq.store(start + 1, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  mutate();
  seq.store(start + 2, std::memory_order_release);
}

// Copies `src` into `dst` when no writer changed it during the copy; up to `tries` attempts, `wait()` called after
// every failed one (e.g. a one-tick delay so the writer can finish).  Returns false when every attempt failed; `dst`
// then holds an unusable copy and the caller must not use it.
template <class T, class W> bool read(const std::atomic<uint32_t> &seq, const T &src, T &dst, uint8_t tries, W &&wait)
{
  static_assert(std::is_trivially_copyable_v<T>, "seq_copy needs a trivially copyable object");
  for (uint8_t attempt = 0; attempt < tries; ++attempt)
  {
    const uint32_t before = seq.load(std::memory_order_acquire);
    if ((before & 1u) == 0)
    {
      std::memcpy(static_cast<void *>(&dst), static_cast<const void *>(&src), sizeof(T));
      std::atomic_thread_fence(std::memory_order_acquire);
      if (seq.load(std::memory_order_relaxed) == before)
      {
        return true;
      }
    }
    wait();
  }
  return false;
}

} // namespace seq_copy
