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
#include <esp_core_dump.h>
#include <esp_flash.h>
#include <esp_partition.h>
#include <sdkconfig.h>

#include <cstdio>
#include <memory>
#include <new>

#include "core/board_status.h"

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

// Task name of the stored core dump (summary exc_task) into `task` and the last word of the image (its CRC32
// checksum) into `crc`; false without a valid dump.  The checksum alone is enough to tell a stale dump apart, so a
// failed summary leaves `task` empty and still returns true.  Start only (early_init).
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
    LOGE(kTag, "core dump summary failed: %s", esp_err_to_name(serr));
    return true;
  }
  snprintf(task, cap, "%.*s", static_cast<int>(sizeof sum->exc_task), sum->exc_task);
#else
  (void)task;
  (void)cap;
#endif
  return true;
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

// Erases the core dump; false when ESP-IDF refuses.
bool coredump_erase()
{
  if (esp_core_dump_image_erase() != ESP_OK)
  {
    return false;
  }
  s_core.present.store(false);
  return true;
}

} // namespace supervisor
