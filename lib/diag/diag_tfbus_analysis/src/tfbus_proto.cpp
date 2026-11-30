// TF-Bus frame knowledge of the bus analysis: frame end, reply expectations and module errors (see tfbus_proto.h).

#include "tfbus_proto.h"


namespace diag_tfbus_analysis
{

namespace
{

namespace link = ::diag_tfbus_analysis::tf;

// Status record types that carry a module error state (tfbus_proto.h, module_errors).
constexpr uint8_t kRecOneWireState = 0x0D;
constexpr uint8_t kRecDaliState = 0x0E;
// State values of those records: 1-Wire 0 lost / read error, 2 reads 85.0 °C; DALI 2 bus power failure.
constexpr uint8_t kOneWireLost = 0;
constexpr uint8_t kOneWire85 = 2;
constexpr uint8_t kDaliBusPowerFailure = 2;
// Data bytes of the SmartPanel status block (smartpanel tfbus-protocol.md §3).
constexpr std::size_t kSpBlockBytes = 13;
// Codes outside tfbus_facts.h that the reply table names (tfbus2-protocol.md §2.4, smartpanel tfbus-protocol.md
// §2.1): 0x06 (no reply), 0x11 / 0x12 SETOUT / CLROUT, 0x16 SETSENSITIVITY, 0x17 SETKEYBOARDMODE, 0x18 TESTKEYBOARD,
// 0x30 / 0x31 panel commands, 0xFA–0xFC / 0xFE bootloader commands.
constexpr uint8_t kCode06 = 0x06;
constexpr uint8_t kCodeSetOut = 0x11;
constexpr uint8_t kCodeClrOut = 0x12;
constexpr uint8_t kCodeSetSensitivity = 0x16;
constexpr uint8_t kCodeSetKeyboardMode = 0x17;
constexpr uint8_t kCodeTestKeyboard = 0x18;
constexpr uint8_t kCodePanel30 = 0x30;
constexpr uint8_t kCodePanel31 = 0x31;
constexpr uint8_t kCodeBootErase = 0xFA;
constexpr uint8_t kCodeBootData = 0xFB;
constexpr uint8_t kCodeBootJump = 0xFC;
constexpr uint8_t kCodeBootStart = 0xFE;

// Shortest length from kMinFrame to `limit` whose last byte is the XOR of the bytes before it; 0 when none.
uint8_t shortest_xor(const uint8_t *d, std::size_t limit)
{
  for (std::size_t len = kMinFrame; len <= limit; ++len)
  {
    if (link::xor_ok(d, len))
    {
      return static_cast<uint8_t>(len);
    }
  }
  return 0;
}

// Module reply: the length from L; complete frames are checked by their XOR.
ScanResult scan_reply(const uint8_t *d, std::size_t n)
{
  const std::size_t need = d[2] <= link::kLenAck ? kMinFrame : static_cast<std::size_t>(d[2]) + 3u;
  if (need > kMaxFrame)
  {
    return {Scan::NoFrame, 0};
  }
  if (n < need)
  {
    return {Scan::NeedMore, 0};
  }
  return {link::xor_ok(d, need) ? Scan::Frame : Scan::BadXor, static_cast<uint8_t>(need)};
}

// Master code without a known length: the shortest XOR match within kMaxFrame bytes.
ScanResult scan_unknown(const uint8_t *d, std::size_t n)
{
  const std::size_t limit = n < kMaxFrame ? n : kMaxFrame;
  const uint8_t len = shortest_xor(d, limit);
  if (len != 0)
  {
    return {Scan::Frame, len};
  }
  return {n >= kMaxFrame ? Scan::NoFrame : Scan::NeedMore, 0};
}

// Master frame of known length `need` within `n` bytes: XOR at the table length, else a shorter XOR match, else a
// frame with a bad XOR.
ScanResult scan_known(const uint8_t *d, std::size_t n, std::size_t need)
{
  if (need > kMaxFrame)
  {
    return {Scan::NoFrame, 0};
  }
  if (n < need)
  {
    return {Scan::NeedMore, 0};
  }
  if (link::xor_ok(d, need))
  {
    return {Scan::Frame, static_cast<uint8_t>(need)};
  }
  const uint8_t shorter = shortest_xor(d, need - 1u);
  return shorter != 0 ? ScanResult{Scan::Frame, shorter} : ScanResult{Scan::BadXor, static_cast<uint8_t>(need)};
}

// Master frame: record codes by byte 3, other codes by the length table, unknown codes by their XOR.
ScanResult scan_master(const uint8_t *d, std::size_t n)
{
  const uint8_t code = d[2];
  if (is_record_code(code))
  {
    return n < 4u ? ScanResult{Scan::NeedMore, 0} : scan_known(d, n, static_cast<std::size_t>(d[3]) + kMinFrame);
  }
  const int payload = master_payload_len(code);
  if (payload < 0)
  {
    return scan_unknown(d, n);
  }
  return scan_known(d, n, static_cast<std::size_t>(payload) + kMinFrame);
}

// ACK is the only reply these request codes allow.
bool ack_only(uint8_t code)
{
  switch (code)
  {
  case link::kCodePing:
  case link::kCodeRecordsAlt:
  case kCodeSetOut:
  case kCodeClrOut:
  case kCodeSetSensitivity:
  case kCodeSetKeyboardMode:
  case kCodeTestKeyboard:
  case link::kCodeVoltageType:
  case link::kCodeForceAsk:
  case kCodePanel30:
  case kCodePanel31:
  case link::kCodeRecords: return true;
  default: return false;
  }
}

// Allowed data lengths (bytes between L and the XOR) of the data replies; false for a code without a data reply.
bool data_len_ok(uint8_t code, std::size_t n, bool &checked)
{
  checked = true;
  switch (code)
  {
  case link::kCodeCheckSerial:
  case link::kCodeGetSerial: return n == 4u;
  case link::kCodeGetVersion: return n == 3u || n == 4u;
  case link::kCodeSeek: return n == 7u || n == 8u;
  case link::kCodeOneWireDisc: return n == 10u;
  default: break;
  }
  checked = false;
  return true;
}

// Adds error `kind` with `detail` to `out` while there is room.
void add_error(ModuleError (&out)[kMaxModuleErrors], std::size_t &count, ErrorKind kind, uint8_t detail)
{
  if (count < kMaxModuleErrors)
  {
    out[count++] = ModuleError{kind, detail};
  }
}

// The error a 1-Wire or DALI state record reports, if any.
void record_error(const RecordView &r, ModuleError (&out)[kMaxModuleErrors], std::size_t &count)
{
  if (r.byte_nr < 2u)
  {
    return;
  }
  if (r.type == kRecOneWireState && r.data[1] == kOneWireLost)
  {
    add_error(out, count, ErrorKind::OneWireError, r.data[0]);
  }
  else if (r.type == kRecOneWireState && r.data[1] == kOneWire85)
  {
    add_error(out, count, ErrorKind::OneWire85, r.data[0]);
  }
  else if (r.type == kRecDaliState && r.data[0] == kDaliBusPowerFailure)
  {
    add_error(out, count, ErrorKind::DaliPowerFailure, r.data[1]);
  }
}

} // namespace

// Byte 0 must be the sync byte; three bytes tell a reply from a master frame.
ScanResult scan_frame(const uint8_t *d, std::size_t n)
{
  if (n == 0 || d[0] != link::kSync)
  {
    return {Scan::NoFrame, 0};
  }
  if (n < 3u)
  {
    return {Scan::NeedMore, 0};
  }
  return d[1] == link::kReplyAddress ? scan_reply(d, n) : scan_master(d, n);
}

// The module parsers' list first, then the codes only the SmartPanel frames (without 0x11 / 0x12).
int master_payload_len(uint8_t code)
{
  if (is_record_code(code))
  {
    return -1;
  }
  const int known = link::table_len(link::kKnownList, code);
  if (known >= 0 || code == kCodeSetOut || code == kCodeClrOut)
  {
    return known;
  }
  return link::table_len(link::kSmartPanelCodes, code);
}

// 0xF0 (every module) and 0x10 (DFM).
bool is_record_code(uint8_t code)
{
  return code == link::kCodeRecords || code == link::kCodeRecordsAlt;
}

// Address byte 0x00.
bool is_reply(const uint8_t *f, uint8_t len)
{
  return len >= kMinFrame && f[1] == link::kReplyAddress;
}

// Broadcast address with the DL event code.
bool is_module_broadcast(const uint8_t *f, uint8_t len)
{
  return len >= kMinFrame && f[1] == link::kBroadcast && f[2] == link::kCodeDlEvent;
}

// Broadcasts: only FORCEASK and SETLOCADDR; addressed: every code except the no-reply list.
bool expects_reply(const uint8_t *req, uint8_t len)
{
  if (len < kMinFrame)
  {
    return false;
  }
  const uint8_t code = req[2];
  if (req[1] == link::kBroadcast)
  {
    return code == link::kCodeForceAsk || code == link::kCodeSetLocAddr;
  }
  switch (code)
  {
  case kCode06:
  case link::kCodeReset:
  case link::kCodeSeek:
  case link::kCodeDlEvent:
  case kCodeBootErase:
  case kCodeBootData:
  case kCodeBootJump:
  case link::kCodeBoot:
  case kCodeBootStart: return false;
  default: return true;
  }
}

// SEEK replies come up to the CLU's collection time; every other reply within the time-out.
uint32_t reply_window_us(const uint8_t *req, uint8_t len)
{
  return len >= kMinFrame && req[2] == link::kCodeSeek ? kSeekCollectUs : kReplyTimeoutUs;
}

// L 0 / 1 first, then the record layout for the status and address requests, the SmartPanel block for status.
ReplyKind reply_kind(uint8_t req_code, const uint8_t *rep, uint8_t len)
{
  if (len < kMinFrame)
  {
    return ReplyKind::None;
  }
  if (rep[2] == link::kLenNack)
  {
    return ReplyKind::Nack;
  }
  if (rep[2] == link::kLenAck)
  {
    return ReplyKind::Ack;
  }
  const bool status = req_code == link::kCodeStatus || req_code == link::kCodeForceGetStatus;
  if ((status || req_code == link::kCodeSetLocAddr) && record_types(rep + 3, len - kMinFrame) != 0)
  {
    return ReplyKind::Records;
  }
  if (status && len - kMinFrame == kSpBlockBytes)
  {
    return ReplyKind::Block;
  }
  return ReplyKind::Data;
}

// JSON names of the reply kinds.
const char *reply_name(ReplyKind k)
{
  static constexpr const char *kNames[] = {"none", "ack", "nack", "data", "records", "block", "damaged"};
  const auto i = static_cast<std::size_t>(k);
  return i < sizeof kNames / sizeof kNames[0] ? kNames[i] : "?";
}

// One bit per record type; a list that does not fit gives 0.  A list of 0 records has no type bit, so it is 0 too.
uint64_t record_types(const uint8_t *d, std::size_t n)
{
  uint64_t mask = 0;
  const bool fits = walk_records(d, n, [&mask](const RecordView &r) {
    mask |= uint64_t{1} << (r.type < 63u ? r.type : 63u);
  });
  return fits ? mask : 0;
}

// The table of the header comment; a code the table does not name is not checked.
bool reply_shape_ok(uint8_t req_code, const uint8_t *rep, uint8_t len)
{
  const ReplyKind kind = reply_kind(req_code, rep, len);
  if (kind == ReplyKind::Nack)
  {
    return true;
  }
  if (ack_only(req_code))
  {
    return kind == ReplyKind::Ack;
  }
  if (req_code == link::kCodeSetLocAddr)
  {
    return kind == ReplyKind::Ack || kind == ReplyKind::Records;
  }
  if (req_code == link::kCodeStatus || req_code == link::kCodeForceGetStatus)
  {
    return kind == ReplyKind::Ack || kind == ReplyKind::Records || kind == ReplyKind::Block;
  }
  bool checked = false;
  const bool ok = data_len_ok(req_code, len >= kMinFrame ? len - kMinFrame : 0u, checked);
  return checked ? kind == ReplyKind::Data && ok : true;
}

// NACK, then the state records of a record reply.
std::size_t module_errors(uint8_t req_code, const uint8_t *rep, uint8_t len, ModuleError (&out)[kMaxModuleErrors])
{
  std::size_t count = 0;
  const ReplyKind kind = reply_kind(req_code, rep, len);
  if (kind == ReplyKind::Nack)
  {
    add_error(out, count, ErrorKind::ModuleNack, req_code);
  }
  else if (kind == ReplyKind::Records)
  {
    (void)walk_records(rep + 3, len - kMinFrame, [&out, &count](const RecordView &r) { record_error(r, out, count); });
  }
  return count;
}

} // namespace diag_tfbus_analysis
