#pragma once

// TF-Bus frame knowledge of the bus analysis: where a frame in the byte stream ends (by
// its length and XOR, never by a pause), which requests expect a reply, what reply each request allows, and which
// module replies report an error.  The frame bytes, request codes and length tables are those of tfbus_facts.h;
// the analysis only combines them for a passive observer of every module type.
//
// Frame end (tfbus2-protocol.md §2, the 24-module bus capture of 2026-10-23):
//   - module reply `AA 00 L data[L-1] XOR`: 4 bytes for L = 0 / 1 (NACK / ACK), else L + 3 bytes;
//   - master record frame (0xF0, 0x10) `AA addr code dataCount … XOR`: dataCount + 4 bytes;
//   - other master frames `AA addr code payload XOR`: the payload length of the code from the module parsers' list
//     (kKnownList, IO8/DFM) or the SmartPanel's list (kSmartPanelCodes) for the codes only it frames,
//     except 0x11 / 0x12, which CLU 5.13.02 also sends with a record payload (tfbus2-protocol.md §7); a code without
//     a known length ends at the shortest length whose XOR matches;
//   - a known length whose XOR fails ends at a shorter length whose XOR matches when there is one (a wrong table
//     entry must not swallow the next frame), else it is a frame with a bad XOR.
//
// Pure functions, tested in test/native/diag/test_tfbus_analysis.  Any thread.

#include <cstddef>
#include <cstdint>

#include "tfbus_events.h"
#include "tfbus_facts.h"

