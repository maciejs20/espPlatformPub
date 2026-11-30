#pragma once

// Clock of the device in the web API (since espPlatform 0.12.0, docs/contract.md 7.3): the time status object a
// product puts into its status reply, and the "sync now" route.  httpd task.

#include <ArduinoJson.h>

namespace web
{

// Fills `o` with the clock state: "synced" (bool), "source" (core_clock::time_source_name()), "local"
// ("YYYY-MM-DD HH:MM:SS" in the configured zone, only while synced), "epoch" (Unix time now, 0 = not synchronised) and
// "last_sync_epoch" (Unix time of the last SNTP answer since boot, 0 = none).  Any task that may read net::status().
void fill_time_status(JsonObject o);

} // namespace web
