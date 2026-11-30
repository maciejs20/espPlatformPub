#pragma once

// Wersja firmware (z CHANGELOG.md), czas źródeł i hash gita – generowane
// przez scripts/build/version_info.py przy każdej kompilacji.
//
// build_time() to najpóźniejsza modyfikacja plików źródłowych, nie chwila
// kompilacji: ten sam kod daje ten sam obraz (i ten sam SHA aplikacji).
// Constant data only: call from any task.

#include <array>
#include <cstddef>

#include "board_check.h"
#include "bsp/board.h"
#include "firmware_marker.h"

namespace build_info
{

const char *version();    // np. "0.1.0"
const char *build_time(); // np. "2026-10-04 12:00 +0200"
const char *git_rev();    // np. "8f49b5e-dirty", "nogit"


// Size (with the NUL) of the firmware marker of this board and variant.
inline constexpr size_t kFirmwareMarkerSize = fwmarker::marker_size(
    board::kSpec.id, board::kVariant.id, board_model::chip_name(board::kSpec.chip));
// Firmware marker of this project, board and variant ("#FW:TOUCH-PANEL:board=<id>;variant=<v>;chip=<c>#",
// lib/web/stream_scan/src/firmware_marker.h), built at compile time from the board spec.  It is in the image
// (section .rodata_custom_desc, within the first 4096 bytes since 0.30.0, so the USB board check reads one sector),
// so POST /api/ota (web/ota.cpp) can refuse an image of another project, board or variant.
extern const std::array<char, kFirmwareMarkerSize> kFirmwareMarker;
// Length of the marker without the NUL.
size_t firmware_marker_len();

} // namespace build_info
