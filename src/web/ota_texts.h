#pragma once

// Refusal texts of the firmware upload (web/ota.cpp): the fields are neutral English, a product replaces them in its
// `web::kOtaTexts` (web/ota_product.h, docs/contract.md "Hooks").  Read-only data, any task.

namespace web
{

// One text per refusal of POST /api/ota.
struct OtaTexts
{
  const char *too_short = "file too short";                                   // shorter than the image headers
  const char *bad_header = "not an ESP firmware image (bad header)";          // wrong image magic
  const char *no_app_desc = "no application description in the image";        // wrong app description magic
  const char *write_failed = "writing the image to flash failed";             // esp_ota_write
  const char *corrupt = "damaged image (checksum)";                           // esp_ota_end, validation failed
  const char *check_failed = "image refused by the check";                    // esp_ota_end, another error
  const char *boot_failed = "could not set the new image to start";           // esp_ota_set_boot_partition
  const char *no_length = "no Content-Length";                                // 411
  const char *no_partition = "no OTA partition";                              // no next update slot
  const char *too_big = "image larger than the OTA slot";                     // 413
  const char *busy = "an update is already running";                          // 409, one upload at a time
  const char *no_memory = "out of memory";                                    // chunk buffer
  const char *begin_failed = "could not prepare the OTA slot";                // esp_ota_begin
  const char *no_marker = "image is not firmware of this device (no marker; ?force=1 to force)"; // 400, field "force"
};

} // namespace web
