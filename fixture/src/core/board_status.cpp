// The board check of the fixture: the flash size read once at boot.  init() in setup(); partition_usable() any task.

#include "core/board_status.h"

#include <esp_flash.h>

#include <cstdint>

#include "core/log.h"

namespace board_status
{

namespace
{

constexpr const char *kTag = "board";

// Written by init() before the other tasks start, read-only afterwards.
uint32_t s_flash_bytes = 0;

} // namespace

// See board_status.h.
void init()
{
  const esp_err_t err = esp_flash_get_physical_size(nullptr, &s_flash_bytes);
  if (err != ESP_OK)
  {
    LOGE(kTag, "flash size: %s", esp_err_to_name(err));
  }
}

// See board_status.h.
bool partition_usable(const esp_partition_t *part)
{
  return part != nullptr && part->address + part->size <= s_flash_bytes;
}

} // namespace board_status