namespace diag_tfbus_analysis
{

// Longest frame (the 32-byte frame buffer of the CLU, kFrameCapacity) and the shortest (AA, address,
// code or L, XOR).
constexpr std::size_t kMaxFrame = ::diag_tfbus_analysis::tf::kFrameCapacity;
constexpr std::size_t kMinFrame = 4;
// CLU reply time-out `TFB_REQ_TIME_OUT` (tfbus2-protocol.md §5, confirmed by the retries 21 ms after an
// unanswered STATUS in the 24-module bus capture of 2026-10-23).
constexpr uint32_t kReplyTimeoutUs = 20000;
// Time the CLU collects SEEK replies before it addresses the modules (discovery-tfbus-wifi.md
// §2.3, 1016–1017 ms in the bus capture of a controller start); replies to a broadcast count until
// then.
constexpr uint32_t kSeekCollectUs = 1015000;

// Result of scanning the bytes at the start of the stream buffer.
enum class Scan : uint8_t
{
  NeedMore = 0, // a valid frame start; more bytes are needed to tell its end
  Frame,        // a frame of `len` bytes with a correct XOR
  BadXor,       // a frame of known length `len` whose XOR byte is wrong
  NoFrame,      // no frame starts at byte 0 (not 0xAA, impossible length, no XOR match within kMaxFrame)
};

// Scan result: what and the frame length (Frame, BadXor).
struct ScanResult
{
  Scan what = Scan::NoFrame;
  uint8_t len = 0;
};

// Classifies the `n` bytes at `d` (see the file comment).
ScanResult scan_frame(const uint8_t *d, std::size_t n);

// Payload length the modules read after master code `code`; -1 for a record code (length in byte 3) and for a code
// without a known length.
int master_payload_len(uint8_t code);

// True for the record frame codes 0xF0 and 0x10 (byte 3 = dataCount).
bool is_record_code(uint8_t code);

// True when the frame of `len` bytes at `f` is a module reply (address 0x00).
bool is_reply(const uint8_t *f, uint8_t len);

// True when it is a module's Distributed Logic broadcast `AA FF F1 g_lo g_hi ev XOR` (tfbus2-protocol.md §6).
bool is_module_broadcast(const uint8_t *f, uint8_t len);

// True when master request `req` of `len` bytes expects a reply within kReplyTimeoutUs.  No reply: RESET 0x07, 0x06,
// SEEK 0x08 (delayed by design, §3), DL event 0xF1, app to boot 0xFD, the bootloader codes 0xFA–0xFC, 0xFE
// (tfbus2-protocol.md §2.4, smartpanel tfbus-protocol.md §2.1, dimmer-mosfet.md:78), and
// every broadcast except FORCEASK 0x2A and SETLOCADDR 0x02 (answered by all modules / by the SN owner).
bool expects_reply(const uint8_t *req, uint8_t len);

// How long after its end replies to request `req` still belong to it: kSeekCollectUs for SEEK, else
// kReplyTimeoutUs.
uint32_t reply_window_us(const uint8_t *req, uint8_t len);

// Kind of a module reply.
enum class ReplyKind : uint8_t
{
  None = 0, // no reply
  Ack,      // `AA 00 01 AB`
  Nack,     // `AA 00 00 AA`
  Data,     // `AA 00 L data XOR` that is no record list
  Records,  // `AA 00 L count {type byte_nr bit_nr data}… XOR` filled exactly (STATUS, FORCE_GET_STATUS, SETLOCADDR)
  Block,    // SmartPanel 13-byte status block (smartpanel tfbus-protocol.md §3)
  Damaged,  // a damaged part came instead of a reply (set by the tracker)
};

// Kind of reply `rep` (`len` bytes, a valid reply frame) to request code `req_code`.
ReplyKind reply_kind(uint8_t req_code, const uint8_t *rep, uint8_t len);

// JSON name of `k` ("none", "ack", "nack", "data", "records", "block", "damaged").
const char *reply_name(ReplyKind k);

// One record of a record list.
struct RecordView
{
  uint8_t type;
  uint8_t byte_nr;
  uint8_t bit_nr;
  const uint8_t *data;
};

// Walks the record list `count {type byte_nr bit_nr data[byte_nr]}` of `n` bytes at `d`, calling `fn(RecordView)`
// for each record; true when the records fill the `n` bytes exactly (the layout the CLU status handler reads,
// discovery-tfbus-wifi.md:170).  `fn` sees only the records before a misfit.
template <typename Fn> bool walk_records(const uint8_t *d, std::size_t n, Fn &&fn)
{
  if (n == 0)
  {
    return false;
  }
  std::size_t pos = 1;
  for (uint8_t i = 0; i < d[0]; ++i)
  {
    if (pos + 3u > n || pos + 3u + d[pos + 1] > n)
    {
      return false;
    }
    fn(RecordView{d[pos], d[pos + 1], d[pos + 2], d + pos + 3});
    pos += 3u + d[pos + 1];
  }
  return pos == n;
}

// Bit mask of the record types in record list `d` (`n` bytes): bit t for type t below 63, bit 63 for higher types;
// 0 when the list does not fill `n` exactly.
uint64_t record_types(const uint8_t *d, std::size_t n);

// True when reply `rep` (`len` bytes) has a kind and length request code `req_code` allows: ACK for PING 0x01, the
// record codes, 0x11, 0x12, 0x16–0x19, FORCEASK 0x2A, the panel commands 0x30/0x31; ACK or records for SETLOCADDR;
// ACK, records or a SmartPanel block for STATUS / FORCE_GET_STATUS; 4 data bytes for 0x03 / 0x05 (SN); 3 or 4 for
// GET_VER; 7 or 8 for a SEEK reply; 10 for 1WIRE_DISC (tfbus2-protocol.md §2.4, §3; analog-din.md:71; smartpanel
// tfbus-protocol.md §2.1).  A NACK always fits (reported as ModuleNack); other codes are not checked (true).
bool reply_shape_ok(uint8_t req_code, const uint8_t *rep, uint8_t len);

// Most module errors one reply can report (records of one frame).
constexpr std::size_t kMaxModuleErrors = 8;

// One error a module reported in a reply.
struct ModuleError
{
  ErrorKind kind;
  uint8_t detail;
};

// Errors module reply `rep` (`len` bytes) to request code `req_code` reports into `out`; returns their number:
//   NACK -> ModuleNack (detail = request code; tfbus2-protocol.md §2.2, causes per module e.g. analog-din.md:88-93);
//   status record 0x0D `idx state` with state 0 -> OneWireError, 2 -> OneWire85 (detail = idx; digital-in-fm.md:214,
//     analog-din.md:219, io-relay-din.md:198, led-rgbw-fm.md:80);
//   status record 0x0E `state count` with state 2 -> DaliPowerFailure (detail = count; dali-master.md:64-70).
std::size_t module_errors(uint8_t req_code, const uint8_t *rep, uint8_t len, ModuleError (&out)[kMaxModuleErrors]);

} // namespace diag_tfbus_analysis
