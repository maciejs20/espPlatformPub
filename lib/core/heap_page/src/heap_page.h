#pragma once

// One page of the internal heap walk of GET /api/memory/heap (Z-742): the used blocks at or above an address, the
// lowest `cap` of them in address order.  The heap walk calls add() for every used block while it holds the heap
// lock, so add() never allocates, logs or locks; the page lives in a buffer the caller allocated before the walk.
// Two walks (before and after an MQTT session) list the blocks a session leaves behind (test/remote LITE-14.1).
//
// Threads: no shared state; one object per request (the httpd task).

#include <cstddef>
#include <cstdint>

namespace heap_page
{

// One used heap block: its address and its size as the heap walk reports them.
struct Block
{
  std::uintptr_t addr;
  std::uint32_t size;
};

class Page
{
public:
  // A page into `buf` of `cap` blocks (0 = nothing is kept, every block counts as left out) from address `from`.
  Page(Block *buf, std::size_t cap, std::uintptr_t from);

  // Offers one used block: kept when it is at or above `from` and among the `cap` lowest addresses so far; a block
  // that falls out (or never gets in) marks the page incomplete.  The walk order does not matter.
  void add(std::uintptr_t addr, std::uint32_t size);

  // Blocks kept, in address order.
  std::size_t count() const
  {
    return count_;
  }
  const Block &at(std::size_t i) const
  {
    return buf_[i];
  }
  // Bytes of every block offered at or above `from`, kept or not.
  std::uint64_t bytes() const
  {
    return bytes_;
  }
  // Address the next page starts at (the last kept address + 1); 0 when the page holds every block at or above
  // `from`.
  std::uintptr_t next() const;

private:
  Block *buf_;
  std::size_t cap_;
  std::uintptr_t from_;
  std::size_t count_ = 0;
  std::uint64_t bytes_ = 0;
  bool more_ = false;
};

} // namespace heap_page
