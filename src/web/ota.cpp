// Firmware update over the web: POST /api/ota (body = raw firmware.bin).
//
// Steps (every error stops and leaves the running firmware unchanged):
//  1. authentication, size from Content-Length (must fit the slot), one upload at a time with the assets upload
//     (upload_stream.h),
//  2. first chunk: ESP image header (magic, chip of the running build)
//     and the app description (esp_app_desc_t),
//  3. streamed write with esp_ota_write() - the flash is erased sector by sector on the way
//     (OTA_WITH_SEQUENTIAL_WRITES), so the screen and the network do not stall for seconds as with an erase of the
//     whole slot up front,
//  4. the image must hold the firmware marker of this project (build_info, firmware_marker.h): without it 400
//     (?force=1 skips only this), a marker of another board or variant always 409 (force does not help),
//  5. esp_ota_end() checks the checksum / SHA-256, then the boot partition changes and the panel restarts after the
//     answer,
//  6. after the restart the new firmware is "pending verify" - the supervisor confirms it after a good start, else
//     the bootloader returns to the old one.
// Meanwhile: power management does not put the panel to sleep, the screen shows the progress (web/hooks.h).  The
// product sees every chunk and may refuse the whole image before step 5 (web/ota_product.h, Z-927).

#include <esp_app_desc.h>
#include <esp_app_format.h>
#include <esp_ota_ops.h>

#include <cstdio>
#include <cstring>
#include <memory>

#include "core/flash_writes.h"
#include "app/app_config.h"
#include "bsp/board.h"
#include "board_check.h"
#include "core/build_info.h"
#include "core/log.h"
#include "core/supervisor.h"
#include "firmware_marker.h"
#include "web/http_util.h"
#include "web/ota_product.h"
#include "web/ota_texts.h"
#include "web/routes.h"
#include "web/upload_stream.h"
#include "core/psram.h"

namespace web
{

namespace
{

constexpr const char *kTag = "ota";
// Image header, first segment header and app description: what validate_header() reads.
constexpr size_t kMinImageBytes =
    sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t);
// Room for the refusal text of an image for another board (two board and variant ids).
constexpr size_t kOtherBoardTextMax = 160;
// Checks the first chunk of an image: length, ESP image magic, chip ESP32-S3 and the app description.
// Returns nullptr when it is valid, else the reason for the operator (kOtaTexts or the chip check).
const char *validate_header(const uint8_t *data, size_t n)
{
  if (n < kMinImageBytes)
  {
    return kOtaTexts.too_short;
  }
  esp_image_header_t img;
  std::memcpy(&img, data, sizeof(img));
  if (img.magic != ESP_IMAGE_HEADER_MAGIC)
  {
    return kOtaTexts.bad_header;
  }
  // The running build's chip, so every target (ESP32, ESP32-S3, ESP32-P4) takes its own images.
  const char *chip_refusal =
      board_model::image_chip_refusal(static_cast<uint16_t>(img.chip_id), CONFIG_IDF_FIRMWARE_CHIP_ID);
  if (chip_refusal != nullptr)
  {
    return chip_refusal;
  }
  esp_app_desc_t desc;
  std::memcpy(&desc, data + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t), sizeof(desc));
  if (desc.magic_word != ESP_APP_DESC_MAGIC_WORD)
  {
    return kOtaTexts.no_app_desc;
  }
  desc.version[sizeof(desc.version) - 1] = '\0';
  desc.idf_ver[sizeof(desc.idf_ver) - 1] = '\0';
  LOGI(kTag, "image: app version '%s', IDF %s", desc.version, desc.idf_ver);
  return nullptr;
}

// Open OTA handle of the handler: aborted on every exit unless esp_ota_end() took it over.
struct OtaHandle
{
  // Default: no handle.
  OtaHandle() = default;
  // Aborts a handle that is still open.
  ~OtaHandle()
  {
    if (handle_ != 0)
    {
      esp_ota_abort(handle_);
    }
  }
  OtaHandle(const OtaHandle &) = delete;
  OtaHandle &operator=(const OtaHandle &) = delete;

  esp_ota_handle_t handle_ = 0;
};

// Logs the rejection and sends it to the client with `status`; `field` names what the client can change
// ("force" for the missing project marker, "board" for an image of another board).  The unread rest of the body is
// dropped first (drop_unread_body), so a refusal before the image arrived does not leave megabytes for the server to
// read outside the handler.  Returns the send result.
esp_err_t fail(httpd_req_t *req, int status, const char *msg, const char *field = nullptr)
{
  drop_unread_body(req);
  return upload_fail(req, status, msg, field);
}

// Rejection after a failed ESP-IDF call: the product's `what` with the IDF error name in brackets; the body dropped
// as in fail().
esp_err_t fail_idf(httpd_req_t *req, int status, const char *what, esp_err_t err)
{
  drop_unread_body(req);
  return upload_fail_idf(req, status, what, err);
}

