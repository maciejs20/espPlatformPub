#pragma once

// Logic of the memory registry behind the "Pamięć" web page (operator 2026-10-13), without hardware:
// - Registry: a fixed table of named entries {name, owner, memory kind, bytes, count, item size, peak,
//   limit} kept in storage the caller provides (PSRAM on the panel), plus a fixed table of tracked
//   blocks {pointer, bytes, entry} so a release finds the name of the block it frees.
// - sort_view(): the entries of one memory kind, largest first; listed_bytes() and unattributed() for
//   the "other / unattributed" row (used heap minus the listed blocks).
// - xip_pages(): 64 KB PSRAM pages a flash section takes when it is copied to PSRAM (XIP from PSRAM).
// - partition_type_name() / partition_subtype_name(): names of the partition table types.
//
// Threads: a Registry is not locked; the firmware wrapper (src/core/mem_registry) holds its mutex
// around every call.  The free functions are pure.
// Invariants: entry names are unique per memory kind; count of tracked blocks <= block capacity; a block
// is tracked under exactly one entry; bytes never wrap below 0; a full table keeps the largest rows and blocks.

#include <cstddef>
#include <cstdint>

namespace mem_registry
{

// Memory kind of an entry: internal SRAM or PSRAM.
enum class Mem : std::uint8_t
{
  Sram = 0,
  Psram = 1,
};

// Longest stored name and owner (with NUL); longer texts are cut.
inline constexpr std::size_t kNameLen = 28;
inline constexpr std::size_t kOwnerLen = 16;
// PSRAM page of the MMU: a flash section copied for XIP takes whole pages.
inline constexpr std::uint32_t kXipPageBytes = 64 * 1024;

// One registry row.  `count` objects of `item_bytes` (0 when the blocks differ in size); `peak` and
// `limit` (bytes) only for a heap with a budget (Lua), `max_count` only for an object table (its maximum
// object count); 0 otherwise.
struct Entry
{
  char name[kNameLen];
  char owner[kOwnerLen];
  Mem mem;
  std::uint32_t bytes;
  std::uint32_t count;
  std::uint32_t item_bytes;
  std::uint32_t peak;
  std::uint32_t limit;
  std::uint32_t max_count;
};

// One tracked block: its address, size and the entry it is counted under.
struct Block
{
  const void *ptr;
  std::uint32_t bytes;
  std::uint16_t entry;
};

// Values of one set() call (a fixed buffer, a heap with a budget, an object table).
struct Usage
{
  std::uint32_t bytes = 0;
  std::uint32_t count = 0;
  std::uint32_t item_bytes = 0;
  std::uint32_t peak = 0;
  std::uint32_t limit = 0;
  std::uint32_t max_count = 0;
};

// One row of a replace_owner() call.
struct Row
{
  const char *name = nullptr;
  Mem mem = Mem::Psram;
  Usage usage;
};

// Table of entries and tracked blocks in caller storage (not owned, not freed).
class Registry
{
public:
  // Registry over `entries` (`max_entries` rows) and `blocks` (`max_blocks` rows); starts empty.
  Registry(Entry *entries, std::size_t max_entries, Block *blocks, std::size_t max_blocks);

  // Removes every entry and block and zeroes the counters.
  void clear();

  // Counts a new block `ptr` of `bytes` under (`name`, `mem`) with owner `owner`: count + 1, bytes +
  // `bytes`.  A full table keeps the largest: the smallest tracked block (block table full) and the smallest row
  // (entry table full, new name) make room when they are smaller than `bytes`, each counted in dropped().  false
  // (counted in dropped()) when `ptr` is null or nothing smaller can make room.
  bool on_alloc(const void *ptr, std::uint32_t bytes, const char *name, const char *owner, Mem mem);

  // Takes tracked block `ptr` off its entry.  false when `ptr` is not tracked (an untracked block).
  bool on_free(const void *ptr);

  // Replaces the values of entry (`name`, `mem`), created when missing; a `usage` with 0 bytes and 0
  // count removes the entry (when no tracked block points at it).  A new row in a full table evicts the smallest row
  // (with its blocks) when that one is smaller; false when it is not.
  bool set(const char *name, const char *owner, Mem mem, const Usage &usage);

  // Makes `rows` the complete set of snapshot rows of `owner` in one step: every row of `owner` missing from
  // `rows` is removed (a row with tracked blocks is left as it is), every row of `rows` is set().  Used for lists
  // whose members come and go (object tables after a script reload).  false when a row did not fit.
  bool replace_owner(const char *owner, const Row *rows, std::size_t n);

