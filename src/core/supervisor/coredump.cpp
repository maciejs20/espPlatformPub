// Core dump in flash: its address and size for GET /api/coredump, the crashed task and checksum for the crash-loop
// escalation, and its removal. load_coredump_info() and read_coredump_culprit() at start; the rest from the httpd task.
// A core dump partition that ends beyond the usable flash (board_status) is not read.

#include "core/supervisor.h"

#include "core/supervisor/state.h"

#include <Arduino.h>
#include <esp_err.h>
#include <cstring>
#include "app/app_config.h"
#include "core/log.h"
#include <esp_app_desc.h>
#include <esp_core_dump.h>
#include <esp_flash.h>
#include <esp_partition.h>
#include <sdkconfig.h>

#include <cstdio>
#include <memory>
#include <new>

#include "core/board_status.h"
#include "core/flash_writes.h"
#include "core/nvs_handle.h"
#include "core/product_switch_product.h"
#include "core_dump_note.h"
#include "crash_escalation.h"
#include "product_switch_decide.h"

namespace supervisor
{

namespace internal
{

// Reads the address and size of a valid core dump at start (none from a partition beyond the flash).
void load_coredump_info()
{
  const esp_partition_t *part =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
  if (part != nullptr && !board_status::partition_usable(part))
  {
    LOGE(kTag, "core dump partition ends beyond the flash, not read");
    return;
  }
  size_t addr = 0;
  size_t size = 0;
  if (esp_core_dump_image_check() == ESP_OK && esp_core_dump_image_get(&addr, &size) == ESP_OK)
  {
    s_core.addr = addr;
    s_core.size = size;
    s_core.present.store(true);
  }
}

#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH && CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF
namespace
{
// core_dump_note read callback: `len` bytes at `offset` of the core dump partition `ctx` (esp_partition_read).
bool read_dump_part(void *ctx, uint32_t offset, void *dst, uint32_t len)
{
  return esp_partition_read(static_cast<const esp_partition_t *>(ctx), offset, dst, len) == ESP_OK;
}

// App SHA of the stored dump from its ESP_CORE_DUMP_INFO note into s_core.sha, when the summary refused the dump or
// gave no usable SHA (an older dump format, e.g. a factory demo's).  Leaves s_core.sha empty (unknown, not foreign) when the note gives
// none.  Reads at most 76 bytes per call (core_dump_note).  Start only.
void sha_from_note()
{
  const esp_partition_t *part =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
  if (part == nullptr)
  {
    return;
  }
  const uint32_t size = static_cast<uint32_t>(s_core.size < part->size ? s_core.size : part->size);
  const core_dump_note::Source src{read_dump_part, const_cast<esp_partition_t *>(part), size};
  if (core_dump_note::app_sha(src, s_core.sha, sizeof s_core.sha))
  {
    LOGW(kTag, "core dump app SHA from its ELF note: %s", s_core.sha);
  }
  else
  {
    LOGW(kTag, "core dump app SHA not found in its ELF note: origin unknown");
  }
}
} // namespace
#endif

// Task name of the stored core dump (summary exc_task) into `task` and the last word of the image (its CRC32
// checksum) into `crc`; false without a valid dump.  The checksum alone is enough to tell a stale dump apart, so a
// failed summary leaves `task` empty and still returns true.  Also keeps the summary's app SHA in s_core.sha for
// note_seen_images(); when the summary fails or its SHA is not usable (crash_escalation::sha_usable), the SHA comes from the dump's ESP_CORE_DUMP_INFO note (sha_from_note).
// Start only (early_init).
bool read_coredump_culprit(char *task, size_t cap, uint32_t &crc)
{
  if (!s_core.present.load() || s_core.size < sizeof crc)
  {
    return false;
  }
  const esp_err_t err = esp_flash_read(nullptr, &crc, s_core.addr + s_core.size - sizeof crc, sizeof crc);
  if (err != ESP_OK)
  {
    LOGE(kTag, "core dump checksum read failed: %s", esp_err_to_name(err));
    return false;
  }
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH && CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF
  // The summary carries a backtrace and registers: on the heap, not on the small loopTask stack.
  std::unique_ptr<esp_core_dump_summary_t> sum(new (std::nothrow) esp_core_dump_summary_t());
  if (!sum)
  {
    LOGE(kTag, "core dump summary: out of memory");
    return true;
  }
  const esp_err_t serr = esp_core_dump_get_summary(sum.get());
  if (serr != ESP_OK)
  {
    LOGW(kTag, "core dump summary failed: %s", esp_err_to_name(serr));
    sha_from_note();
    return true;
  }
  snprintf(task, cap, "%.*s", static_cast<int>(sizeof sum->exc_task), sum->exc_task);
  snprintf(s_core.sha, sizeof s_core.sha, "%.*s", static_cast<int>(sizeof sum->app_elf_sha256),
           reinterpret_cast<const char *>(sum->app_elf_sha256));
  if (!crash_escalation::sha_usable(s_core.sha))
  {
    // The summary of an older-format dump (24-byte header assumed) succeeds with an empty SHA: read the note.
    LOGW(kTag, "core dump summary has no usable app SHA");
    s_core.sha[0] = '\0';
    sha_from_note();
  }
#else
  (void)task;
  (void)cap;
#endif
  return true;
}

namespace
{
// NVS namespace and blob key of the images seen under this product (crash_escalation::SeenImages, contract: foreign
// core dump).  Own namespace: the product id namespace plat_id is read here only.
constexpr const char *kSeenNamespace = "plat_img";
constexpr const char *kSeenKey = "seen";

// Owner of the seen list by the product id in plat_id, read before product_switch::check() (after a switch it still
// names the previous product).
enum class SeenOwner : uint8_t
{
  Ours,    // plat_id holds this product's id
  Other,   // another product's id, or none (first install, factory image)
  Unknown, // plat_id unreadable
};

// Reads plat_id and names the owner of the seen list.
SeenOwner seen_owner()
{
  core_nvs::Handle h;
  esp_err_t err = h.open(product_switch::kIdNamespace, core_nvs::Mode::ReadOnly);
  char id[product_switch::kIdMaxLen + 1] = {};
  if (err == ESP_OK)
  {
    size_t len = sizeof id;
    err = nvs_get_str(h.get(), product_switch::kIdKey, id, &len);
  }
  if (err == ESP_ERR_NVS_NOT_FOUND || err == ESP_ERR_NVS_INVALID_LENGTH)
  {
    return SeenOwner::Other;
  }
  if (err != ESP_OK)
  {
    LOGW(kTag, "product id unreadable for the seen images: %s", esp_err_to_name(err));
    return SeenOwner::Unknown;
  }
  return std::strcmp(id, product_switch::kOwnId) == 0 ? SeenOwner::Ours : SeenOwner::Other;
}

// Reads the stored list into `list`: true when read and valid, or when there is none (empty list); false on an NVS
// error or a malformed blob (the list is then unknown).
bool read_seen(crash_escalation::SeenImages &list)
{
  list = {};
  core_nvs::Handle h;
  const esp_err_t oerr = h.open(kSeenNamespace, core_nvs::Mode::ReadOnly);
  if (oerr == ESP_ERR_NVS_NOT_FOUND)
  {
    return true;
  }
  size_t len = sizeof list;
  const esp_err_t err = oerr == ESP_OK ? nvs_get_blob(h.get(), kSeenKey, &list, &len) : oerr;
  if (err == ESP_ERR_NVS_NOT_FOUND)
  {
    list = {};
    return true;
  }
  if (err != ESP_OK || len != sizeof list || !crash_escalation::seen_images_valid(list))
  {
    LOGW(kTag, "seen images unreadable: %s", esp_err_to_name(err));
    list = {};
    return false;
  }
  return true;
}

// Stores `list`; an NVS error is logged and left for the next boot.
void write_seen(const crash_escalation::SeenImages &list)
{
  core_nvs::Handle h;
  esp_err_t err = h.open(kSeenNamespace, core_nvs::Mode::ReadWrite);
  if (err == ESP_OK)
  {
    err = nvs_set_blob(h.get(), kSeenKey, &list, sizeof list);
  }
  if (err == ESP_OK)
  {
    err = nvs_commit(h.get());
  }
  if (err != ESP_OK)
  {
    LOGE(kTag, "seen images not written: %s", esp_err_to_name(err));
    return;
  }
  flash_writes::note("seen_images", sizeof list);
}
} // namespace

// Decides s_core.foreign from the list of images seen under this product (read before the running image is added),
// then adds the running image and writes the list when it changed.  A list of another product (plat_id names
// another or none) counts as empty and is replaced.  Start only (early_init), after read_coredump_culprit().
void note_seen_images()
{
  char own[crash_escalation::kShaLen + 1] = {};
  esp_app_get_elf_sha256(own, sizeof own);
  crash_escalation::SeenImages list{};
  const SeenOwner owner = seen_owner();
  const bool known = owner == SeenOwner::Other || (owner == SeenOwner::Ours && read_seen(list));
  s_core.foreign = s_core.present.load() && crash_escalation::dump_is_foreign(s_core.sha, own, known ? &list : nullptr);
  if (s_core.foreign)
  {
    LOGW(kTag, "core dump of an image never run under this product (app %s, running %s)", s_core.sha, own);
  }
  if (owner == SeenOwner::Unknown)
  {
    return;
  }
  const bool changed = crash_escalation::seen_images_add(list, own);
  if (changed || owner == SeenOwner::Other || !known)
  {
    write_seen(list);
  }
}

} // namespace internal

#include "core/supervisor/import.inc"

// Address and size of the stored core dump; false when there is none.
bool coredump_info(size_t &flash_addr, size_t &size)
{
  if (!s_core.present.load())
  {
    return false;
  }
  flash_addr = s_core.addr;
  size = s_core.size;
  return true;
}

// True when a core dump is present and its app SHA is neither the running image's nor one of the images seen on this
// device under this product (crash_escalation::dump_is_foreign).  Any task; the flag is fixed at start.
bool coredump_foreign()
{
  return s_core.present.load() && s_core.foreign;
}

// Erases the core dump; false when ESP-IDF refuses.
bool coredump_erase()
{
  if (esp_core_dump_image_erase() != ESP_OK)
  {
    return false;
  }
  // An erase stops the flash cache like a write: products that check a timing gap against the last flash write
  // (e.g. a late pin sample) see it (flash_writes::last_write).
  flash_writes::note("coredump_erase", s_core.size);
  s_core.present.store(false);
  return true;
}

} // namespace supervisor
