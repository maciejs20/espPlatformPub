#pragma once

// The fixture board: an ESP32-S3 module with 16 MB flash, 8 MB octal PSRAM, Wi-Fi and a W5500 on SPI, so that both
// network drivers of the shared code compile.  Never flashed; the pin numbers only have to be valid.

#include "board_types.h"

namespace board_spec::fixture_s3
{

using namespace board_model;

// UART0 console and the W5500 lines.
inline constexpr BoardPin kPins[] = {
    {43, Role::Uart0Tx, kCapNone, false, "", "konsola"},
    {44, Role::Uart0Rx, kCapNone, false, "", "konsola"},
    {12, Role::Eth, kCapNone, false, "", "W5500", kEthLineSpiSclk},
    {11, Role::Eth, kCapNone, false, "", "W5500", kEthLineSpiMosi},
    {13, Role::Eth, kCapNone, false, "", "W5500", kEthLineSpiMiso},
    {10, Role::Eth, kCapNone, false, "", "W5500", kEthLineSpiCs},
    {9, Role::Eth, kCapNone, false, "", "W5500", kEthLineInt},
    {14, Role::Eth, kCapNone, false, "", "W5500", kEthLineRst},
};

// Network interfaces.
inline constexpr NetIf kNetifs[] = {
    {NetKind::WifiNative},
    {NetKind::EthSpiW5500, EthPhy::None, 0, -1, EthClock::None, 20},
};

// Wi-Fi, Ethernet on SPI, PSRAM.  Order of board_types.h: wifi ethernet eth_spi usb_console psram rtc mqtt_tls.
inline constexpr Features kFeatures_full{true, true, true, false, true, false, false};

// Log tail kept across a software restart.
inline constexpr Limits kLimits_full{{2048}};

// The only variant.
inline constexpr Variant kVariant_n16r8{"n16r8", 16777216, 8388608, PsramType::Octal, true,
                                        5242880, 5242880};
inline constexpr Variant kVariants[] = {kVariant_n16r8};

// The board.
inline constexpr BoardSpec kBoard{"fixture-s3", Chip::Esp32S3,   kPins,     8,
                                  kNetifs,      2,              kVariants, 1,
                                  kFeatures_full};

} // namespace board_spec::fixture_s3
