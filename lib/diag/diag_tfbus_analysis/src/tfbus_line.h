#pragma once

// Line facts of the TF-Bus: the fixed line format, the character timing derived from it, the UART receive time-out of
// a passive receiver and the end time of a UART chunk.
//
// The line is 115200 baud, 8 data bits, no parity, 1 stop bit: the module firmware sets it (tfbus2-protocol.md:20,
// io-module-din-8.md:36, digital-in-fm.md:47) and the 24-module bus capture of 2026-10-23 confirmed it on a real
// controller (Z-804 closed), so it is a constant, not a setting.
//
// Constants and one pure function: any thread.  Tested in test/native/diag/test_tfbus_analysis.

#include <cstdint>

namespace diag_tfbus_analysis
{

// Line format of every TF-Bus source (see the file comment).
constexpr uint32_t kBaud = 115200;
constexpr uint8_t kDataBits = 8;
constexpr uint8_t kStopBits = 1;
// Bits of one character: start bit, 8 data bits, no parity bit, 1 stop bit.
constexpr uint8_t kBitsPerChar = 1u + kDataBits + kStopBits;
// Time of one character in nanoseconds (rounded down): 86 805 ns at 115200 baud.
constexpr uint32_t kCharNs = static_cast<uint32_t>(static_cast<uint64_t>(kBitsPerChar) * 1000000000ull / kBaud);
// Receive time-out of the UART in characters: the idle time after which the driver hands over the bytes it holds
// (a UART_DATA event with the time-out flag).  It only wakes the receive task and marks the line as idle for a
// resync hint; frames end by their length and XOR (tfbus_split.h), never at this gap.  4 characters = 347 µs, the
// character time-out of the modules themselves (tfbus2-protocol.md §5: 3.5–4.5 characters).
constexpr uint8_t kRxTimeoutChars = 4;

// Estimated time (µs) at which the last byte of a UART chunk ended, from the time `event_us` the receive task took
// its event: a chunk the receive time-out ended (`timeout_flag`) lay kRxTimeoutChars characters idle before the
// event, a chunk of the FIFO threshold ended at the event.  Never below 0.
uint64_t chunk_end_us(uint64_t event_us, bool timeout_flag);

} // namespace diag_tfbus_analysis
