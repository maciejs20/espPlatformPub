// Per-region tally of a heap walk (heap_regions.h).

#include "heap_regions.h"

namespace mem_registry
{

// Finds the region by its start address (a walk reports the same start for every block of a region) or opens a
// new row; free blocks add to the free bytes and may raise the largest free block.
void HeapRegions::add(std::uintptr_t start, std::uintptr_t end, std::size_t size, bool used)
{
  HeapRegion *r = nullptr;
  for (std::size_t i = 0; i < count_; ++i)
  {
    if (regions_[i].start == start)
    {
      r = &regions_[i];
      break;
    }
  }
  if (r == nullptr)
  {
    if (count_ >= kMaxRegions)
    {
      overflow_ += 1;
      return;
    }
    r = &regions_[count_++];
    r->start = start;
    r->end = end;
  }
  r->blocks += 1;
  if (!used)
  {
    const auto bytes = static_cast<std::uint32_t>(size);
    r->free += bytes;
    if (bytes > r->largest)
    {
      r->largest = bytes;
    }
  }
}

} // namespace mem_registry
