#pragma once

// Per-region figures of a heap walk (0.2.7): the internal RAM of the ESP32-S3 is several heap regions (the main
// D/IRAM region and the separate SRAM2 region of about 32 KB), and the total "largest free block" hides which
// region it lies in.  The firmware walks the internal heaps (heap_caps_walk) and feeds every block here; the
// tally keeps per region the size, the free bytes and the largest free block for the boot log.
//
// Threads: no shared state; one tally per walk, owned by the caller.

#include <cstddef>
#include <cstdint>

namespace mem_registry
{

// One heap region: address range [start, end), free bytes, largest free block, blocks seen.
struct HeapRegion
{
  std::uintptr_t start = 0;
  std::uintptr_t end = 0;
  std::uint32_t free = 0;
  std::uint32_t largest = 0;
  std::uint32_t blocks = 0;
};

// Collects the blocks of a heap walk into up to kMaxRegions regions, in the order the regions are first seen.
class HeapRegions
{
public:
  static constexpr std::size_t kMaxRegions = 8;

  // Adds one block of `size` bytes (free when !used) of the region [start, end).  A region beyond kMaxRegions is
  // counted in overflow() only.
  void add(std::uintptr_t start, std::uintptr_t end, std::size_t size, bool used);
  // Regions seen so far.
  std::size_t count() const { return count_; }
  // Region `i` (i < count()).
  const HeapRegion &at(std::size_t i) const { return regions_[i]; }
  // Blocks of regions that did not fit the table.
  std::uint32_t overflow() const { return overflow_; }

private:
  HeapRegion regions_[kMaxRegions] = {};
  std::size_t count_ = 0;
  std::uint32_t overflow_ = 0;
};

} // namespace mem_registry
