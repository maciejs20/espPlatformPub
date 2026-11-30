#pragma once

// The board check the shared code calls (docs/contract.md, "Product headers"): whether a partition fits the flash that
// is there.  init() once in setup(); the getters from any task.

#include <esp_partition.h>

namespace board_status
{

// Reads the flash size once.
void init();

// True when `part` ends within the usable flash; false for nullptr.
bool partition_usable(const esp_partition_t *part);

} // namespace board_status
