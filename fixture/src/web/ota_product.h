#pragma once

// Product part of the firmware upload (docs/contract.md, "Hooks"): no decision of its own.  httpd handler of POST
// /api/ota only.

#include <esp_err.h>
#include <esp_http_server.h>

#include <cstddef>
#include <cstdint>

#include "firmware_marker.h"
#include "web/ota_texts.h"

namespace web
{

// Refusal texts of the upload: the neutral defaults.
inline constexpr OtaTexts kOtaTexts{};

// Sees every received chunk of the image; offset 0 starts a new image.
inline void ota_hook_chunk(const std::uint8_t *, std::size_t, std::size_t)
{
}

// One decision on a whole written image the board check accepted: true goes on.
inline bool ota_hook_accept(httpd_req_t *, fwmarker::Verdict, esp_err_t &)
{
  return true;
}

} // namespace web
