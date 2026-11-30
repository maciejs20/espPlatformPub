// PSRAM-first allocation for the whole firmware (psram.h): short-lived blocks with one log entry per
// run when internal RAM had to be used, named long-lived blocks with a warning each (listed on the memory
// page when an owner is given), and the ArduinoJson allocator on top of them.  One path per board, chosen at compile
// time from the spec (kEnabled = board::kPlacement.psram_first): with the psram feature internal RAM is only the
// fallback when PSRAM has no block; without it every block is internal by design, never tried in PSRAM and never
// warned about (validate() rule 8: such a board has no PSRAM variant).

#include "core/psram.h"

#include <esp_heap_caps.h>

#include <atomic>

#include "core/heap_timing.h"
#include "core/log.h"
#include "core/mem_registry.h"

namespace psram
{
namespace
{

constexpr const char *kTag = "psram";
constexpr uint32_t kPsramCaps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
constexpr uint32_t kInternalCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
static_assert(!kEnabled || kCaps == kPsramCaps, "psram: block capabilities differ from the PSRAM heap");

// Set after the first short-lived block from internal RAM was logged (SRAM: exchange is a CAS).
std::atomic<bool> s_logged_internal{false};

// Logs the first short-lived block that came from internal RAM; later ones are silent.
void note_internal(std::size_t bytes)
{
  if (!s_logged_internal.exchange(true))
  {
    LOGW(kTag, "PSRAM allocation failed, %u B from internal RAM", static_cast<unsigned>(bytes));
  }
}

// ArduinoJson allocator: every document of the project lives in PSRAM first.
class JsonAllocator final : public ArduinoJson::Allocator
{
public:
  // Block for a document (PSRAM first).
  void *allocate(size_t size) override
  {
    return psram::allocate(size);
  }

  // Frees a block of either heap.
  void deallocate(void *pointer) override
  {
    heap_caps_free(pointer);
  }

  // Grows or shrinks a document block (PSRAM first).
  void *reallocate(void *pointer, size_t new_size) override
  {
    return psram::reallocate(pointer, new_size);
  }
};

} // namespace

// Frees a block of either heap (and its memory page row, when it is listed).
void Free::operator()(void *p) const
{
  release(p);
}

// PSRAM, then internal RAM with one log entry per run; internal RAM only on a board without PSRAM.
void *allocate(std::size_t bytes)
{
  if constexpr (!kEnabled)
  {
    return heap_caps_malloc(bytes, kInternalCaps);
  }
  void *block = heap_caps_malloc(bytes, kPsramCaps);
  if (block != nullptr)
  {
    return block;
  }
  block = heap_caps_malloc(bytes, kInternalCaps);
  if (block != nullptr)
  {
    note_internal(bytes);
  }
  return block;
}

// Reallocation with the same rule as allocate(bytes).
void *reallocate(void *ptr, std::size_t bytes)
{
  if constexpr (!kEnabled)
  {
    return heap_caps_realloc(ptr, bytes, kInternalCaps);
  }
  void *block = heap_caps_realloc(ptr, bytes, kPsramCaps);
  if (block != nullptr)
  {
    return block;
  }
  block = heap_caps_realloc(ptr, bytes, kInternalCaps);
  if (block != nullptr)
  {
    note_internal(bytes);
  }
  return block;
}

// PSRAM only; no heap call on a board without PSRAM.
void *try_allocate(std::size_t bytes)
{
  if constexpr (!kEnabled)
  {
    return nullptr;
  }
  return heap_caps_malloc(bytes, kPsramCaps);
}

// PSRAM only; no heap call on a board without PSRAM.
void *try_reallocate(void *ptr, std::size_t bytes)
{
  if constexpr (!kEnabled)
  {
    return nullptr;
  }
  return heap_caps_realloc(ptr, bytes, kPsramCaps);
}

// PSRAM, then internal RAM with a warning naming the block (allocated once, so logged each time); internal RAM
// silently on a board without PSRAM.
void *allocate(std::size_t bytes, const char *name)
{
  if constexpr (!kEnabled)
  {
    return heap_caps_malloc(bytes, kInternalCaps);
  }
  void *block = heap_caps_malloc(bytes, kPsramCaps);
  if (block != nullptr)
  {
    return block;
  }
  block = heap_caps_malloc(bytes, kInternalCaps);
  if (block != nullptr)
  {
    LOGW(kTag, "%s: %u B in internal RAM (no PSRAM block)", name != nullptr ? name : "?",
         static_cast<unsigned>(bytes));
  }
  return block;
}

// Listed name, owner and size of a block of allocate(bytes, name, owner); the registry learns it before the
// caller can free it.
void *allocate(std::size_t bytes, const char *name, const char *owner)
{
  void *block = allocate(bytes, name);
  mem_registry::on_alloc(block, bytes, name, owner);
  return block;
}

// Takes the block off the memory page first (the address must not be reused by another allocation
// before), then frees it.
void release(void *ptr)
{
  if (ptr == nullptr)
  {
    return;
  }
  mem_registry::on_free(ptr);
  heap_caps_free(ptr);
}

// PSRAM heap figures (the SDK sums all PSRAM regions); zeros without PSRAM.
Stats stats()
{
  Stats st = sizes();
  if constexpr (kEnabled)
  {
    // Timed walk of the whole PSRAM heap (heap_timing.h); called from the web status and memory pages.
    static heap_timing::Site s_site{"psram stats"};
    st.largest = heap_timing::largest_free_block(MALLOC_CAP_SPIRAM, s_site);
  }
  return st;
}

// Total, free and lowest free bytes without the largest-block walk; zeros without PSRAM.
Stats sizes()
{
  Stats st;
  if constexpr (kEnabled)
  {
    st.total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    st.free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    st.min_free = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
  }
  return st;
}

// The single allocator object of all documents.
ArduinoJson::Allocator *json()
{
  static JsonAllocator allocator;
  return &allocator;
}

} // namespace psram
