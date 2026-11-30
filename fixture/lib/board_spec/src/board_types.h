#pragma once

// Board types of the fixture product (docs/contract.md, "Board spec"): the structs a product builds from board_base.h,
// with no field beyond what the shared code reads.  Parsed by scripts/build/board_features.py.  Constants only.

#include <cstdint>

#include "board_base.h"

namespace board_model
{

// The seven feature switches of the shared code, as one flat struct of bools.
struct Features
{
  bool wifi, ethernet, eth_spi, usb_console, psram, rtc, mqtt_tls;
};
static_assert(PlatformFeatures<Features>, "Features lacks a switch the shared code reads");

// Sizes the shared code reads from the board.
struct Buffers
{
  uint32_t log_tail_bytes;
};

// Limits of the board.
struct Limits
{
  Buffers buffers;
};

// One module variant: only the common fields.
struct Variant : VariantBase
{
};

// The whole board.
struct BoardSpec
{
  const char *id;
  Chip chip;
  const BoardPin *pins;
  uint8_t pin_count;
  const NetIf *netifs;
  uint8_t netif_count;
  const Variant *variants;
  uint8_t variant_count;
  Features features;
};
static_assert(PlatformSpec<BoardSpec>, "BoardSpec lacks a field the shared code reads");

// Memory placement the shared code reads through board::kPlacement.
struct Placement
{
  bool psram_first;
  bool log_boot_steps;
};

} // namespace board_model
