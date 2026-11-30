// Memory registry of the firmware (mem_registry.h): the mutex-guarded Registry of lib/core/mem_registry in PSRAM,
// fed by the psram helpers and by set() calls of the owners, copied out for GET /api/memory, and the image
// sections from the linker symbols.

#include "core/mem_registry.h"

#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <sdkconfig.h>

#include <atomic>
#include <new>

#include "app/app_config.h"
#include "core/psram.h"
#include "core/rtos_lock.h"

// Linker symbols of the IDF 5.4 esp32s3 sections.ld: the reserved instruction range (.flash.text) and the
// reserved constant range (.flash.rodata, with the app descriptor) of the running image.
extern "C" char _instruction_reserved_start[];
extern "C" char _instruction_reserved_end[];
extern "C" char _rodata_reserved_start[];
extern "C" char _rodata_reserved_end[];

namespace mem_registry
{
namespace
{

// Name and owner of the row of the registry's own tables.
constexpr const char *kSelfName = "memory registry";
constexpr const char *kSelfOwner = "core";

// Mutex of the tables (static buffer: exists before the heap of any module is used).
StaticSemaphore_t s_mutex_buf;
SemaphoreHandle_t s_mutex = nullptr;
// The registry over the PSRAM tables; nullptr until init() succeeded.  Written once by init() (setup,
// before any task), then only read.
Registry *s_registry = nullptr;
bool s_init_done = false;
bool s_in_psram = false;
// Updates dropped on a lock timeout (any task; static, so in SRAM where fetch_add is a valid CAS).
std::atomic<std::uint32_t> s_missed{0};

// Bytes of the registry storage: the object, the rows and the blocks in one block.
constexpr std::size_t kStorageBytes =
    sizeof(Registry) + cfg::kMemRegistryEntries * sizeof(Entry) + cfg::kMemRegistryBlocks * sizeof(Block);

// Memory kind of an address: PSRAM when it lies in the external RAM range, internal SRAM otherwise.
Mem mem_of(const void *ptr)
{
  return esp_ptr_external_ram(ptr) ? Mem::Psram : Mem::Sram;
}

} // namespace

// One block for the Registry object and both tables; the registry counts that block as its own row.
bool init()
{
  if (s_init_done)
  {
    return s_registry != nullptr;
  }
  s_init_done = true;
  s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
  // PSRAM first; internal RAM by design on a board without PSRAM (psram::kCaps).
  void *mem = heap_caps_malloc(kStorageBytes, psram::kCaps);
  s_in_psram = psram::kEnabled && mem != nullptr;
  if constexpr (psram::kEnabled)
  {
    if (mem == nullptr)
    {
      // No PSRAM block: the tables are small enough to keep the page working from internal RAM.
      mem = heap_caps_malloc(kStorageBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
  }
  if (mem == nullptr || s_mutex == nullptr)
  {
    heap_caps_free(mem);
    return false;
  }
  auto *bytes = static_cast<std::uint8_t *>(mem);
  auto *entries = reinterpret_cast<Entry *>(bytes + sizeof(Registry));
  auto *blocks = reinterpret_cast<Block *>(bytes + sizeof(Registry) + cfg::kMemRegistryEntries * sizeof(Entry));
  s_registry = new (mem) Registry(entries, cfg::kMemRegistryEntries, blocks, cfg::kMemRegistryBlocks);
  Usage self;
  self.bytes = static_cast<std::uint32_t>(kStorageBytes);
  self.count = 1;
  self.item_bytes = self.bytes;
  s_registry->set(kSelfName, kSelfOwner, s_in_psram ? Mem::Psram : Mem::Sram, self);
  return true;
}

// Counts the block under its name; a lock timeout only bumps the miss counter.
void on_alloc(const void *ptr, std::size_t bytes, const char *name, const char *owner)
{
  if (s_registry == nullptr || ptr == nullptr)
  {
    return;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kMemRegistryLockWaitMs));
  if (!lock.locked())
  {
    s_missed.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  s_registry->on_alloc(ptr, static_cast<std::uint32_t>(bytes), name, owner, mem_of(ptr));
}

// Takes a tracked block off; the scan of the block table runs under the lock.
void on_free(const void *ptr)
{
  if (s_registry == nullptr || ptr == nullptr)
  {
    return;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kMemRegistryLockWaitMs));
  if (!lock.locked())
  {
    s_missed.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  s_registry->on_free(ptr);
}

// Replaces one snapshot row.
void set(const char *name, const char *owner, Mem mem, const Usage &usage)
{
  if (s_registry == nullptr)
  {
    return;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kMemRegistryLockWaitMs));
  if (!lock.locked())
  {
    s_missed.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  s_registry->set(name, owner, mem, usage);
}

// Replaces the snapshot rows of one owner.
void replace_owner(const char *owner, const Row *rows, std::size_t n)
{
  if (s_registry == nullptr)
  {
    return;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kMemRegistryLockWaitMs));
  if (!lock.locked())
  {
    s_missed.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  s_registry->replace_owner(owner, rows, n);
}

// Copy of the rows for a reader in another task (the HTTP handler sorts and prints the copy unlocked).
std::size_t copy(Entry *out, std::size_t max, Counters &counters)
{
  counters = Counters{};
  counters.missed = s_missed.load(std::memory_order_relaxed);
  counters.in_psram = s_in_psram;
  if (s_registry == nullptr)
  {
    return 0;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kMemRegistryLockWaitMs));
  if (!lock.locked())
  {
    return 0;
  }
  counters.ready = true;
  counters.dropped = s_registry->dropped();
  counters.rows_left_out = static_cast<std::uint32_t>(s_registry->rows_left_out());
  counters.tracked = static_cast<std::uint32_t>(s_registry->tracked_blocks());
  std::size_t n = s_registry->size();
  if (n > max)
  {
    n = max;
  }
  for (std::size_t i = 0; i < n; ++i)
  {
    out[i] = s_registry->at(i);
  }
  return n;
}

// Linker addresses and the SDK switches of XIP from PSRAM (sdkconfig of the high_perf SDK).
ImageSections image_sections()
{
  ImageSections s;
  s.text_start = reinterpret_cast<std::uintptr_t>(_instruction_reserved_start);
  s.text_end = reinterpret_cast<std::uintptr_t>(_instruction_reserved_end);
  s.rodata_start = reinterpret_cast<std::uintptr_t>(_rodata_reserved_start);
  s.rodata_end = reinterpret_cast<std::uintptr_t>(_rodata_reserved_end);
#if defined(CONFIG_SPIRAM_FETCH_INSTRUCTIONS)
  s.text_in_psram = true;
#endif
#if defined(CONFIG_SPIRAM_RODATA)
  s.rodata_in_psram = true;
#endif
  return s;
}

} // namespace mem_registry