// Receives the whole body of `total` bytes chunk by chunk, checks the header of the first chunk, feeds
// the project marker reader and writes every chunk to the OTA slot of `ota`.  Returns true when the
// whole image was written; false when a response is already sent (or the client vanished), `result` then
// holds what the handler returns.  httpd task.
bool receive_image(httpd_req_t *req, UploadSession &session, OtaHandle &ota, uint8_t *buf, size_t total,
                   fwmarker::Reader &marker, supervisor::WdtRequestGuard &wdt, esp_err_t &result)
{
  size_t received = 0;
  bool header_checked = false;
  while (received < total)
  {
    size_t fill = 0;
    const Recv r = receive_chunk(req, buf, received, total, fill, wdt);
    if (r != Recv::Ok)
    {
      result = upload_recv_failed(req, r);
      return false;
    }
    const char *why = header_checked ? nullptr : validate_header(buf, fill);
    if (why != nullptr)
    {
      result = fail(req, 400, why);
      return false;
    }
    header_checked = true;
    marker.feed(buf, fill);
    ota_hook_chunk(buf, fill, received);
    const esp_err_t err = esp_ota_write(ota.handle_, buf, fill);
    if (err != ESP_OK)
    {
      result = fail_idf(req, 500, kOtaTexts.write_failed, err);
      return false;
    }
    received += fill;
    // Each chunk erases and writes flash: recorded so a product can tell a timing gap caused by it.
    flash_writes::note("ota", fill);
    session.progress(received, total);
  }
  return true;
}

// Finishes the written image of `ota`: esp_ota_end (checksum / SHA-256) and the new boot partition `part`.
// Returns true on success; false with the rejection sent and its send result in `result`.  httpd task.
bool finish_image(httpd_req_t *req, OtaHandle &ota, const esp_partition_t *part, esp_err_t &result)
{
  esp_err_t err = esp_ota_end(ota.handle_);
  ota.handle_ = 0; // esp_ota_end frees the handle also on an error
  if (err != ESP_OK)
  {
    result = err == ESP_ERR_OTA_VALIDATE_FAILED ? fail(req, 400, kOtaTexts.corrupt)
                                                 : fail_idf(req, 400, kOtaTexts.check_failed, err);
    return false;
  }
  err = esp_ota_set_boot_partition(part);
  if (err != ESP_OK)
  {
    result = fail_idf(req, 500, kOtaTexts.boot_failed, err);
    return false;
  }
  return true;
}

// Checks the request before anything is written: Content-Length present and within the next OTA slot.
// Returns the slot; null with the rejection sent and its send result in `result`.  httpd task.
const esp_partition_t *check_request(httpd_req_t *req, size_t total, esp_err_t &result)
{
  const esp_partition_t *part = esp_ota_get_next_update_partition(nullptr);
  if (total == 0)
  {
    result = fail(req, 411, kOtaTexts.no_length);
    return nullptr;
  }
  if (part == nullptr)
  {
    result = fail(req, 500, kOtaTexts.no_partition);
    return nullptr;
  }
  if (total > part->size)
  {
    result = fail(req, 413, kOtaTexts.too_big);
    return nullptr;
  }
  return part;
}

// POST /api/ota (task httpd): receives the image in chunks with the watchdog fed, checks it, writes
// it to the next OTA slot and restarts after the answer.  Every rejection leaves the running firmware
// as it is.
esp_err_t handle_ota(httpd_req_t *req)
{
  if (!require_auth(req))
  {
    return ESP_OK;
  }
  if (!upload_try_begin())
  {
    drop_unread_body(req);
    return send_error(req, 409, kOtaTexts.busy);
  }
  UploadSession session(true);
  supervisor::WdtRequestGuard wdt("http_ota");
  OtaHandle ota;

  const size_t total = req->content_len;
  const bool force = query_flag(req, "force");
  esp_err_t result = ESP_OK;
  const esp_partition_t *part = check_request(req, total, result);
  if (part == nullptr)
  {
    return result;
  }
  LOGI(kTag, "receiving %u B into %s%s", static_cast<unsigned>(total), part->label, force ? " (force)" : "");

  // Chunk buffer of the receive (plain new: above cfg::kMallocExtmemThreshold it comes from PSRAM).
  std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[cfg::kOtaChunkBytes]);
  if (!buf)
  {
    return fail(req, 500, kOtaTexts.no_memory);
  }
  const esp_err_t err = esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &ota.handle_);
  if (err != ESP_OK)
  {
    ota.handle_ = 0;
    return fail_idf(req, 500, kOtaTexts.begin_failed, err);
  }

  fwmarker::Reader marker;
  if (!receive_image(req, session, ota, buf.get(), total, marker, wdt, result))
  {
    return result;
  }
  const fwmarker::Verdict verdict = fwmarker::judge(marker, board::kSpec.id, board::kVariant.id);
  if (verdict == fwmarker::Verdict::OtherBoard)
  {
    // Another board or variant would not start (other pins, partitions): force does not skip this check.
    char text[kOtherBoardTextMax];
    fwmarker::format_other_board(marker.identity(), board::kSpec.id, board::kVariant.id, text, sizeof text);
    return fail(req, 409, text, "board");
  }
  if (verdict == fwmarker::Verdict::Missing && !force)
  {
    // "force" tells the page that only this check can be skipped ("Wgraj mimo to").
    return fail(req, 400, kOtaTexts.no_marker, "force");
  }
  if (!ota_hook_accept(req, verdict, result))
  {
    return result;
  }
  if (!finish_image(req, ota, part, result))
  {
    return result;
  }

  session.succeeded(true);
  LOGI(kTag, "update written and verified (%u B), restarting", static_cast<unsigned>(total));
  JsonDocument doc(psram::json());
  doc["ok"] = true;
  doc["bytes"] = total;
  doc["partition"] = static_cast<const char *>(part->label);
  send_json(req, 200, doc);
  supervisor::restart_later(supervisor::RestartReason::Ota, cfg::kRestartDelayAfterResponseMs);
  return ESP_OK;
}

} // namespace

// Registers POST /api/ota on the server (called from the route registration before the page files).
void register_ota(httpd_handle_t server)
{
  static const httpd_uri_t ota = {"/api/ota", HTTP_POST, handle_ota, nullptr};
  register_route(server, ota);
}

} // namespace web
