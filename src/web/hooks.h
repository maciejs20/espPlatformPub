#pragma once

// Link-time hooks of the shared web code (Z-927): declared here, defined by the product (src/web/product_hooks.cpp in
// the first product), so a missing hook is a link error and no table costs RAM.  The OTA hooks, which a product may
// leave empty, are inline in the product header web/ota_product.h instead.
//
// Threads: httpd handlers only.

#include <ArduinoJson.h>

#include "web/json_reply.h"

namespace web
{

// Shows the firmware upload progress `percent` (0-100) to the user.
void upload_progress(int percent);

// Shows the end of the firmware upload to the user, `ok` true on success.
void upload_finished(bool ok);

// `on` true: the device neither sleeps during an upload nor stays with its screen off; false lifts the sleep inhibit.
void upload_inhibit_sleep(bool on);

// Sends the section of the product's own memory pool in the GET /api/memory reply `r`, if the product has one.
void memory_extra_pool(JsonReply &r);

// Adds the product's own object memory figures to the GET /api/memory reply under construction in `doc`.
void memory_extra_objects(JsonDocument &doc);

} // namespace web
