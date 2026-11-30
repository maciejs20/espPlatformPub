#pragma once

// Internal memory figures shared by GET /api/status ("memory"), GET /api/memory and GET /health/ready ("memory")
// (LITE stage 4c, docs/api.md): the same keys on every board.  Internal to web/: api_memory_figures.cpp defines it.
// Called from httpd handlers only.

#include <ArduinoJson.h>

namespace web
{

// Writes into `o`: internal_free, internal_min_free, internal_largest (the supervisor's periodic heap walk, every
// cfg::kHeapBlockCheckPeriodMs), the thresholds of the board spec (internal_free_limit, internal_largest_limit,
// stack_limit), heap_low (the supervisor's shortage state) and stack_low (any supervised task or httpd below
// stack_limit, from the supervisor's stack check).
void fill_internal_memory(JsonObject o);

} // namespace web
