#pragma once

// TF-Bus frame facts the bus analysis needs: frame bytes, request codes, the request length lists of the module
// parsers and of the SmartPanel, and the XOR check (sources: TF2 §2.1–§2.2, IO8 `g_known_req_len`, DFM
// `k_tfb_known_codes` 0x5a48, SP `tfb_rx_byte` 0x64d8).  A product with a link layer of its own for the same bus keeps
// its values equal to these with a native test of its own (the "link" names below are that layer's names).
//
// Constants and pure functions only: any thread.

#include <array>
#include <cstddef>
#include <cstdint>

namespace diag_tfbus_analysis::tf
{

// Frame bytes (tfbus_link kSync, kReplyAddress, kBroadcast, kFrameCapacity, kLenNack, kLenAck).
constexpr uint8_t kSync = 0xAA;
constexpr uint8_t kReplyAddress = 0x00;
constexpr uint8_t kBroadcast = 0xFF;
constexpr std::size_t kFrameCapacity = 32;
constexpr uint8_t kLenNack = 0x00;
constexpr uint8_t kLenAck = 0x01;

// Request codes (tfbus_link kCode*).
constexpr uint8_t kCodePing = 0x01;
constexpr uint8_t kCodeSetLocAddr = 0x02;
constexpr uint8_t kCodeCheckSerial = 0x03;
constexpr uint8_t kCodeStatus = 0x04;
constexpr uint8_t kCodeGetSerial = 0x05;
constexpr uint8_t kCodeReset = 0x07;
constexpr uint8_t kCodeSeek = 0x08;
constexpr uint8_t kCodeOneWireDisc = 0x0A;
constexpr uint8_t kCodeForceGetStatus = 0x0B;
constexpr uint8_t kCodeRecordsAlt = 0x10;
constexpr uint8_t kCodeVoltageType = 0x19;
constexpr uint8_t kCodeForceAsk = 0x2A;
constexpr uint8_t kCodeRecords = 0xF0;
constexpr uint8_t kCodeDlEvent = 0xF1;
constexpr uint8_t kCodeGetVersion = 0xF9;
constexpr uint8_t kCodeBoot = 0xFD;

// A request code with the payload length the module reads after it.
struct CodeLen
{
  uint8_t code;
  uint8_t len;
};

// The 22 codes every code base A/C module frames (tfbus_link kKnownList).
inline constexpr std::array<CodeLen, 22> kKnownList{{{0x07, 0}, {0x02, 5}, {0x08, 0}, {0x2A, 0}, {0x04, 0}, {0xF9, 0},
                                                     {0xFA, 0}, {0xFB, 21}, {0xFC, 0}, {0xFE, 3}, {0xFD, 3}, {0x30, 22},
                                                     {0x31, 22}, {0x01, 0}, {0x05, 0}, {0x06, 0}, {0x0A, 0}, {0x26, 3},
                                                     {0x27, 3}, {0x16, 4}, {0x0B, 0}, {0xF1, 3}}};

// The 16 codes the SmartPanel frames (tfbus_link kSmartPanelCodes).
inline constexpr std::array<CodeLen, 16> kSmartPanelCodes{{{0x01, 0},
                                                           {0x02, 5},
                                                           {0x03, 8},
                                                           {0x04, 0},
                                                           {0x05, 0},
                                                           {0x06, 0},
                                                           {0x07, 0},
                                                           {0x08, 0},
                                                           {0x11, 1},
                                                           {0x12, 1},
                                                           {0x16, 4},
                                                           {0x17, 3},
                                                           {0x18, 3},
                                                           {0x30, 22},
                                                           {0x31, 22},
                                                           {0xF9, 0}}};

// Payload length of `code` in `table`, or -1 when the table does not hold the code.
template <std::size_t N> constexpr int table_len(const std::array<CodeLen, N> &table, uint8_t code) noexcept
{
  for (const CodeLen &entry : table)
  {
    if (entry.code == code)
    {
      return entry.len;
    }
  }
  return -1;
}

// True when the last of the `len` bytes at `data` is the XOR of the bytes before it (AA included); false for len 0.
constexpr bool xor_ok(const uint8_t *data, std::size_t len) noexcept
{
  if (len == 0)
  {
    return false;
  }
  uint8_t acc = 0;
  for (std::size_t i = 0; i + 1u < len; ++i)
  {
    acc = static_cast<uint8_t>(acc ^ data[i]);
  }
  return data[len - 1u] == acc;
}

} // namespace diag_tfbus_analysis::tf
