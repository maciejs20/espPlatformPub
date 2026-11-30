// Memory registry logic (mem_registry_model.h): entry and block tables in caller storage, the sorted view
// of one memory kind, the unattributed rest, the XIP page count and the partition type names.

#include "mem_registry_model.h"

#include <cstdio>
#include <cstring>

namespace mem_registry
{
namespace
{

// Copies `text` into `dst` of `cap` bytes, cut and always NUL-terminated (nullptr gives "").
void copy_text(char *dst, std::size_t cap, const char *text)
{
  std::snprintf(dst, cap, "%s", text != nullptr ? text : "");
}

// True when entry `a` goes before `b` in the view: more bytes first, equal sizes by name.
bool before(const Entry *a, const Entry *b)
{
  if (a->bytes != b->bytes)
  {
    return a->bytes > b->bytes;
  }
  return std::strcmp(a->name, b->name) < 0;
}

// Names of the OTA app slots ota_0..ota_15 (ESP-IDF subtypes 0x10..0x1f).
constexpr const char *kOtaNames[16] = {"ota_0", "ota_1", "ota_2",  "ota_3",  "ota_4",  "ota_5",  "ota_6",  "ota_7",
                                       "ota_8", "ota_9", "ota_10", "ota_11", "ota_12", "ota_13", "ota_14", "ota_15"};
// ESP-IDF app subtypes (esp_partition.h): factory, first OTA slot, test.
constexpr std::uint8_t kAppFactory = 0x00;
constexpr std::uint8_t kAppOtaMin = 0x10;
constexpr std::uint8_t kAppOtaMax = 0x1f;
constexpr std::uint8_t kAppTest = 0x20;
// ESP-IDF partition types (esp_partition.h).
constexpr std::uint8_t kTypeApp = 0x00;
constexpr std::uint8_t kTypeData = 0x01;
constexpr std::uint8_t kTypeBootloader = 0x02;
constexpr std::uint8_t kTypePartitionTable = 0x03;

// One ESP-IDF data subtype and its name.
struct DataName
{
  std::uint8_t subtype;
  const char *name;
};

// ESP-IDF data subtypes (esp_partition.h).
constexpr DataName kDataNames[] = {
    {0x00, "ota"},      {0x01, "phy"}, {0x02, "nvs"},   {0x03, "coredump"}, {0x04, "nvs_keys"}, {0x05, "efuse"},
    {0x06, "undefined"}, {0x80, "esphttpd"}, {0x81, "fat"}, {0x82, "spiffs"}, {0x83, "littlefs"},
};

} // namespace

// Empty registry over the caller's tables.
Registry::Registry(Entry *entries, std::size_t max_entries, Block *blocks, std::size_t max_blocks)
    : entries_(entries), max_entries_(max_entries), blocks_(blocks), max_blocks_(max_blocks)
{
}

// Forgets every entry and block.
void Registry::clear()
{
  entry_count_ = 0;
  block_count_ = 0;
  dropped_ = 0;
  left_out_count_ = 0;
}

// Linear search: the table holds a few dozen entries.
int Registry::find(const char *name, Mem mem) const
{
  char key[kNameLen];
  copy_text(key, sizeof key, name);
  for (std::size_t i = 0; i < entry_count_; ++i)
  {
    if (entries_[i].mem == mem && std::strcmp(entries_[i].name, key) == 0)
    {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// Existing entry, or a new zeroed one with the name and owner; -1 when the table is full.
int Registry::find_or_add(const char *name, const char *owner, Mem mem)
{
  const int found = find(name, mem);
  if (found >= 0)
  {
    return found;
  }
  if (entry_count_ >= max_entries_)
  {
    return -1;
  }
  Entry &e = entries_[entry_count_];
  e = Entry{};
  copy_text(e.name, sizeof e.name, name);
  copy_text(e.owner, sizeof e.owner, owner);
  e.mem = mem;
  return static_cast<int>(entry_count_++);
}

// True when a tracked block is counted under entry `index`.
bool Registry::has_blocks(int index) const
{
  for (std::size_t b = 0; b < block_count_; ++b)
  {
    if (blocks_[b].entry == index)
    {
      return true;
    }
  }
  return false;
}

// An entry stays while it has bytes, objects or a tracked block; removal keeps the order of the rest.
void Registry::drop_if_empty(int index)
{
  const Entry &e = entries_[index];
  if (e.bytes != 0 || e.count != 0 || has_blocks(index))
  {
    return;
  }
  for (std::size_t i = static_cast<std::size_t>(index); i + 1 < entry_count_; ++i)
  {
    entries_[i] = entries_[i + 1];
  }
  --entry_count_;
  // Blocks of the later entries follow their entry one place down.
  for (std::size_t b = 0; b < block_count_; ++b)
  {
    if (blocks_[b].entry > index)
    {
      blocks_[b].entry -= 1;
    }
  }
}

// Index of the entry with the fewest bytes (the first of equal ones), -1 for an empty table.
int Registry::smallest_entry() const
{
  int best = -1;
  for (std::size_t i = 0; i < entry_count_; ++i)
  {
    if (best < 0 || entries_[i].bytes < entries_[best].bytes)
    {
      best = static_cast<int>(i);
    }
  }
  return best;
}

// Index of the tracked block with the fewest bytes (the first of equal ones), -1 when none is tracked.
int Registry::smallest_block() const
{
  int best = -1;
  for (std::size_t b = 0; b < block_count_; ++b)
  {
    if (best < 0 || blocks_[b].bytes < blocks_[best].bytes)
    {
      best = static_cast<int>(b);
    }
  }
  return best;
}

// Removes tracked block `b` from its entry (the entry goes when it is left empty).
void Registry::remove_block(std::size_t b)
{
  const Block gone = blocks_[b];
  blocks_[b] = blocks_[block_count_ - 1];
  --block_count_;
  Entry &e = entries_[gone.entry];
  e.count = e.count > 0 ? e.count - 1 : 0;
  e.bytes = e.bytes > gone.bytes ? e.bytes - gone.bytes : 0;
  drop_if_empty(gone.entry);
}

// Removes entry `index` with every block tracked under it; counted as one lost update.  A row without tracked
// blocks is a snapshot row: it is noted as left out, so its refusal at the next refresh is not counted again.
void Registry::evict_entry(int index)
{
  if (!has_blocks(index))
  {
    note_left_out(entries_[index].name, entries_[index].owner, entries_[index].mem);
  }
  for (std::size_t b = block_count_; b-- > 0;)
  {
    if (blocks_[b].entry == index)
    {
      blocks_[b] = blocks_[block_count_ - 1];
      --block_count_;
    }
  }
  entries_[index].bytes = 0;
  entries_[index].count = 0;
  drop_if_empty(index);
  ++dropped_;
}

// True when a new entry of `bytes` can get a row: the table has room or its smallest row is smaller (then evicted).
bool Registry::make_entry_room(std::uint32_t bytes)
{
  if (entry_count_ < max_entries_)
  {
    return true;
  }
  const int smallest = smallest_entry();
  if (smallest < 0 || entries_[smallest].bytes >= bytes)
  {
    return false;
  }
  evict_entry(smallest);
  return true;
}

// Stages: a null pointer is lost; with a full entry table (new name) or block table, the smallest row or block makes
// room when it is smaller than the new block, otherwise the new block is lost (both checked before anything goes);
// then the block is counted under its entry.  Every lost or evicted one counts in dropped().
bool Registry::on_alloc(const void *ptr, std::uint32_t bytes, const char *name, const char *owner, Mem mem)
{
  const bool new_entry = find(name, mem) < 0;
  const int small_entry = smallest_entry();
  const int small_block = smallest_block();
  const bool entry_ok = !new_entry || entry_count_ < max_entries_ ||
                        (small_entry >= 0 && entries_[small_entry].bytes < bytes);
  const bool block_ok = block_count_ < max_blocks_ || (small_block >= 0 && blocks_[small_block].bytes < bytes);
  if (ptr == nullptr || !entry_ok || !block_ok)
  {
    ++dropped_;
    return false;
  }
  if (block_count_ >= max_blocks_)
  {
    remove_block(static_cast<std::size_t>(small_block));
    ++dropped_;
  }
  if (new_entry && !make_entry_room(bytes))
  {
    ++dropped_;
    return false;
  }
  const int index = find_or_add(name, owner, mem);
  if (index < 0)
  {
    ++dropped_;
    return false;
  }
  Entry &e = entries_[index];
  // The item size is shown only while every block of the entry has the same size.
  e.item_bytes = (e.count == 0 || e.item_bytes == bytes) ? bytes : 0;
  e.count += 1;
  e.bytes += bytes;
  blocks_[block_count_++] = Block{ptr, bytes, static_cast<std::uint16_t>(index)};
  return true;
}

// Tracked block found by address; its row loses one block and its bytes.
bool Registry::on_free(const void *ptr)
{
  if (ptr == nullptr)
  {
    return false;
  }
  for (std::size_t b = 0; b < block_count_; ++b)
  {
    if (blocks_[b].ptr == ptr)
    {
      remove_block(b);
      return true;
    }
  }
  return false;
}

// Snapshot values of a fixed buffer, a budgeted heap or a table.
bool Registry::set(const char *name, const char *owner, Mem mem, const Usage &usage)
{
  const int was_left_out = find_left_out(name, mem);
  if (usage.bytes == 0 && usage.count == 0)
  {
    if (was_left_out >= 0)
    {
      forget_left_out(static_cast<std::size_t>(was_left_out));
    }
    const int index = find(name, mem);
    if (index >= 0)
    {
      Entry &e = entries_[index];
      e.bytes = 0;
      e.count = 0;
      e.item_bytes = 0;
      e.peak = usage.peak;
      e.limit = usage.limit;
      drop_if_empty(index);
    }
    return true;
  }
  // A new row in a full table takes the place of a smaller one (make_entry_room()); a refused one is counted only
  // when it was not left out at its previous update.
  if ((find(name, mem) < 0 && !make_entry_room(usage.bytes)) || find_or_add(name, owner, mem) < 0)
  {
    if (was_left_out < 0)
    {
      note_left_out(name, owner, mem);
      ++dropped_;
    }
    return false;
  }
  if (was_left_out >= 0)
  {
    forget_left_out(static_cast<std::size_t>(was_left_out));
  }
  const int index = find(name, mem);
  Entry &e = entries_[index];
  copy_text(e.owner, sizeof e.owner, owner);
  e.bytes = usage.bytes;
  e.count = usage.count;
  e.item_bytes = usage.item_bytes;
  e.peak = usage.peak;
  e.limit = usage.limit;
  e.max_count = usage.max_count;
  return true;
}

// Rows of `owner` not in `rows` and without tracked blocks are removed, then the new
// values are written; scanning from the end keeps the indexes of unvisited rows valid while rows go.
bool Registry::replace_owner(const char *owner, const Row *rows, std::size_t n)
{
  char key[kOwnerLen];
  copy_text(key, sizeof key, owner);
  for (std::size_t i = entry_count_; i-- > 0;)
  {
    Entry &e = entries_[i];
    if (std::strcmp(e.owner, key) != 0)
    {
      continue;
    }
    bool kept = false;
    for (std::size_t r = 0; r < n && !kept; ++r)
    {
      char name[kNameLen];
      copy_text(name, sizeof name, rows[r].name);
      kept = rows[r].mem == e.mem && std::strcmp(name, e.name) == 0;
    }
    if (!kept && !has_blocks(static_cast<int>(i)))
    {
      e.bytes = 0;
      e.count = 0;
      drop_if_empty(static_cast<int>(i));
    }
  }
  // A left-out row the owner no longer reports is not left out any more.
  for (std::size_t i = left_out_count_; i-- > 0;)
  {
    if (std::strcmp(left_out_[i].owner, key) != 0)
    {
      continue;
    }
    bool kept = false;
    for (std::size_t r = 0; r < n && !kept; ++r)
    {
      char name[kNameLen];
      copy_text(name, sizeof name, rows[r].name);
      kept = rows[r].mem == left_out_[i].mem && std::strcmp(name, left_out_[i].name) == 0;
    }
    if (!kept)
    {
      forget_left_out(i);
    }
  }
  bool ok = true;
  for (std::size_t r = 0; r < n; ++r)
  {
    ok = set(rows[r].name, owner, rows[r].mem, rows[r].usage) && ok;
  }
  return ok;
}

// Number of rows.
std::size_t Registry::size() const
{
  return entry_count_;
}

// Row `i`.
const Entry &Registry::at(std::size_t i) const
{
  return entries_[i];
}

// Number of tracked blocks.
std::size_t Registry::tracked_blocks() const
{
  return block_count_;
}

// Updates lost to a full table.
std::uint32_t Registry::dropped() const
{
  return dropped_;
}

// Snapshot rows left out now.
std::size_t Registry::rows_left_out() const
{
  return left_out_count_;
}

// Linear search of the short left-out list by the stored (cut) name.
int Registry::find_left_out(const char *name, Mem mem) const
{
  char key[kNameLen];
  copy_text(key, sizeof key, name);
  for (std::size_t i = 0; i < left_out_count_; ++i)
  {
    if (left_out_[i].mem == mem && std::strcmp(left_out_[i].name, key) == 0)
    {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// Appends the row unless it is already listed; a full list keeps its rows and reports a new loss.
bool Registry::note_left_out(const char *name, const char *owner, Mem mem)
{
  if (find_left_out(name, mem) >= 0)
  {
    return false;
  }
  if (left_out_count_ >= kLeftOutMax)
  {
    return true;
  }
  LeftOut &l = left_out_[left_out_count_++];
  copy_text(l.name, sizeof l.name, name);
  copy_text(l.owner, sizeof l.owner, owner);
  l.mem = mem;
  return true;
}

// The last row takes the place of the removed one.
void Registry::forget_left_out(std::size_t i)
{
  left_out_[i] = left_out_[left_out_count_ - 1];
  --left_out_count_;
}

// Insertion sort: the view has a few dozen rows.  A full view keeps the largest rows: a new row smaller
// than the last one is skipped, a larger one pushes the last one out.
std::size_t sort_view(const Entry *entries, std::size_t n, Mem mem, const Entry **out, std::size_t max)
{
  std::size_t count = 0;
  if (max == 0)
  {
    return 0;
  }
  for (std::size_t i = 0; i < n; ++i)
  {
    const Entry *e = &entries[i];
    if (e->mem != mem || e->bytes == 0)
    {
      continue;
    }
    if (count == max)
    {
      if (!before(e, out[max - 1]))
      {
        continue;
      }
      --count;
    }
    std::size_t pos = count;
    while (pos > 0 && before(e, out[pos - 1]))
    {
      out[pos] = out[pos - 1];
      --pos;
    }
    out[pos] = e;
    ++count;
  }
  return count;
}

// Sum of the view (64-bit: several MB summed never wraps).
std::uint64_t listed_bytes(const Entry *const *view, std::size_t n)
{
  std::uint64_t sum = 0;
  for (std::size_t i = 0; i < n; ++i)
  {
    sum += view[i]->bytes;
  }
  return sum;
}

// Used minus listed, floored at 0.
std::uint32_t unattributed(std::uint64_t used, std::uint64_t listed)
{
  return used > listed ? static_cast<std::uint32_t>(used - listed) : 0;
}

// Pages from the one holding `start` through the one holding `end - 1`.
std::uint32_t xip_pages(std::uintptr_t start, std::uintptr_t end)
{
  if (end <= start)
  {
    return 0;
  }
  const std::uintptr_t first = start / kXipPageBytes;
  const std::uintptr_t last = (end - 1) / kXipPageBytes;
  return static_cast<std::uint32_t>(last - first + 1);
}

// Pages of the grown section minus pages of the section.
std::uint32_t xip_pages_saved(std::uintptr_t start, std::uintptr_t end, std::uint64_t moved)
{
  if (end <= start || moved == 0)
  {
    return 0;
  }
  return xip_pages(start, end + static_cast<std::uintptr_t>(moved)) - xip_pages(start, end);
}

// Types of esp_partition.h.
const char *partition_type_name(std::uint8_t type)
{
  switch (type)
  {
  case kTypeApp:
    return "app";
  case kTypeData:
    return "data";
  case kTypeBootloader:
    return "bootloader";
  case kTypePartitionTable:
    return "partition_table";
  default:
    return nullptr;
  }
}

// Subtypes of esp_partition.h for app and data; other types have no named subtypes here.
const char *partition_subtype_name(std::uint8_t type, std::uint8_t subtype)
{
  if (type == kTypeApp)
  {
    if (subtype == kAppFactory)
    {
      return "factory";
    }
    if (subtype >= kAppOtaMin && subtype <= kAppOtaMax)
    {
      return kOtaNames[subtype - kAppOtaMin];
    }
    return subtype == kAppTest ? "test" : nullptr;
  }
  if (type == kTypeData)
  {
    for (const DataName &d : kDataNames)
    {
      if (d.subtype == subtype)
      {
        return d.name;
      }
    }
  }
  return nullptr;
}

} // namespace mem_registry
