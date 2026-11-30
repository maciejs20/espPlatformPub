#pragma once

// Events of the TF-Bus bus analysis: the parts the frame splitter cuts from
// the byte stream (tfbus_split.h), the transactions the tracker pairs from them (request + reply, tfbus_txn.h) and the
// bus errors both report, with the JSON names of the error kinds and the line error flags of the capture records.
//
// Plain values; the byte pointers point into the producer's buffers and are valid only during the call that hands
// the event over.  Pure logic, tested in test/native/diag/test_tfbus_analysis.  Any thread, one owner.

#include <cstddef>
#include <cstdint>

namespace diag_tfbus_analysis
{

// Line error flags of a part and of a frame record (byte 1 of the record), with the part kind bits of format 2.
namespace flag
{
constexpr uint8_t kFraming = 0x01;      // a UART framing error (a collision, a wrong rate or a cut character)
constexpr uint8_t kFifoOverflow = 0x04; // the UART hardware FIFO overflowed (bytes lost)
constexpr uint8_t kBufferFull = 0x08;   // the UART driver ring was full (bytes lost)
constexpr uint8_t kTruncated = 0x10;    // part kind Truncated: a frame start that never completed
constexpr uint8_t kBreak = 0x20;        // a break condition (line held low)
constexpr uint8_t kBadXor = 0x40;       // part kind BadXor: a frame of known length whose XOR byte is wrong
constexpr uint8_t kGarbage = 0x80;      // part kind Garbage: bytes that start no frame
constexpr uint8_t kLineMask = kFraming | kFifoOverflow | kBufferFull | kBreak;
} // namespace flag

// What the splitter cut from the byte stream.
enum class PartKind : uint8_t
{
  Frame = 0, // a complete TF-Bus frame with a correct XOR
  BadXor,    // a frame of known length whose XOR byte is wrong
  Truncated, // the start of a frame that did not complete (time-out, or the next frame began after a pause)
  Garbage,   // bytes that start no frame (no 0xAA, impossible header, collision rest)
};

// One part of the byte stream.
struct Part
{
  PartKind kind = PartKind::Frame;
  uint8_t flags = 0;               // line error flags (flag::kLineMask) seen while it was collected
  uint8_t len = 0;
  const uint8_t *bytes = nullptr;
  uint64_t start_us = 0;           // estimated start of the first byte (capture time)
  uint64_t end_us = 0;             // estimated end of the last byte
  uint32_t pause_us = 0;           // longest pause between two of its bytes (0 = none seen)
  bool after_idle = false;         // its first byte came after an idle line (a UART chunk that followed the receive
                                   // time-out); false = it followed the previous byte within the time-out
};

// Bus error kinds; every one is stored and counted.
enum class ErrorKind : uint8_t
{
  Framing = 0,      // UART framing error
  Break,            // UART break
  FifoOverflow,     // UART hardware FIFO overflow (bytes lost)
  BufferFull,       // UART driver ring full (bytes lost)
  BadXor,           // frame with a wrong XOR byte
  Truncated,        // frame start that did not complete
  Garbage,          // bytes that start no frame
  Collision,        // garbage while a broadcast request is open (several modules answering at once)
  MissingReply,     // no reply within the CLU reply time-out to a request that expects one
  LateReply,        // a reply after the reply time-out
  Retry,            // the master repeated a request that got no valid reply
  OrphanReply,      // a module reply without an open request
  ExtraReply,       // a second reply to an addressed request that is not a record frame
  BadLength,        // a reply whose length or layout does not fit the request
  ModuleNack,       // the module answered NACK `AA 00 00 AA`
  OneWireError,     // 1-Wire state record (0x0D) with state 0: sensor lost or read error
  OneWire85,        // 1-Wire state record (0x0D) with state 2: the sensor reads 85.0 °C (power-on value)
  DaliPowerFailure, // DALI state record (0x0E) with state 2: DALI bus power failure
};
constexpr std::size_t kErrorKinds = static_cast<std::size_t>(ErrorKind::DaliPowerFailure) + 1u;

// JSON name of `k` ("framing", "bad_xor", …); "?" outside the enum.
const char *error_name(ErrorKind k);

// One bus error with its context.
struct ErrorEvent
{
  ErrorKind kind = ErrorKind::Garbage;
  uint8_t detail = 0;              // kind specific: request code (MissingReply, LateReply, ModuleNack, BadLength,
                                   // ExtraReply), retry number 1, 2, … (Retry), sensor index (OneWire*), gear count
                                   // (DaliPowerFailure); 0 for the others
  uint64_t t_us = 0;               // capture time of the error
  const uint8_t *bytes = nullptr;  // the offending bytes (may be empty)
  uint8_t len = 0;
  const uint8_t *req = nullptr;    // the request before it (empty when none was seen)
  uint8_t req_len = 0;
  uint64_t req_end_us = 0;         // end of that request (valid when req_len != 0)
  uint8_t addr = 0;                // bus address of that request when it is addressed (1..254), else 0
  uint8_t hw = 0;                  // hwType of that address when learned, else 0
  uint8_t family = 0;              // inferred module family of that address (tfbus_modules.h Family), 0 = unknown
};

// One closed transaction: a master request and the first reply it got (or none), or a module broadcast.
struct Transaction
{
  const uint8_t *req = nullptr;
  uint8_t req_len = 0;
  const uint8_t *rep = nullptr;    // first valid reply; empty when none
  uint8_t rep_len = 0;
  uint8_t replies = 0;             // valid replies counted (the first included)
  bool damaged = false;            // a damaged part (bad XOR, truncated, garbage, line error) came instead of a reply
  uint8_t module = 0;              // hwType of the addressed module when known from SEEK + SETLOCADDR, else 0
  uint64_t req_end_us = 0;         // end of the request
  uint32_t latency_us = UINT32_MAX; // request end -> reply start; UINT32_MAX = no reply
  bool latency_bounded = false;    // the reply followed the request without an idle line in between (same UART
                                   // chunk): the gap is below the receive time-out (kRxTimeoutChars characters) and
                                   // not measurable, latency_us is then 0
  uint32_t pause_us = 0;           // longest pause inside the reply
};

} // namespace diag_tfbus_analysis