  // Number of entries.
  std::size_t size() const;
  // Entry `i` (0..size()-1).
  const Entry &at(std::size_t i) const;
  // Number of tracked blocks.
  std::size_t tracked_blocks() const;
  // on_alloc() calls lost to a full table, rows and blocks evicted to make room, and set() refusals of a row; a row
  // refused again at its next update while it is still left out is not counted again (snapshot rows are set on
  // every refresh, so the count would grow without anything new being lost).
  std::uint32_t dropped() const;
  // Snapshot rows (set(), replace_owner()) left out now: refused or evicted at their last update and not set since
  // (a row set to zero bytes and count, or removed by replace_owner() of its owner, is no longer left out).  At
  // most kLeftOutMax; with the list full a further refusal is counted in dropped() every time.
  std::size_t rows_left_out() const;

  // Capacity of the list of left-out snapshot rows.
  static constexpr std::size_t kLeftOutMax = 16;

private:
  // Index of entry (`name`, `mem`), or -1.
  int find(const char *name, Mem mem) const;
  // Index of entry (`name`, `mem`), appended when missing; -1 when the table is full.
  int find_or_add(const char *name, const char *owner, Mem mem);
  // True when a tracked block is counted under entry `index`.
  bool has_blocks(int index) const;
  // Removes entry `index` when it is empty and no block points at it (indexes of later blocks move).
  void drop_if_empty(int index);
  // Index of the row / tracked block with the fewest bytes, -1 when there is none.
  int smallest_entry() const;
  int smallest_block() const;
  // Takes tracked block `b` off its row (the row goes when left empty).
  void remove_block(std::size_t b);
  // Removes row `index` and its tracked blocks, counted in dropped().
  void evict_entry(int index);
  // True when a new row of `bytes` fits: room left, or the smallest row is smaller and was evicted.
  bool make_entry_room(std::uint32_t bytes);
  // Index of left-out row (`name`, `mem`) in left_out_, or -1.
  int find_left_out(const char *name, Mem mem) const;
  // Notes row (`name`, `mem`) of `owner` as left out; true when it was not left out before (or the list is full),
  // so the caller counts it in dropped().
  bool note_left_out(const char *name, const char *owner, Mem mem);
  // Removes left-out row `i` (order of the rest not kept).
  void forget_left_out(std::size_t i);

  Entry *entries_;
  std::size_t max_entries_;
  Block *blocks_;
  std::size_t max_blocks_;
  std::size_t entry_count_ = 0;
  std::size_t block_count_ = 0;
  std::uint32_t dropped_ = 0;
  // Left-out snapshot rows: stored (cut) name, owner and memory kind.
  struct LeftOut
  {
    char name[kNameLen];
    char owner[kOwnerLen];
    Mem mem;
  };
  LeftOut left_out_[kLeftOutMax] = {};
  std::size_t left_out_count_ = 0;
};

// Copies the entries of kind `mem` with bytes > 0 into `out`, largest first (equal sizes by name); with
// more than `max` such entries the `max` largest are kept.  Returns the number written.
std::size_t sort_view(const Entry *entries, std::size_t n, Mem mem, const Entry **out, std::size_t max);

// Sum of the bytes of `n` entries of the view.
std::uint64_t listed_bytes(const Entry *const *view, std::size_t n);

// Bytes of the used heap not covered by the listed blocks; 0 when the list covers more than the use
// (block headers and blocks counted at their rounded size).
std::uint32_t unattributed(std::uint64_t used, std::uint64_t listed);

// 64 KB pages the section [start, end) takes when copied to PSRAM: from the page holding `start` up to
// the page holding the last byte.  0 for an empty or reversed range.
std::uint32_t xip_pages(std::uintptr_t start, std::uintptr_t end);

// 64 KB PSRAM pages saved because `moved` bytes of constants left the section [start, end) (the asset data of
// D-47, read from the assets partition instead): xip_pages() of the section grown by `moved` minus xip_pages()
// of the section.  0 when nothing moved or the range is empty.
std::uint32_t xip_pages_saved(std::uintptr_t start, std::uintptr_t end, std::uint64_t moved);

// Name of partition type `type` ("app", "data", "bootloader", "partition_table") or nullptr for another.
const char *partition_type_name(std::uint8_t type);
// Name of subtype `subtype` of partition type `type` (e.g. "ota_0", "nvs", "littlefs"), nullptr when
// not one of the ESP-IDF names.
const char *partition_subtype_name(std::uint8_t type, std::uint8_t subtype);

} // namespace mem_registry
