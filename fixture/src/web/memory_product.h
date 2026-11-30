#pragma once

// Product part of GET /api/memory (docs/contract.md, "Hooks"): the fixture has no partition of its own.
// httpd handlers.

#include <ArduinoJson.h>

#include <cstdint>

#include "web/json_reply.h"

namespace web
{

// Bytes of data read from flash instead of the firmware rodata.
inline std::uint32_t memory_moved_rodata_bytes()
{
  return 0;
}

// When `label` is a partition of the product: fills its row and returns true.
inline bool memory_fill_partition(JsonObject, const char *)
{
  return false;
}

// Sends the product's own objects of the "flash" section.
inline void memory_extra_flash(JsonReply &)
{
}

} // namespace web
