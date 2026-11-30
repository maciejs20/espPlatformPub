// Ring buffer of log entries in fixed slots (see log_ring.h). Pure logic, not thread-safe: src/core/log.cpp holds the
// mutex. Tested natively.

#include "log_ring.h"

#include <cstring>

namespace logring
{

namespace
{
constexpr size_t kAlign = 4;

// Rounds `n` up to the slot alignment (4 bytes).
constexpr size_t align_up(size_t n)
{
  return (n + kAlign - 1) & ~(kAlign - 1);
}
} // namespace

// Bytes of storage for `slots` slots of `text_capacity` characters each (header, text and NUL, aligned).
size_t LogRing::storage_size(size_t slots, size_t text_capacity)
{
  return slots * align_up(sizeof(SlotHeader) + text_capacity + 1);
}

// Takes `storage` (4-byte aligned, at least storage_size() bytes) and empties the ring; false (ring unusable) on a bad
// argument.
bool LogRing::init(void *storage, size_t storage_bytes, size_t slots, size_t text_capacity)
{
  storage_ = nullptr;
  if (storage == nullptr || slots == 0 || text_capacity == 0 || text_capacity > UINT16_MAX ||
      (reinterpret_cast<uintptr_t>(storage) % kAlign) != 0 || storage_bytes < storage_size(slots, text_capacity))
  {
    return false;
  }
  storage_ = static_cast<uint8_t *>(storage);
  slots_ = slots;
  text_capacity_ = text_capacity;
  slot_bytes_ = align_up(sizeof(SlotHeader) + text_capacity + 1);
  oldest_ = 0;
  count_ = 0;
  next_id_ = 1;
  return true;
}

// Stores one entry (text cut to the capacity) in the next slot, overwriting the oldest when full; returns its id (ids
// skip 0 on wrap), 0 when not initialised.
uint32_t LogRing::push(uint32_t timestamp_ms, uint8_t level, const char *text, size_t length)
{
  if (storage_ == nullptr)
  {
    return 0;
  }
  if (text == nullptr)
  {
    length = 0;
  }
  if (length > text_capacity_)
  {
    length = text_capacity_;
  }

  size_t slot;
  if (count_ < slots_)
  {
    slot = (oldest_ + count_) % slots_;
    ++count_;
  }
  else
  {
    slot = oldest_; // nadpisujemy najstarszy
    oldest_ = (oldest_ + 1) % slots_;
  }

  SlotHeader header{};
  header.id = next_id_;
  header.timestamp_ms = timestamp_ms;
  header.length = static_cast<uint16_t>(length);
  header.level = level;

  uint8_t *p = slot_ptr(slot);
  std::memcpy(p, &header, sizeof(header));
  char *dst = reinterpret_cast<char *>(p + sizeof(header));
  if (length != 0)
  {
    std::memcpy(dst, text, length);
  }
  dst[length] = '\0';

  // Po 2^32 wpisach licznik się przewija; 0 jest zarezerwowane jako "brak".
  const uint32_t id = next_id_++;
  if (next_id_ == 0)
  {
    next_id_ = 1;
  }
  return id;
}

// Id of the oldest entry held; 0 when empty.
uint32_t LogRing::oldest_id() const
{
  return count_ == 0 ? 0 : view_of(oldest_).id;
}

// Drops every entry; the id counter keeps counting.
void LogRing::clear()
{
  oldest_ = 0;
  count_ = 0;
}

// View of the entry in `slot` (header fields and a pointer to its text in the storage).
EntryView LogRing::view_of(size_t slot) const
{
  const uint8_t *p = slot_ptr(slot);
  SlotHeader header;
  std::memcpy(&header, p, sizeof(header));
  EntryView view;
  view.id = header.id;
  view.timestamp_ms = header.timestamp_ms;
  view.level = header.level;
  view.length = header.length;
  view.text = reinterpret_cast<const char *>(p + sizeof(header));
  return view;
}

} // namespace logring
