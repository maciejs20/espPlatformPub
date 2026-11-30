#pragma once

// What the shared code calls of a product's board check: the chip name of the firmware marker and the chip check of an
// uploaded image (docs/contract.md, "Board spec").  Constexpr and inline: any task.

#include <cstdint>

#include "board_types.h"

namespace board_model
{

// Name of `chip` in the firmware marker.
constexpr const char *chip_name(Chip chip)
{
  switch (chip)
  {
  case Chip::Esp32:
    return "esp32";
  case Chip::Esp32S3:
    return "esp32s3";
  case Chip::Esp32P4:
    return "esp32p4";
  }
  return "?";
}

// nullptr when the chip id of an uploaded image equals the id of the running build, else the refusal shown to the user.
inline const char *image_chip_refusal(uint16_t image_chip_id, uint16_t build_chip_id)
{
  return image_chip_id == build_chip_id ? nullptr : "obraz dla innego układu";
}

} // namespace board_model
