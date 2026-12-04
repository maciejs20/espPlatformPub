#pragma once

// Board facts shared by every product of the platform: GPIO roles and capabilities, the pin table entry, chip, PSRAM
// type, network interfaces, the variant fields the build needs, the lookups over them (pin_of(), console_of(),
// net_offer()) and the concepts a product's board spec meets.  The product owns its specs and the structs built from
// these types: the product in its lib/core/board_spec (board_types.h), which checks them against the concepts by static_assert.
// A concept rather than a base struct of features: a product's positional kFeatures_<class> initializers keep their order
// and the parser of scripts/build/board_features.py keeps reading one flat struct (docs/architektura.md "Build
// targets").
//
// Only types and constexpr functions: use from any task.

#include <concepts>
#include <cstdint>

namespace board_model
{

// Hardware role of a GPIO.  A pin with a role is never a plugin pin (Role::None = free for
// plugins).  A pin of a board function has a role and is free only in the function's "gpio" mode.
enum class Role : uint8_t
{
  None = 0,   // free (no hardware role)
  LcdData,    // RGB LCD data line (line = D0..D15)
  LcdHsync,   // HSYNC
  LcdVsync,   // VSYNC
  LcdPclk,    // pixel clock
  LcdDe,      // data enable
  TouchInt,   // touch interrupt
  I2cSda,     // I2C SDA
  I2cScl,     // I2C SCL
  Uart0Tx,    // UART0 TXD (console)
  Uart0Rx,    // UART0 RXD (console)
  SdSpi,      // microSD (SPI) board function pin (line = kSdLine*)
  Rs485Tx,    // RS485 TXD through SP3485 (the chip drives it, not a GPIO)
  Rs485Rx,    // RS485 RXD through SP3485 (not a GPIO)
  UsbCan,     // USB D+/- or CAN TXD/RXD of a board CAN transceiver (unused, operator decision 2026-10-09)
  Button,     // push button on the board
  Strap,      // strapping pin reserved for boot
  UsbJtag,    // native USB-Serial-JTAG D+/-
  Psram,      // used by the PSRAM chip
  Eth,        // line of the Ethernet chip (bus, chip select, interrupt, reset; RMII lines by kEthLine*)
  ExpanderInt, // interrupt of an I2C expander of the board
  Rf433,      // 433 MHz receiver or transmitter
  Rs485De,    // RS485 DE//RE of the board transceiver (UART RTS in half-duplex mode; not a GPIO)
  RtcInt,     // interrupt of the board RTC chip
};

// Capabilities of a pin as a plugin channel (bit field).
using PinCap = uint16_t;
constexpr PinCap kCapNone = 0;
constexpr PinCap kCapDin = 1;      // digital input
constexpr PinCap kCapDout = 2;     // digital output
constexpr PinCap kCapAin = 4;      // analog input (ADC)
constexpr PinCap kCapOneWire = 8;  // 1-Wire bus (1-Wire plugin)
constexpr PinCap kCapUartTx = 16;  // UART TX of a plugin bus
constexpr PinCap kCapUartRx = 32;  // UART RX of a plugin bus
constexpr PinCap kCapI2c = 64;     // SDA or SCL of an own I2C bus
constexpr PinCap kCapNoPull = 128; // flag: the pin has no internal pull-up (input only)
// flag: the input reads low when active (an optocoupler input that pulls the pin to GND when its contact closes); the
// factory ESP32 configuration starts such a channel inverted (Z-794)
constexpr PinCap kCapActiveLow = 256;

// Lines of the SdSpi role (BoardPin::line).
constexpr uint8_t kSdLineMosi = 0;
constexpr uint8_t kSdLineSck = 1;
constexpr uint8_t kSdLineMiso = 2;
// Reserved pins of a board microSD socket the firmware does not drive: chip select and card detect.
constexpr uint8_t kSdLineCs = 3;
constexpr uint8_t kSdLineCd = 4;

// Lines of the Eth role on an RMII board (BoardPin::line): the fixed RMII data and control lines of the EMAC (TXD0/1,
// TX_EN, RXD0/1, CRS_DV; several pins share line 0), the PHY management clock and data, the 50 MHz reference clock.
constexpr uint8_t kEthLineRmii = 0;
constexpr uint8_t kEthLineMdc = 1;
constexpr uint8_t kEthLineMdio = 2;
constexpr uint8_t kEthLineClk = 3;
// Lines of the Eth role of an EthSpiW5500 interface: the SPI clock, MOSI, MISO and chip select (all four required),
// the chip interrupt and reset (optional; a missing one runs the driver without it).
constexpr uint8_t kEthLineSpiSclk = 4;
constexpr uint8_t kEthLineSpiMosi = 5;
constexpr uint8_t kEthLineSpiMiso = 6;
constexpr uint8_t kEthLineSpiCs = 7;
constexpr uint8_t kEthLineInt = 8;
constexpr uint8_t kEthLineRst = 9;

// One GPIO of the board table.
struct BoardPin
{
  uint8_t gpio;
  Role role;              // None = pin available to plugins (with caps)
  PinCap caps;            // capabilities when role == None
  bool strapping;         // boot pin: input only, warning in the web UI
  const char *connector;  // connector name shown in the web UI; empty when the pin has none
  const char *reason;     // role != None: Polish description for the web UI
  uint8_t line = 0;       // position within a multi-pin role (LcdData D0..D15, kSdLine*); else 0
  uint16_t ain_full_scale_mv = 0; // kCapAin: input voltage at full ADC scale (divider on the board); 0 = none
};

// Chip family of the board.
enum class Chip : uint8_t
{
  Esp32,
  Esp32S3,
  Esp32P4,
};

// True when the flash calls of a task need the flash I/O task (src/core/flash_io, op. 2026-12-04, Z-1014): on a plain
// ESP32 every flash operation disables the cache and asserts on a PSRAM stack, so a board of that chip with any task
// stack in PSRAM (`psram_stacks`) routes them.  The ESP32-S3 SDK runs code and constants from PSRAM
// (SPIRAM_FETCH_INSTRUCTIONS and SPIRAM_RODATA), so its flash driver never disables the cache
// (SPI_FLASH_CACHE_NO_DISABLE, spi_flash_os_func_app.c:29) and calls flash directly.
constexpr bool flash_proxy(Chip chip, bool psram_stacks)
{
  return chip == Chip::Esp32 && psram_stacks;
}

// PSRAM of a module variant.
enum class PsramType : uint8_t
{
  None,
  Quad,
  Octal,
};

// Kind of a network interface.
enum class NetKind : uint8_t
{
  WifiNative,
  WifiHosted,
  EthSpiW5500, // a W5500 on SPI: driver src/net/link/eth_w5500.cpp, feature eth_spi (validate() rule 3)
  EthRmii, // the EMAC of the ESP32 with an RMII PHY
};

// Ethernet PHY chip of an RMII interface.
enum class EthPhy : uint8_t
{
  None,
  Lan8720,
};

// Source of the 50 MHz RMII reference clock.
enum class EthClock : uint8_t
{
  None,
  Gpio0In,
  Gpio16Out,
  Gpio17Out,
};

// One network interface of the board (the pins of an Ethernet chip are the pins with Role::Eth).  The PHY fields
// describe an EthRmii interface (PHY chip, its management address, the PHY power pin, -1 none, and the clock
// source); `spi_mhz` is the SPI clock of an EthSpiW5500 interface.  Every other kind keeps the defaults.
struct NetIf
{
  NetKind kind;
  EthPhy phy = EthPhy::None;
  uint8_t phy_addr = 0;
  int8_t power_gpio = -1;
  EthClock clock = EthClock::None;
  uint8_t spi_mhz = 0; // SPI clock [MHz] of an EthSpiW5500 interface, 0 for the other kinds
};

// The fields every product's board image has first, in this order: module variant id, flash and PSRAM size, PSRAM
// type, OTA slots, app slot and file system size.  A product appends its own fields in a derived struct and keeps the
// flat initializer of its specs (brace elision over this aggregate).
struct VariantBase
{
  const char *id;
  uint32_t flash_bytes, psram_bytes;
  PsramType psram;
  bool ota;
  uint32_t app_slot_bytes, fs_bytes;
};

// Feature switches platform code reads: the product's own features struct has at least these bool fields, by name and
// in any position.
template <typename F>
concept PlatformFeatures = requires(const F &f) {
  { f.wifi } -> std::convertible_to<bool>;
  { f.ethernet } -> std::convertible_to<bool>;
  { f.eth_spi } -> std::convertible_to<bool>;
  { f.usb_console } -> std::convertible_to<bool>;
  { f.psram } -> std::convertible_to<bool>;
  { f.rtc } -> std::convertible_to<bool>;
  { f.mqtt_tls } -> std::convertible_to<bool>;
};

// What the lookups and platform code read from the product's board spec.
template <typename S>
concept PlatformSpec = requires(const S &s) {
  { s.chip } -> std::convertible_to<Chip>;
  { *s.pins } -> std::convertible_to<const BoardPin &>;
  { s.pin_count } -> std::convertible_to<uint8_t>;
  { *s.netifs } -> std::convertible_to<const NetIf &>;
  { s.netif_count } -> std::convertible_to<uint8_t>;
  { *s.variants } -> std::convertible_to<const VariantBase &>;
  { s.variant_count } -> std::convertible_to<uint8_t>;
  requires PlatformFeatures<decltype(s.features)>;
};

// Returns the GPIO of the pin with `role` and `line` (0xFF when the table has none).
template <PlatformSpec S> constexpr uint8_t pin_of(const S &spec, Role role, uint8_t line = 0)
{
  for (uint8_t i = 0; i < spec.pin_count; ++i)
  {
    if (spec.pins[i].role == role && spec.pins[i].line == line)
    {
      return spec.pins[i].gpio;
    }
  }
  return 0xFF;
}

// Log console of a board (src/core/log.cpp): none, UART0 (the UART0 console pins of the table) or the native
// USB-Serial-JTAG port (Features::usb_console, operator 2026-10-27, Z-792).
enum class Console : uint8_t
{
  None,
  Uart0,
  UsbJtag,
};

// Returns the log console of `spec`: UsbJtag when the usb_console feature is on, else Uart0 when the table has both
// UART0 console pins (Uart0Tx, Uart0Rx), else None.
template <PlatformSpec S> constexpr Console console_of(const S &spec)
{
  if (spec.features.usb_console)
  {
    return Console::UsbJtag;
  }
  return pin_of(spec, Role::Uart0Tx) != 0xFF && pin_of(spec, Role::Uart0Rx) != 0xFF ? Console::Uart0 : Console::None;
}

// Network choices of a board: its "net" object of /api/status and the validation of net_uplink / ap_mode.
struct NetOffer
{
  bool eth = false;
  bool wifi = false;
  bool ap_fallback = false;
  bool ap_service = false;
  bool ap_off = false;
};

// Choices of `spec`: an Ethernet board offers the uplink "eth" and the AP mode "service" (Wi-Fi refused), every other
// board "wifi" with "fallback" and "off".  An Ethernet interface counts only while the board's feature `ethernet` is
// on (a board whose Ethernet driver is not there yet is a Wi-Fi board).  Without the feature `wifi` there is no
// station and no "fallback"; "service" stays on an Ethernet board (service mode without the AP: CLU waits for an
// Ethernet address).
template <PlatformSpec S> constexpr NetOffer net_offer(const S &spec)
{
  NetOffer o;
  for (uint8_t i = 0; spec.features.ethernet && i < spec.netif_count; ++i)
  {
    const NetKind kind = spec.netifs[i].kind;
    o.eth = o.eth || kind == NetKind::EthSpiW5500 || kind == NetKind::EthRmii;
  }
  o.wifi = !o.eth && spec.features.wifi;
  o.ap_service = o.eth;
  o.ap_fallback = o.wifi;
  o.ap_off = !o.eth;
  return o;
}

} // namespace board_model
