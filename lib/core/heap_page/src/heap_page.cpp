// One page of the internal heap walk (heap_page.h): the lowest used blocks at or above an address, kept sorted in a
// fixed buffer by insertion.  Pure logic.

#include "heap_page.h"

namespace heap_page
{

// Starts empty.
Page::Page(Block *buf, std::size_t cap, std::uintptr_t from) : buf_(buf), cap_(buf == nullptr ? 0 : cap), from_(from)
{
}

// Insertion into the sorted buffer: a full page drops its highest block for a lower one (O(cap) per block, no
// allocation under the heap lock).
void Page::add(std::uintptr_t addr, std::uint32_t size)
{
  if (addr < from_)
  {
    return;
  }
  bytes_ += size;
  if (count_ == cap_)
  {
    more_ = true;
    if (cap_ == 0 || addr >= buf_[count_ - 1].addr)
    {
      return;
    }
    --count_;
  }
  std::size_t i = count_;
  while (i > 0 && buf_[i - 1].addr > addr)
  {
    buf_[i] = buf_[i - 1];
    --i;
  }
  buf_[i] = Block{addr, size};
  ++count_;
}

// One past the last kept block while blocks were left out.
std::uintptr_t Page::next() const
{
  if (!more_)
  {
    return 0;
  }
  return count_ == 0 ? from_ : buf_[count_ - 1].addr + 1;
}

} // namespace heap_page
