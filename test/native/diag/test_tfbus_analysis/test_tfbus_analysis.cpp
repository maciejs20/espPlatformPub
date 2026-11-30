// Native tests of the TF-Bus analysis (lib/diag/diag_tfbus_analysis): line facts, frame end by length and XOR with
// pauses inside frames (the cases of the 24-module bus capture of 2026-10-23, Z-808), the transaction tracker and its
// errors, the module error records, the module table, the error log and the whole pipeline with its observers.
// Run: pio test -e native -f native/diag/test_tfbus_analysis
#include <unity.h>

#include <cstdlib>
#include <cstring>
#include <vector>

#include "tfbus_analyzer.h"
#include "tfbus_capture_vectors.h"
#include "tfbus_errlog.h"
#include "tfbus_facts.h"
#include "tfbus_line.h"
#include "tfbus_modules.h"
#include "tfbus_proto.h"
#include "tfbus_split.h"
#include "tfbus_txn.h"

using namespace diag_tfbus_analysis;

// Nothing to set up: every test builds its own objects.
void setUp() {}
// Nothing to tear down.
void tearDown() {}

namespace
{

using Bytes = std::vector<uint8_t>;

// Real frames of the 24-module bus capture (serials made up, XOR kept) and frames built with their XOR.
const Bytes kStatus11 = {0xAA, 0x0B, 0x04, 0xA5};
const Bytes kStatus9 = {0xAA, 0x09, 0x04, 0xA7};
const Bytes kStatus7 = {0xAA, 0x07, 0x04, 0xA9};
const Bytes kAck = {0xAA, 0x00, 0x01, 0xAB};
const Bytes kNack = {0xAA, 0x00, 0x00, 0xAA};
const Bytes kDimmerStatus = {0xAA, 0x00, 0x07, 0x01, 0x01, 0x02, 0x10, 0x00, 0x00, 0xBF};
const Bytes kIo8Status = {0xAA, 0x00, 0x0F, 0x03, 0x00, 0x01, 0x01, 0x08, 0x01,
                          0x01, 0x01, 0x00, 0x02, 0x02, 0x10, 0x6A, 0x09, 0xDC};
const Bytes kIo8StatusB = {0xAA, 0x00, 0x0F, 0x03, 0x00, 0x01, 0x01, 0x09, 0x01,
                           0x01, 0x01, 0x00, 0x02, 0x02, 0x10, 0x6A, 0x09, 0xDD};
const Bytes kSetOutOff = {0xAA, 0x0D, 0xF0, 0x06, 0x01, 0x09, 0x01, 0x01, 0x01, 0x58};
const Bytes kForceAsk = {0xAA, 0xFF, 0x2A, 0x7F};
const Bytes kSeek = {0xAA, 0xFF, 0x08, 0x5D};
const Bytes kSeekReply = {0xAA, 0x00, 0x08, 0x01, 0x5A, 0x00, 0xDE, 0x1E, 0x01, 0x02, 0x3A};
const Bytes kSetLocAddr9 = {0xAA, 0xFF, 0x02, 0x01, 0x5A, 0x00, 0xDE, 0x09, 0xDB};
const Bytes kGetVer9 = {0xAA, 0x09, 0xF9, 0x5A};
const Bytes kVerReply = {0xAA, 0x00, 0x04, 0x02, 0x00, 0x02, 0xAE};
const Bytes kShortVerReply = {0xAA, 0x00, 0x03, 0x02, 0x00, 0xAB};
const Bytes kOneWireLost = {0xAA, 0x00, 0x06, 0x01, 0x0D, 0x02, 0x00, 0x01, 0x00, 0xA3};
const Bytes kOneWire85 = {0xAA, 0x00, 0x06, 0x01, 0x0D, 0x02, 0x00, 0x00, 0x02, 0xA0};
const Bytes kDaliPower = {0xAA, 0x00, 0x06, 0x01, 0x0E, 0x02, 0x00, 0x02, 0x05, 0xA6};
const Bytes kSpBlock = {0xAA, 0x00, 0x0E, 0x01, 0x00, 0x02, 0x01, 0x08, 0x00, 0x04,
                        0x00, 0x00, 0x00, 0x60, 0xFF, 0xFF, 0xCA};
const Bytes kDlEvent = {0xAA, 0xFF, 0xF1, 0x02, 0x00, 0x01, 0xA7};
const Bytes kBlink13 = {0xAA, 0x0D, 0x13, 0x05, 0x01, 0x02, 0xB2};

// Copy of a part.
struct GotPart
{
  PartKind kind;
  uint8_t flags;
  Bytes bytes;
  uint64_t start_us;
  uint64_t end_us;
  uint32_t pause_us;
};

// Part sink that keeps copies.
class Parts final : public PartSink
{
public:
  // Keeps the part.
  void part(const Part &p) override
  {
    got.push_back({p.kind, p.flags, Bytes(p.bytes, p.bytes + p.len), p.start_us, p.end_us, p.pause_us});
  }
  std::vector<GotPart> got;
};

// Copy of an error.
struct GotError
{
  ErrorKind kind;
  uint8_t detail;
  uint64_t t_us;
  Bytes bytes;
  Bytes req;
  uint8_t addr;
  uint8_t family;
};

// Copy of a transaction.
struct GotTxn
{
  Bytes req;
  Bytes rep;
  uint8_t replies;
  bool damaged;
  uint8_t module;
  uint32_t latency_us;
  uint32_t pause_us;
  bool bounded;
};

// Copies an error event.
GotError copy(const ErrorEvent &e)
{
  return {e.kind,  e.detail, e.t_us, Bytes(e.bytes, e.bytes + e.len), Bytes(e.req, e.req + e.req_len),
          e.addr, e.family};
}

// Copies a transaction.
GotTxn copy(const Transaction &t)
{
  return {Bytes(t.req, t.req + t.req_len), Bytes(t.rep, t.rep + t.rep_len), t.replies, t.damaged, t.module,
          t.latency_us, t.pause_us, t.latency_bounded};
}

// Tracker sink that keeps copies.
class Events final : public TrackerSink
{
public:
  // Keeps the transaction.
  void transaction(const Transaction &t) override { txns.push_back(copy(t)); }
  // Keeps the error.
  void error(const ErrorEvent &e) override { errors.push_back(copy(e)); }
  std::vector<GotTxn> txns;
  std::vector<GotError> errors;
};


// Observer that keeps copies of everything the pipeline hands out.
class Recorder final : public Observer
{
public:
  // Keeps the part.
  void part(const Part &p) override
  {
    parts.push_back({p.kind, p.flags, Bytes(p.bytes, p.bytes + p.len), p.start_us, p.end_us, p.pause_us});
  }
  // Keeps the transaction.
  void transaction(const Transaction &t) override { txns.push_back(copy(t)); }
  // Keeps the error.
  void error(const ErrorEvent &e) override { errors.push_back(copy(e)); }
  std::vector<GotPart> parts;
  std::vector<GotTxn> txns;
  std::vector<GotError> errors;
};

// Feeds `b` to splitter `s` as one chunk whose last byte ended at `t_last`.
void feed(Splitter &s, const Bytes &b, uint64_t t_last, bool idle_after, PartSink &sink)
{
  s.add(b.data(), b.size(), t_last, idle_after, sink);
}

// A part of `kind` over bytes `b` ending at `end`, as the splitter would hand it over.
Part part_of(PartKind kind, const Bytes &b, uint64_t end)
{
  Part p;
  p.kind = kind;
  p.len = static_cast<uint8_t>(b.size());
  p.bytes = b.data();
  p.end_us = end;
  p.start_us = end - b.size() * kCharUs;
  p.after_idle = true;
  return p;
}

// Concatenation of frames.
Bytes cat(std::initializer_list<Bytes> parts)
{
  Bytes out;
  for (const Bytes &p : parts)
  {
    out.insert(out.end(), p.begin(), p.end());
  }
  return out;
}

template <std::size_t B, std::size_t R>
// Feeds the records of a capture vector (tfbus_capture_vectors.h, each record a UART chunk ended by the idle gap) to
// `a` as chunks with the time-out flag at their record time.
void replay(Analyzer &a, const uint8_t (&bytes)[B], const capture::CaptureRecord (&recs)[R])
{
  const uint64_t t0 = static_cast<uint64_t>(recs[0].t_ms) * 1000u;
  for (const capture::CaptureRecord &r : recs)
  {
    const uint64_t t = static_cast<uint64_t>(r.t_ms) * 1000u - t0 + 1000u;
    a.poll(t, true);
    a.bytes(bytes + r.offset, r.len, t, true);
  }
  a.finish(static_cast<uint64_t>(recs[R - 1].t_ms) * 1000u - t0 + 100000u);
}

} // namespace

// ---------------------------------------------------------------- frame scan (tfbus_proto)
// Reply length from L, NACK/ACK 4 bytes, a too long L is no frame, a short start needs more bytes.
void test_scan_reply_lengths()
{
  ScanResult r = scan_frame(kAck.data(), kAck.size());
  TEST_ASSERT_TRUE(r.what == Scan::Frame && r.len == 4);
  r = scan_frame(kNack.data(), kNack.size());
  TEST_ASSERT_TRUE(r.what == Scan::Frame && r.len == 4);
  r = scan_frame(kDimmerStatus.data(), 9);
  TEST_ASSERT_TRUE(r.what == Scan::NeedMore);
  r = scan_frame(kDimmerStatus.data(), kDimmerStatus.size());
  TEST_ASSERT_TRUE(r.what == Scan::Frame && r.len == 10);
  const uint8_t too_long[3] = {0xAA, 0x00, 0x1E}; // 33 bytes
  TEST_ASSERT_TRUE(scan_frame(too_long, 3).what == Scan::NoFrame);
  const uint8_t longest[3] = {0xAA, 0x00, 0x1D}; // 32 bytes
  TEST_ASSERT_TRUE(scan_frame(longest, 3).what == Scan::NeedMore);
  TEST_ASSERT_TRUE(scan_frame(kAck.data(), 2).what == Scan::NeedMore);
  TEST_ASSERT_TRUE(scan_frame(kAck.data() + 1, 3).what == Scan::NoFrame);
  TEST_ASSERT_TRUE(scan_frame(kAck.data(), 0).what == Scan::NoFrame);
  const uint8_t bad[4] = {0xAA, 0x00, 0x01, 0xAC};
  r = scan_frame(bad, 4);
  TEST_ASSERT_TRUE(r.what == Scan::BadXor && r.len == 4);
}

// Master lengths: table codes, record frames by byte 3, unknown codes by the shortest XOR, a wrong table length
// falls back to a shorter XOR match.
void test_scan_master_lengths()
{
  ScanResult r = scan_frame(kStatus11.data(), kStatus11.size());
  TEST_ASSERT_TRUE(r.what == Scan::Frame && r.len == 4);
  TEST_ASSERT_TRUE(scan_frame(kSetOutOff.data(), 3).what == Scan::NeedMore);
  TEST_ASSERT_TRUE(scan_frame(kSetOutOff.data(), 9).what == Scan::NeedMore);
  r = scan_frame(kSetOutOff.data(), kSetOutOff.size());
  TEST_ASSERT_TRUE(r.what == Scan::Frame && r.len == 10);
  r = scan_frame(kBlink13.data(), 6);
  TEST_ASSERT_TRUE(r.what == Scan::NeedMore);
  r = scan_frame(kBlink13.data(), kBlink13.size());
  TEST_ASSERT_TRUE(r.what == Scan::Frame && r.len == 7);
  // 0x03 has the SmartPanel length 8; the IO8 form `AA 01 03 A8` ends at its own XOR.  (Valid frames joined also
  // XOR-match, so a wrong table length that ends exactly on a frame boundary cannot be told; the dimmer reply here
  // does not end there.)
  const Bytes three = cat({{0xAA, 0x01, 0x03, 0xA8}, kDimmerStatus});
  r = scan_frame(three.data(), three.size());
  TEST_ASSERT_TRUE(r.what == Scan::Frame && r.len == 4);
  const uint8_t bad[4] = {0xAA, 0x0B, 0x04, 0xA6};
  r = scan_frame(bad, 4);
  TEST_ASSERT_TRUE(r.what == Scan::BadXor && r.len == 4);
  Bytes noise(kMaxFrame, 0x11);
  noise[0] = 0xAA;
  noise[1] = 0x05;
  noise[2] = 0x13;
  TEST_ASSERT_TRUE(scan_frame(noise.data(), kMaxFrame - 1).what == Scan::NeedMore);
  TEST_ASSERT_TRUE(scan_frame(noise.data(), kMaxFrame).what == Scan::NoFrame);
  const uint8_t big_record[4] = {0xAA, 0x0D, 0xF0, 0x1D}; // 33 bytes
  TEST_ASSERT_TRUE(scan_frame(big_record, 4).what == Scan::NoFrame);
}

// The payload table: module list, SmartPanel-only codes, 0x11 / 0x12 left to the XOR, record codes.
void test_proto_payload_table()
{
  TEST_ASSERT_EQUAL_INT(0, master_payload_len(0x04));
  TEST_ASSERT_EQUAL_INT(5, master_payload_len(0x02));
  TEST_ASSERT_EQUAL_INT(8, master_payload_len(0x03));
  TEST_ASSERT_EQUAL_INT(3, master_payload_len(0x17));
  TEST_ASSERT_EQUAL_INT(3, master_payload_len(0x18));
  TEST_ASSERT_EQUAL_INT(4, master_payload_len(0x16));
  TEST_ASSERT_EQUAL_INT(22, master_payload_len(0x31));
  TEST_ASSERT_EQUAL_INT(21, master_payload_len(0xFB));
  TEST_ASSERT_EQUAL_INT(-1, master_payload_len(0x11));
  TEST_ASSERT_EQUAL_INT(-1, master_payload_len(0x12));
  TEST_ASSERT_EQUAL_INT(-1, master_payload_len(0x13));
  TEST_ASSERT_EQUAL_INT(-1, master_payload_len(0x19));
  TEST_ASSERT_EQUAL_INT(-1, master_payload_len(0xF0));
  TEST_ASSERT_EQUAL_INT(-1, master_payload_len(0x10));
  TEST_ASSERT_TRUE(is_record_code(0xF0));
  TEST_ASSERT_TRUE(is_record_code(0x10));
  TEST_ASSERT_FALSE(is_record_code(0x11));
}

// Which requests expect a reply, and the reply windows.
void test_proto_expects_reply()
{
  TEST_ASSERT_TRUE(expects_reply(kStatus11.data(), 4));
  TEST_ASSERT_TRUE(expects_reply(kSetOutOff.data(), 10));
  TEST_ASSERT_TRUE(expects_reply(kForceAsk.data(), 4));
  TEST_ASSERT_TRUE(expects_reply(kSetLocAddr9.data(), 9));
  TEST_ASSERT_FALSE(expects_reply(kSeek.data(), 4));
  const uint8_t reset[4] = {0xAA, 0xFF, 0x07, 0x52};
  TEST_ASSERT_FALSE(expects_reply(reset, 4));
  const uint8_t reset_addr[4] = {0xAA, 0x05, 0x07, 0xA8};
  TEST_ASSERT_FALSE(expects_reply(reset_addr, 4));
  const uint8_t six[4] = {0xAA, 0x05, 0x06, 0xA9};
  TEST_ASSERT_FALSE(expects_reply(six, 4));
  const uint8_t boot[4] = {0xAA, 0x05, 0xFA, 0x55};
  TEST_ASSERT_FALSE(expects_reply(boot, 4));
  const uint8_t ping_all[4] = {0xAA, 0xFF, 0x01, 0x54};
  TEST_ASSERT_FALSE(expects_reply(ping_all, 4));
  TEST_ASSERT_FALSE(expects_reply(kStatus11.data(), 3));
  TEST_ASSERT_EQUAL_UINT32(kSeekCollectUs, reply_window_us(kSeek.data(), 4));
  TEST_ASSERT_EQUAL_UINT32(kReplyTimeoutUs, reply_window_us(kStatus11.data(), 4));
  TEST_ASSERT_EQUAL_UINT32(20000, kReplyTimeoutUs);
  TEST_ASSERT_EQUAL_UINT32(1015000, kSeekCollectUs);
}

// Reply kinds, record types and the walk that must fill the data exactly.
void test_proto_reply_kind_and_records()
{
  TEST_ASSERT_TRUE(reply_kind(0x04, kAck.data(), 4) == ReplyKind::Ack);
  TEST_ASSERT_TRUE(reply_kind(0x04, kNack.data(), 4) == ReplyKind::Nack);
  TEST_ASSERT_TRUE(reply_kind(0x04, kIo8Status.data(), 18) == ReplyKind::Records);
  TEST_ASSERT_TRUE(reply_kind(0x04, kSpBlock.data(), 17) == ReplyKind::Block);
  TEST_ASSERT_TRUE(reply_kind(0xF9, kVerReply.data(), 7) == ReplyKind::Data);
  TEST_ASSERT_TRUE(reply_kind(0x02, kSeekReply.data(), 11) == ReplyKind::Data);
  TEST_ASSERT_TRUE(reply_kind(0x04, kAck.data(), 3) == ReplyKind::None);
  TEST_ASSERT_TRUE(record_types(kIo8Status.data() + 3, 14) == 0x7u);
  TEST_ASSERT_TRUE(record_types(kIo8Status.data() + 3, 13) == 0u);
  const uint8_t high[5] = {1, 0x50, 1, 0, 7};
  TEST_ASSERT_TRUE(record_types(high, 5) == (uint64_t{1} << 63));
  TEST_ASSERT_TRUE(record_types(high, 0) == 0u);
  TEST_ASSERT_EQUAL_STRING("records", reply_name(ReplyKind::Records));
  TEST_ASSERT_EQUAL_STRING("damaged", reply_name(ReplyKind::Damaged));
  TEST_ASSERT_EQUAL_STRING("none", reply_name(ReplyKind::None));
}

// Reply shapes per request code.
void test_proto_reply_shape()
{
  TEST_ASSERT_TRUE(reply_shape_ok(0xF0, kAck.data(), 4));
  TEST_ASSERT_TRUE(reply_shape_ok(0xF0, kNack.data(), 4));
  TEST_ASSERT_FALSE(reply_shape_ok(0xF0, kIo8Status.data(), 18));
  TEST_ASSERT_TRUE(reply_shape_ok(0x04, kIo8Status.data(), 18));
  TEST_ASSERT_TRUE(reply_shape_ok(0x04, kSpBlock.data(), 17));
  TEST_ASSERT_FALSE(reply_shape_ok(0x04, kVerReply.data(), 7));
  TEST_ASSERT_TRUE(reply_shape_ok(0xF9, kVerReply.data(), 7));
  TEST_ASSERT_FALSE(reply_shape_ok(0xF9, kShortVerReply.data(), 6));
  TEST_ASSERT_FALSE(reply_shape_ok(0xF9, kAck.data(), 4));
  TEST_ASSERT_TRUE(reply_shape_ok(0x08, kSeekReply.data(), 11));
  TEST_ASSERT_TRUE(reply_shape_ok(0x02, kAck.data(), 4));
  const Bytes hub = {0xAA, 0x00, 0x0A, 0x01, 0x0C, 0x05, 0x00, 0x01, 0x5A, 0x00, 0xDE, 0x01, 0x00};
  Bytes hub_x = hub;
  hub_x.back() = 0;
  for (std::size_t i = 0; i + 1 < hub.size(); ++i)
  {
    hub_x.back() ^= hub[i];
  }
  TEST_ASSERT_TRUE(reply_shape_ok(0x02, hub_x.data(), 13));
  TEST_ASSERT_FALSE(reply_shape_ok(0x02, kVerReply.data(), 7));
  const Bytes sn = {0xAA, 0x00, 0x05, 0x01, 0x02, 0x03, 0x04, 0xAB};
  TEST_ASSERT_TRUE(reply_shape_ok(0x05, sn.data(), 8));
  TEST_ASSERT_FALSE(reply_shape_ok(0x0A, sn.data(), 8));
  TEST_ASSERT_TRUE(reply_shape_ok(0x26, kVerReply.data(), 7)); // not checked
}

// Module errors: NACK, 1-Wire state 0 and 2, DALI bus power failure; a normal status has none.
void test_proto_module_errors()
{
  ModuleError e[kMaxModuleErrors];
  TEST_ASSERT_EQUAL_UINT32(1, module_errors(0xF0, kNack.data(), 4, e));
  TEST_ASSERT_TRUE(e[0].kind == ErrorKind::ModuleNack);
  TEST_ASSERT_EQUAL_UINT8(0xF0, e[0].detail);
  TEST_ASSERT_EQUAL_UINT32(1, module_errors(0x04, kOneWireLost.data(), 10, e));
  TEST_ASSERT_TRUE(e[0].kind == ErrorKind::OneWireError);
  TEST_ASSERT_EQUAL_UINT8(1, e[0].detail);
  TEST_ASSERT_EQUAL_UINT32(1, module_errors(0x04, kOneWire85.data(), 10, e));
  TEST_ASSERT_TRUE(e[0].kind == ErrorKind::OneWire85);
  TEST_ASSERT_EQUAL_UINT8(0, e[0].detail);
  TEST_ASSERT_EQUAL_UINT32(1, module_errors(0x0B, kDaliPower.data(), 10, e));
  TEST_ASSERT_TRUE(e[0].kind == ErrorKind::DaliPowerFailure);
  TEST_ASSERT_EQUAL_UINT8(5, e[0].detail);
  TEST_ASSERT_EQUAL_UINT32(0, module_errors(0x04, kIo8Status.data(), 18, e));
  TEST_ASSERT_EQUAL_UINT32(0, module_errors(0x04, kAck.data(), 4, e));
  // State 1 (OK) is no error; a short record (byte_nr 1) is not read.
  const uint8_t ok[10] = {0xAA, 0x00, 0x06, 0x01, 0x0D, 0x02, 0x00, 0x01, 0x01, 0xA2};
  TEST_ASSERT_EQUAL_UINT32(0, module_errors(0x04, ok, 10, e));
  const uint8_t short_rec[9] = {0xAA, 0x00, 0x05, 0x01, 0x0D, 0x01, 0x00, 0x00, 0xA2};
  TEST_ASSERT_EQUAL_UINT32(0, module_errors(0x04, short_rec, 9, e));
  // Nine bad sensors in one reply: only kMaxModuleErrors are reported.
  Bytes many = {0xAA, 0x00, 0, 9};
  for (uint8_t i = 0; i < 9; ++i)
  {
    many.insert(many.end(), {0x0D, 0x02, 0x00, i, 0x00});
  }
  many[2] = static_cast<uint8_t>(many.size() - 2u);
  uint8_t x = 0;
  for (uint8_t b : many)
  {
    x ^= b;
  }
  many.push_back(x);
  TEST_ASSERT_EQUAL_UINT32(kMaxModuleErrors, module_errors(0x04, many.data(), static_cast<uint8_t>(many.size()), e));
}

// Error kind names in enum order.
void test_events_error_names()
{
  TEST_ASSERT_EQUAL_STRING("framing", error_name(ErrorKind::Framing));
  TEST_ASSERT_EQUAL_STRING("collision", error_name(ErrorKind::Collision));
  TEST_ASSERT_EQUAL_STRING("missing_reply", error_name(ErrorKind::MissingReply));
  TEST_ASSERT_EQUAL_STRING("orphan_reply", error_name(ErrorKind::OrphanReply));
  TEST_ASSERT_EQUAL_STRING("nack", error_name(ErrorKind::ModuleNack));
  TEST_ASSERT_EQUAL_STRING("dali_power", error_name(ErrorKind::DaliPowerFailure));
  TEST_ASSERT_EQUAL_STRING("?", error_name(static_cast<ErrorKind>(kErrorKinds)));
  TEST_ASSERT_EQUAL_UINT32(18, kErrorKinds);
}

// ---------------------------------------------------------------- splitter
// House bus Z-808: a dimmer reply `AA 00 07 01 01` + `02 10 00 00 BF` 1.8 ms apart is one frame with its pause.
void test_split_dimmer_reply_with_pause()
{
  Splitter s;
  Parts p;
  feed(s, {0xAA, 0x00, 0x07, 0x01, 0x01}, 1000, true, p);
  TEST_ASSERT_EQUAL_UINT32(0, p.got.size());
  TEST_ASSERT_EQUAL_UINT8(5, s.held_len());
  s.poll(2500, true, p);
  TEST_ASSERT_EQUAL_UINT32(0, p.got.size());
  const uint64_t last = 1000 + 1800 + 5 * kCharUs;
  feed(s, {0x02, 0x10, 0x00, 0x00, 0xBF}, last, true, p);
  TEST_ASSERT_EQUAL_UINT32(1, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].kind == PartKind::Frame);
  TEST_ASSERT_TRUE(p.got[0].bytes == kDimmerStatus);
  TEST_ASSERT_UINT32_WITHIN(3, 1800, p.got[0].pause_us);
  TEST_ASSERT_TRUE(p.got[0].end_us == last);
  TEST_ASSERT_UINT64_WITHIN(2, 1000 - 5 * kCharUs, p.got[0].start_us);
  TEST_ASSERT_EQUAL_UINT8(0, s.held_len());
}

// House bus Z-808: a master STATUS cut by 9 and 4 ms pauses (`AA 07` / `04` / `A9`) is one frame, not dropped while
// a poll on a quiet line runs inside the pauses.
void test_split_master_status_cut_twice()
{
  Splitter s;
  Parts p;
  feed(s, {0xAA, 0x07}, 1000, true, p);
  s.poll(9000, true, p);
  feed(s, {0x04}, 10000, true, p);
  s.poll(13900, true, p);
  TEST_ASSERT_EQUAL_UINT32(0, p.got.size());
  feed(s, {0xA9}, 14100, true, p);
  TEST_ASSERT_EQUAL_UINT32(1, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].kind == PartKind::Frame);
  TEST_ASSERT_TRUE(p.got[0].bytes == kStatus7);
  TEST_ASSERT_UINT32_WITHIN(2, 10000 - 1000 - kCharUs, p.got[0].pause_us);
  TEST_ASSERT_TRUE(p.got[0].end_us == 14100);
}

// A request and its reply in one UART chunk are two frames with times one character apart per byte.
void test_split_back_to_back_in_one_chunk()
{
  Splitter s;
  Parts p;
  feed(s, cat({kStatus11, kAck}), 5000, true, p);
  TEST_ASSERT_EQUAL_UINT32(2, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].bytes == kStatus11);
  TEST_ASSERT_TRUE(p.got[1].bytes == kAck);
  TEST_ASSERT_UINT64_WITHIN(2, 5000 - 4 * kCharUs, p.got[0].end_us);
  TEST_ASSERT_TRUE(p.got[1].end_us == 5000);
  TEST_ASSERT_EQUAL_UINT32(0, p.got[0].pause_us);
  TEST_ASSERT_EQUAL_UINT32(0, p.got[1].pause_us);
}

// Garbage: the corrupted SmartPanel reply `A0 AB` is one Garbage part when the line goes idle; a FORCEASK collision
// leaves one clean ACK and the garbled rest.
void test_split_garbage_and_collision()
{
  Splitter s;
  Parts p;
  feed(s, {0xA0, 0xAB}, 1000, false, p);
  TEST_ASSERT_EQUAL_UINT32(0, p.got.size());
  feed(s, {}, 1100, true, p);
  TEST_ASSERT_EQUAL_UINT32(1, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].kind == PartKind::Garbage);
  TEST_ASSERT_TRUE(p.got[0].bytes == (Bytes{0xA0, 0xAB}));
  p.got.clear();
  feed(s, cat({kAck, {0x5F, 0xFF, 0xAB}}), 3000, true, p);
  TEST_ASSERT_EQUAL_UINT32(2, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].kind == PartKind::Frame);
  TEST_ASSERT_TRUE(p.got[1].kind == PartKind::Garbage);
  TEST_ASSERT_TRUE(p.got[1].bytes == (Bytes{0x5F, 0xFF, 0xAB}));
  // Garbage before a frame is emitted first, in stream order.
  p.got.clear();
  feed(s, cat({{0x13, 0x37}, kStatus9}), 5000, true, p);
  TEST_ASSERT_EQUAL_UINT32(2, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].kind == PartKind::Garbage);
  TEST_ASSERT_TRUE(p.got[1].bytes == kStatus9);
}

// A frame start ends as Truncated only kPartialTimeoutUs after its last byte and only on a quiet line.
void test_split_partial_timeout()
{
  Splitter s;
  Parts p;
  feed(s, {0xAA, 0x00, 0x07, 0x01, 0x01}, 1000, true, p);
  TEST_ASSERT_TRUE(s.deadline_us() == 1000 + kPartialTimeoutUs);
  TEST_ASSERT_EQUAL_UINT32(15000, kPartialTimeoutUs);
  s.poll(1000 + kPartialTimeoutUs - 1, true, p);
  TEST_ASSERT_EQUAL_UINT32(0, p.got.size());
  s.poll(1000 + kPartialTimeoutUs, false, p);
  TEST_ASSERT_EQUAL_UINT32(0, p.got.size());
  s.poll(1000 + kPartialTimeoutUs, true, p);
  TEST_ASSERT_EQUAL_UINT32(1, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].kind == PartKind::Truncated);
  TEST_ASSERT_EQUAL_UINT32(5, p.got[0].bytes.size());
  TEST_ASSERT_TRUE(s.deadline_us() == 0);
  TEST_ASSERT_TRUE(s.oldest_us() == UINT64_MAX);
}

// A reply that lost its tail swallows the next request until its length is reached; the bad XOR is cut at the pause
// before that request's 0xAA, which is then found whole.
void test_split_bad_xor_resync_at_pause()
{
  Splitter s;
  Parts p;
  feed(s, {0xAA, 0x00, 0x05, 0x01, 0x02}, 1000, true, p);
  feed(s, kStatus11, 4000, true, p);
  TEST_ASSERT_EQUAL_UINT32(2, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].kind == PartKind::Truncated);
  TEST_ASSERT_TRUE(p.got[0].bytes == (Bytes{0xAA, 0x00, 0x05, 0x01, 0x02}));
  TEST_ASSERT_TRUE(p.got[1].kind == PartKind::Frame);
  TEST_ASSERT_TRUE(p.got[1].bytes == kStatus11);
}

// A frame start that timed out is cut at a pause when a frame start follows; the rest is scanned again.
void test_split_timeout_resync()
{
  Splitter s;
  Parts p;
  feed(s, {0xAA, 0x00, 0x0F, 0x03}, 1000, true, p);
  feed(s, {0xAA, 0x00, 0x07}, 3000, true, p);
  TEST_ASSERT_EQUAL_UINT32(0, p.got.size());
  s.poll(3000 + kPartialTimeoutUs, true, p);
  TEST_ASSERT_EQUAL_UINT32(2, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].kind == PartKind::Truncated);
  TEST_ASSERT_EQUAL_UINT32(4, p.got[0].bytes.size());
  TEST_ASSERT_TRUE(p.got[1].kind == PartKind::Truncated);
  TEST_ASSERT_EQUAL_UINT32(3, p.got[1].bytes.size());
}

// A bad XOR without a pause inside is a BadXor part of the table length.
void test_split_bad_xor_without_pause()
{
  Splitter s;
  Parts p;
  feed(s, cat({{0xAA, 0x0B, 0x04, 0xA6}, kAck}), 2000, true, p);
  TEST_ASSERT_EQUAL_UINT32(2, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].kind == PartKind::BadXor);
  TEST_ASSERT_EQUAL_UINT32(4, p.got[0].bytes.size());
  TEST_ASSERT_TRUE(p.got[1].bytes == kAck);
}

// Line flags go with the next part; flush hands out the garbage and the held start.
void test_split_flags_and_flush()
{
  Splitter s;
  Parts p;
  s.mark(flag::kFraming | flag::kGarbage);
  feed(s, kAck, 1000, true, p);
  TEST_ASSERT_EQUAL_UINT32(1, p.got.size());
  TEST_ASSERT_EQUAL_UINT8(flag::kFraming, p.got[0].flags);
  p.got.clear();
  feed(s, {0x01, 0x02, 0xAA, 0x00}, 2000, false, p);
  TEST_ASSERT_TRUE(s.oldest_us() < 2000);
  s.mark(flag::kBreak);
  s.flush(p);
  TEST_ASSERT_EQUAL_UINT32(2, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].kind == PartKind::Garbage);
  TEST_ASSERT_EQUAL_UINT8(flag::kBreak, p.got[0].flags);
  TEST_ASSERT_TRUE(p.got[1].kind == PartKind::Truncated);
  TEST_ASSERT_TRUE(p.got[1].bytes == (Bytes{0xAA, 0x00}));
  TEST_ASSERT_EQUAL_UINT8(0, p.got[1].flags);
  s.flush(p);
  TEST_ASSERT_EQUAL_UINT32(2, p.got.size());
}

// A long garbage run is cut into parts of kMaxFrame bytes; a pause before garbage closes the run before it.
void test_split_long_garbage_and_pause()
{
  Splitter s;
  Parts p;
  feed(s, Bytes(kMaxFrame + 3u, 0x55), 10000, false, p);
  TEST_ASSERT_EQUAL_UINT32(1, p.got.size());
  TEST_ASSERT_EQUAL_UINT32(kMaxFrame, p.got[0].bytes.size());
  feed(s, {0x55}, 12000, true, p);
  TEST_ASSERT_EQUAL_UINT32(2, p.got.size());
  TEST_ASSERT_EQUAL_UINT32(4, p.got[1].bytes.size());
  TEST_ASSERT_UINT32_WITHIN(3, 12000 - 10000 - kCharUs, p.got[1].pause_us);
  feed(s, {0x66}, 13000, false, p);
  feed(s, {0x77}, 20000, true, p);
  TEST_ASSERT_EQUAL_UINT32(3, p.got.size());
  TEST_ASSERT_TRUE(p.got[2].bytes == (Bytes{0x66, 0x77}));
  feed(s, {0x01}, 21000, false, p);
  feed(s, {0x02}, 25000, false, p); // no idle before it: the same run
  TEST_ASSERT_EQUAL_UINT32(3, p.got.size());
  s.poll(26000, true, p);
  TEST_ASSERT_EQUAL_UINT32(4, p.got.size());
  TEST_ASSERT_TRUE(p.got[3].bytes == (Bytes{0x01, 0x02}));
}

// Times never go back: a chunk estimated before the previous one is clamped; reset forgets everything.
void test_split_time_clamp_and_reset()
{
  Splitter s;
  Parts p;
  feed(s, {0xAA, 0x0B}, 5000, false, p);
  feed(s, {0x04, 0xA5}, 4000, true, p);
  TEST_ASSERT_EQUAL_UINT32(1, p.got.size());
  TEST_ASSERT_TRUE(p.got[0].end_us == 5000);
  feed(s, {0xAA, 0x00}, 6000, false, p);
  s.reset();
  TEST_ASSERT_EQUAL_UINT8(0, s.held_len());
  TEST_ASSERT_TRUE(s.oldest_us() == UINT64_MAX);
  feed(s, kAck, 100, true, p);
  TEST_ASSERT_EQUAL_UINT32(2, p.got.size());
}

// ---------------------------------------------------------------- tracker
// STATUS and its ACK: one transaction with the latency; no error.
void test_txn_status_and_reply()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kStatus11, 1000), ev);
  TEST_ASSERT_TRUE(t.deadline_us() == 21000);
  t.part(part_of(PartKind::Frame, kIo8Status, 1380 + 18 * kCharUs), ev);
  TEST_ASSERT_EQUAL_UINT32(0, ev.txns.size());
  t.poll(20999, ev);
  TEST_ASSERT_EQUAL_UINT32(0, ev.txns.size());
  t.poll(21000, ev);
  TEST_ASSERT_EQUAL_UINT32(1, ev.txns.size());
  TEST_ASSERT_TRUE(ev.txns[0].req == kStatus11);
  TEST_ASSERT_TRUE(ev.txns[0].rep == kIo8Status);
  TEST_ASSERT_EQUAL_UINT32(380, ev.txns[0].latency_us);
  TEST_ASSERT_EQUAL_UINT8(1, ev.txns[0].replies);
  TEST_ASSERT_EQUAL_UINT32(0, ev.errors.size());
  TEST_ASSERT_TRUE(t.deadline_us() == 0);
}

// No reply in 20 ms: MissingReply with the request as context; the same STATUS again is retry 1, then 2; a reply ends
// the retry chain.
void test_txn_missing_reply_and_retries()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kStatus9, 1000), ev);
  t.poll(21000, ev);
  TEST_ASSERT_EQUAL_UINT32(1, ev.errors.size());
  TEST_ASSERT_TRUE(ev.errors[0].kind == ErrorKind::MissingReply);
  TEST_ASSERT_EQUAL_UINT8(0x04, ev.errors[0].detail);
  TEST_ASSERT_TRUE(ev.errors[0].t_us == 21000);
  TEST_ASSERT_TRUE(ev.errors[0].req == kStatus9);
  TEST_ASSERT_EQUAL_UINT32(1, ev.txns.size());
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, ev.txns[0].latency_us);
  t.part(part_of(PartKind::Frame, kStatus9, 22000), ev);
  TEST_ASSERT_EQUAL_UINT32(2, ev.errors.size());
  TEST_ASSERT_TRUE(ev.errors[1].kind == ErrorKind::Retry);
  TEST_ASSERT_EQUAL_UINT8(1, ev.errors[1].detail);
  TEST_ASSERT_TRUE(ev.errors[1].bytes == kStatus9);
  t.part(part_of(PartKind::Frame, kStatus9, 30000), ev); // new request before the window: missing + retry 2
  TEST_ASSERT_EQUAL_UINT32(4, ev.errors.size());
  TEST_ASSERT_TRUE(ev.errors[2].kind == ErrorKind::MissingReply);
  TEST_ASSERT_TRUE(ev.errors[3].kind == ErrorKind::Retry);
  TEST_ASSERT_EQUAL_UINT8(2, ev.errors[3].detail);
  t.part(part_of(PartKind::Frame, kAck, 30500), ev);
  t.part(part_of(PartKind::Frame, kStatus9, 40000), ev);
  TEST_ASSERT_EQUAL_UINT32(4, ev.errors.size());
}

// A reply after the window of an unanswered request is late; any other reply without a request is an orphan.
void test_txn_late_and_orphan_reply()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kAck, 500), ev);
  TEST_ASSERT_EQUAL_UINT32(1, ev.errors.size());
  TEST_ASSERT_TRUE(ev.errors[0].kind == ErrorKind::OrphanReply);
  TEST_ASSERT_TRUE(ev.errors[0].req.empty());
  t.part(part_of(PartKind::Frame, kStatus11, 1000), ev);
  t.part(part_of(PartKind::Frame, kAck, 25000), ev); // the window ended at 21000
  TEST_ASSERT_EQUAL_UINT32(3, ev.errors.size());
  TEST_ASSERT_TRUE(ev.errors[1].kind == ErrorKind::MissingReply);
  TEST_ASSERT_TRUE(ev.errors[2].kind == ErrorKind::LateReply);
  TEST_ASSERT_EQUAL_UINT8(0x04, ev.errors[2].detail);
  TEST_ASSERT_TRUE(ev.errors[2].req == kStatus11);
  t.part(part_of(PartKind::Frame, kAck, 26000), ev);
  TEST_ASSERT_TRUE(ev.errors[3].kind == ErrorKind::OrphanReply);
  t.part(part_of(PartKind::Frame, kStatus9, 40000), ev); // not a retry: the late reply answered it
  TEST_ASSERT_EQUAL_UINT32(4, ev.errors.size());
}

// A second reply to a STATUS is extra; a record frame may get several (one per record).
void test_txn_extra_reply()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kStatus11, 1000), ev);
  t.part(part_of(PartKind::Frame, kAck, 1500), ev);
  t.part(part_of(PartKind::Frame, kAck, 1900), ev);
  TEST_ASSERT_EQUAL_UINT32(1, ev.errors.size());
  TEST_ASSERT_TRUE(ev.errors[0].kind == ErrorKind::ExtraReply);
  TEST_ASSERT_EQUAL_UINT8(0x04, ev.errors[0].detail);
  t.part(part_of(PartKind::Frame, kSetOutOff, 3000), ev);
  TEST_ASSERT_EQUAL_UINT8(2, ev.txns[0].replies);
  t.part(part_of(PartKind::Frame, kNack, 3500), ev);
  t.part(part_of(PartKind::Frame, kAck, 3900), ev);
  TEST_ASSERT_EQUAL_UINT32(2, ev.errors.size());
  TEST_ASSERT_TRUE(ev.errors[1].kind == ErrorKind::ModuleNack);
  TEST_ASSERT_EQUAL_UINT8(0xF0, ev.errors[1].detail);
  t.flush(5000, ev);
  TEST_ASSERT_EQUAL_UINT32(2, ev.txns.size());
  TEST_ASSERT_EQUAL_UINT8(2, ev.txns[1].replies);
  TEST_ASSERT_TRUE(ev.txns[1].rep == kNack);
}

// Every answer to a broadcast is a transaction of its own; garbage while it is open is a collision.
void test_txn_broadcast_answers_and_collision()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kForceAsk, 1000), ev);
  t.part(part_of(PartKind::Frame, kAck, 1400), ev);
  const Bytes junk = {0x5F, 0xFF};
  t.part(part_of(PartKind::Garbage, junk, 1700), ev);
  t.part(part_of(PartKind::Frame, kAck, 2100), ev);
  TEST_ASSERT_EQUAL_UINT32(1, ev.txns.size());
  TEST_ASSERT_EQUAL_UINT32(1, ev.errors.size());
  TEST_ASSERT_TRUE(ev.errors[0].kind == ErrorKind::Collision);
  TEST_ASSERT_TRUE(ev.errors[0].req == kForceAsk);
  t.poll(21000, ev);
  TEST_ASSERT_EQUAL_UINT32(2, ev.txns.size());
  TEST_ASSERT_TRUE(ev.txns[1].req == kForceAsk);
  TEST_ASSERT_EQUAL_UINT8(1, ev.txns[1].replies);
  TEST_ASSERT_EQUAL_UINT32(1, ev.errors.size());
  // Garbage with an addressed request open is plain garbage.
  t.part(part_of(PartKind::Frame, kStatus11, 30000), ev);
  t.part(part_of(PartKind::Garbage, junk, 30500), ev);
  TEST_ASSERT_TRUE(ev.errors[1].kind == ErrorKind::Garbage);
}

// A damaged reply (bad XOR, truncated) is an error and keeps the request from being reported missing; it is still
// unanswered, so the repeat is a retry.
void test_txn_damaged_reply()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kStatus11, 1000), ev);
  const Bytes bad = {0xAA, 0x00, 0x01, 0xAC};
  t.part(part_of(PartKind::BadXor, bad, 1400), ev);
  t.poll(21000, ev);
  TEST_ASSERT_EQUAL_UINT32(1, ev.errors.size());
  TEST_ASSERT_TRUE(ev.errors[0].kind == ErrorKind::BadXor);
  TEST_ASSERT_TRUE(ev.errors[0].bytes == bad);
  TEST_ASSERT_TRUE(ev.txns[0].damaged);
  t.part(part_of(PartKind::Frame, kStatus11, 22000), ev);
  TEST_ASSERT_TRUE(ev.errors[1].kind == ErrorKind::Retry);
  const Bytes part = {0xAA, 0x00, 0x07};
  t.part(part_of(PartKind::Truncated, part, 22500), ev);
  TEST_ASSERT_TRUE(ev.errors[2].kind == ErrorKind::Truncated);
  t.line_error(ErrorKind::Framing, 22600, part.data(), 3, ev);
  TEST_ASSERT_TRUE(ev.errors[3].kind == ErrorKind::Framing);
  TEST_ASSERT_TRUE(ev.errors[3].req == kStatus11);
  TEST_ASSERT_TRUE(ev.errors[3].bytes == part);
  t.poll(42000, ev);
  TEST_ASSERT_EQUAL_UINT32(4, ev.errors.size());
}

// Wrong reply layout and the module error records are reported with the request as context.
void test_txn_bad_length_and_module_errors()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kGetVer9, 1000), ev);
  t.part(part_of(PartKind::Frame, kShortVerReply, 1500), ev);
  TEST_ASSERT_EQUAL_UINT32(1, ev.errors.size());
  TEST_ASSERT_TRUE(ev.errors[0].kind == ErrorKind::BadLength);
  TEST_ASSERT_EQUAL_UINT8(0xF9, ev.errors[0].detail);
  TEST_ASSERT_TRUE(ev.errors[0].req == kGetVer9);
  t.part(part_of(PartKind::Frame, kStatus9, 3000), ev);
  t.part(part_of(PartKind::Frame, kOneWireLost, 3500), ev);
  TEST_ASSERT_TRUE(ev.errors[1].kind == ErrorKind::OneWireError);
  TEST_ASSERT_TRUE(ev.errors[1].bytes == kOneWireLost);
  t.part(part_of(PartKind::Frame, kStatus9, 5000), ev);
  t.part(part_of(PartKind::Frame, kDaliPower, 5500), ev);
  TEST_ASSERT_TRUE(ev.errors[2].kind == ErrorKind::DaliPowerFailure);
  TEST_ASSERT_EQUAL_UINT32(3, ev.errors.size());
}

// SEEK reply (SN, hwType) + SETLOCADDR of that SN: the address gets the module type, which the next transaction to it
// carries; SEEK replies come within the 1015 ms collection, each a transaction, without MissingReply.
void test_txn_learns_module_type()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kSeek, 1000), ev);
  TEST_ASSERT_TRUE(t.deadline_us() == 1000 + kSeekCollectUs);
  t.part(part_of(PartKind::Frame, kSeekReply, 500000), ev);
  t.part(part_of(PartKind::Frame, kSetLocAddr9, 1020000), ev);
  TEST_ASSERT_EQUAL_UINT8(0x1E, t.module_of(9));
  TEST_ASSERT_EQUAL_UINT8(0, t.module_of(8));
  t.part(part_of(PartKind::Frame, kAck, 1020400), ev);
  t.part(part_of(PartKind::Frame, kStatus9, 1030000), ev);
  t.part(part_of(PartKind::Frame, kAck, 1030400), ev);
  t.flush(1040000, ev);
  TEST_ASSERT_EQUAL_UINT32(3, ev.txns.size());
  TEST_ASSERT_TRUE(ev.txns[0].rep == kSeekReply);
  TEST_ASSERT_EQUAL_UINT8(0, ev.txns[1].module);
  TEST_ASSERT_EQUAL_UINT8(0x1E, ev.txns[2].module);
  TEST_ASSERT_EQUAL_UINT32(0, ev.errors.size());
  // A SEEK without any reply is no error.
  t.part(part_of(PartKind::Frame, kSeek, 2000000), ev);
  t.poll(4000000, ev);
  TEST_ASSERT_EQUAL_UINT32(0, ev.errors.size());
  t.reset();
  TEST_ASSERT_EQUAL_UINT8(0, t.module_of(9));
}

// Learning keeps a full SN table bounded: the 33rd SN replaces the oldest; an unknown SN assigns nothing.
void test_txn_seen_table_bound()
{
  Tracker t;
  Events ev;
  for (uint32_t i = 0; i <= kSeenModules; ++i)
  {
    t.part(part_of(PartKind::Frame, kSeek, 1000 + i * 2000000ull), ev);
    Bytes rep = {0xAA, 0x00, 0x08, static_cast<uint8_t>(i), 0, 0, 0, static_cast<uint8_t>(0x40 + i), 1, 2, 0};
    uint8_t x = 0;
    for (std::size_t k = 0; k + 1 < rep.size(); ++k)
    {
      x ^= rep[k];
    }
    rep.back() = x;
    t.part(part_of(PartKind::Frame, rep, 2000 + i * 2000000ull), ev);
  }
  // SN 0 was replaced by SN 32; SN 32 is known.
  Bytes set = {0xAA, 0xFF, 0x02, 0, 0, 0, 0, 0x05, 0};
  auto fix = [](Bytes &b) {
    uint8_t x = 0;
    for (std::size_t k = 0; k + 1 < b.size(); ++k)
    {
      x ^= b[k];
    }
    b.back() = x;
  };
  fix(set);
  t.part(part_of(PartKind::Frame, set, 90000000), ev);
  TEST_ASSERT_EQUAL_UINT8(0, t.module_of(5));
  set[3] = 32;
  fix(set);
  t.part(part_of(PartKind::Frame, set, 91000000), ev);
  TEST_ASSERT_EQUAL_UINT8(0x60, t.module_of(5));
  set[3] = 1;
  fix(set);
  t.part(part_of(PartKind::Frame, set, 92000000), ev);
  TEST_ASSERT_EQUAL_UINT8(0x41, t.module_of(5));
}

// A module DL broadcast is a transaction of its own and leaves the open request untouched.
void test_txn_module_broadcast()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kStatus11, 1000), ev);
  t.part(part_of(PartKind::Frame, kDlEvent, 1200), ev);
  TEST_ASSERT_EQUAL_UINT32(1, ev.txns.size());
  TEST_ASSERT_TRUE(ev.txns[0].req == kDlEvent);
  TEST_ASSERT_TRUE(ev.txns[0].rep.empty());
  t.part(part_of(PartKind::Frame, kAck, 1500), ev);
  t.flush(30000, ev);
  TEST_ASSERT_EQUAL_UINT32(2, ev.txns.size());
  TEST_ASSERT_TRUE(ev.txns[1].rep == kAck);
  TEST_ASSERT_EQUAL_UINT32(0, ev.errors.size());
}

// flush inside the window closes the request without MissingReply; a request without reply expectation gets none.
void test_txn_flush_inside_window()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kStatus11, 1000), ev);
  t.flush(5000, ev);
  TEST_ASSERT_EQUAL_UINT32(1, ev.txns.size());
  TEST_ASSERT_EQUAL_UINT32(0, ev.errors.size());
  const Bytes reset = {0xAA, 0xFF, 0x07, 0x52};
  t.part(part_of(PartKind::Frame, reset, 6000), ev);
  t.poll(30000, ev);
  TEST_ASSERT_EQUAL_UINT32(0, ev.errors.size());
  TEST_ASSERT_EQUAL_UINT32(2, ev.txns.size());
}

// The first example of a key is stored; copies only count; distinct payloads up to kExamplesPerKey; the same payload
// kMaxKeys keys at most (16 blocks of 32 plus the index = 17 allocations); the next new key counts as overflow and a
// ---------------------------------------------------------------- error log
// Repeats of the same error of the same module are one group with its count, first and last time and the last bytes;
// groups are ordered by their last time, newest first.
void test_errlog_groups_repeats()
{
  ErrorLog log;
  log.clear();
  LoggedError x;
  TEST_ASSERT_FALSE(log.get(0, x));
  const Bytes req12 = {0xAA, 0x0C, 0x04, 0xA2};
  ErrorEvent e;
  e.kind = ErrorKind::MissingReply;
  e.detail = 0x04;
  e.addr = 12;
  e.hw = 0x1A;
  e.req = req12.data();
  e.req_len = 4;
  for (uint64_t t = 1; t <= 3; ++t)
  {
    e.t_us = t * 1000u;
    e.req_end_us = t * 1000u - 20000u;
    log.add(e);
  }
  e.addr = 14;
  e.t_us = 4000;
  log.add(e);
  e.addr = 12;
  e.kind = ErrorKind::BadXor;
  e.t_us = 5000;
  log.add(e);
  e.kind = ErrorKind::MissingReply;
  e.t_us = 6000;
  log.add(e);
  TEST_ASSERT_EQUAL_UINT32(6, log.total());
  TEST_ASSERT_EQUAL_UINT32(5, log.count(ErrorKind::MissingReply));
  TEST_ASSERT_EQUAL_UINT32(3, log.size());
  TEST_ASSERT_TRUE(log.get(0, x));
  TEST_ASSERT_TRUE(x.kind == ErrorKind::MissingReply);
  TEST_ASSERT_EQUAL_UINT8(12, x.addr);
  TEST_ASSERT_EQUAL_UINT8(0x1A, x.hw);
  TEST_ASSERT_EQUAL_UINT32(4, x.count);
  TEST_ASSERT_TRUE(x.first_us == 1000);
  TEST_ASSERT_TRUE(x.t_us == 6000);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(req12.data(), x.req, 4);
  TEST_ASSERT_TRUE(log.get(1, x));
  TEST_ASSERT_TRUE(x.kind == ErrorKind::BadXor);
  TEST_ASSERT_TRUE(log.get(2, x));
  TEST_ASSERT_EQUAL_UINT8(14, x.addr);
  TEST_ASSERT_EQUAL_UINT32(1, x.count);
  TEST_ASSERT_FALSE(log.get(3, x));
  // Another detail (request code) is another group.
  e.detail = 0xF0;
  log.add(e);
  TEST_ASSERT_EQUAL_UINT32(4, log.size());
  log.clear();
  TEST_ASSERT_EQUAL_UINT32(0, log.size());
  TEST_ASSERT_EQUAL_UINT32(0, log.total());
  TEST_ASSERT_EQUAL_UINT32(0, log.count(ErrorKind::MissingReply));
}

// Retry numbers 1, 2, 3 of one module are one group that shows the highest number.
void test_errlog_retry_one_group()
{
  ErrorLog log;
  log.clear();
  ErrorEvent e;
  e.kind = ErrorKind::Retry;
  e.addr = 14;
  for (uint8_t n : {1, 2, 3, 1, 2})
  {
    e.detail = n;
    log.add(e);
  }
  TEST_ASSERT_EQUAL_UINT32(1, log.size());
  LoggedError x;
  TEST_ASSERT_TRUE(log.get(0, x));
  TEST_ASSERT_EQUAL_UINT32(5, x.count);
  TEST_ASSERT_EQUAL_UINT8(3, x.detail);
}

// At most kErrorGroups groups: a further new group only counts as overflow (still in the kind counts); a known group
// still updates.  Oversized lengths are cut to kMaxFrame; an unknown kind counts only in the total.
void test_errlog_bounds()
{
  ErrorLog log;
  log.clear();
  ErrorEvent e;
  e.kind = ErrorKind::Garbage;
  for (std::size_t a = 1; a <= kErrorGroups; ++a)
  {
    e.addr = static_cast<uint8_t>(a);
    log.add(e);
  }
  TEST_ASSERT_EQUAL_UINT32(kErrorGroups, log.size());
  e.addr = static_cast<uint8_t>(kErrorGroups + 1u);
  log.add(e);
  TEST_ASSERT_EQUAL_UINT32(1, log.overflow());
  TEST_ASSERT_EQUAL_UINT32(kErrorGroups + 1u, log.count(ErrorKind::Garbage));
  const Bytes big(40, 0x33);
  e.addr = 1;
  e.bytes = big.data();
  e.len = 40;
  e.req = big.data();
  e.req_len = 40;
  log.add(e);
  LoggedError x;
  TEST_ASSERT_TRUE(log.get(0, x));
  TEST_ASSERT_EQUAL_UINT8(1, x.addr);
  TEST_ASSERT_EQUAL_UINT32(2, x.count);
  TEST_ASSERT_EQUAL_UINT8(kMaxFrame, x.len);
  TEST_ASSERT_EQUAL_UINT8(kMaxFrame, x.req_len);
  e.kind = static_cast<ErrorKind>(kErrorKinds);
  e.len = 0;
  e.req_len = 0;
  log.add(e);
  TEST_ASSERT_EQUAL_UINT32(kErrorGroups + 3u, log.total());
}

// ---------------------------------------------------------------- modules
// Family inference from the reply shapes of the captured bus and the module docs; DI/DO alone infers nothing.
void test_modules_family_inference()
{
  TEST_ASSERT_TRUE(family_of_reply(0x04, kSpBlock.data(), 17) == Family::SmartPanel);
  TEST_ASSERT_TRUE(family_of_reply(0x04, kDimmerStatus.data(), 10) == Family::Dimmer);
  TEST_ASSERT_TRUE(family_of_reply(0x04, kIo8Status.data(), 18) == Family::Unknown);
  TEST_ASSERT_TRUE(family_of_reply(0x04, kDaliPower.data(), 10) == Family::DaliMaster);
  const Bytes roller = {0xAA, 0x00, 0x08, 0x01, 0x16, 0x03, 0x00, 0x01, 0x64, 0x00, 0xC0};
  Bytes r = roller;
  r.back() = 0;
  for (std::size_t i = 0; i + 1 < r.size(); ++i)
  {
    r.back() ^= r[i];
  }
  TEST_ASSERT_TRUE(family_of_reply(0x04, r.data(), static_cast<uint8_t>(r.size())) == Family::RollerShutter);
  const Bytes touch = {0xAA, 0x00, 0x06, 0x01, 0x06, 0x01, 0x01, 0x00, 0xAB};
  TEST_ASSERT_TRUE(family_of_reply(0x04, touch.data(), 9) == Family::TouchPanel);
  const Bytes rgbw = {0xAA, 0x00, 0x06, 0x01, 0x04, 0x02, 0x08, 0x00, 0x80, 0x29};
  TEST_ASSERT_TRUE(family_of_reply(0x0B, rgbw.data(), 10) == Family::LedRgbw);
  Bytes analog = {0xAA, 0x00, 0x13, 0x01, 0x02, 0x0E, 0x10};
  analog.insert(analog.end(), 14, 0x00);
  analog[2] = static_cast<uint8_t>(analog.size() - 2u);
  uint8_t x = 0;
  for (uint8_t b : analog)
  {
    x ^= b;
  }
  analog.push_back(x);
  TEST_ASSERT_TRUE(family_of_reply(0x04, analog.data(), static_cast<uint8_t>(analog.size())) == Family::AnalogIn);
  TEST_ASSERT_TRUE(family_of_reply(0x04, kAck.data(), 4) == Family::Unknown);
  TEST_ASSERT_TRUE(family_of_reply(0xF9, kVerReply.data(), 7) == Family::Unknown);
  TEST_ASSERT_TRUE(family_of_reply(0x02, kOneWireLost.data(), 10) == Family::Unknown);
  Bytes p31(26, 0);
  p31[0] = 0xAA;
  p31[1] = 0x05;
  p31[2] = 0x31;
  TEST_ASSERT_TRUE(family_of_request(p31.data(), 26) == Family::SmartPanel);
  const Bytes kbd = {0xAA, 0x05, 0x17, 0x01, 0x00, 0x00, 0x00};
  TEST_ASSERT_TRUE(family_of_request(kbd.data(), 7) == Family::SmartPanel);
  TEST_ASSERT_TRUE(family_of_request(kStatus11.data(), 4) == Family::Unknown);
  p31[1] = 0xFF;
  TEST_ASSERT_TRUE(family_of_request(p31.data(), 26) == Family::Unknown);
  TEST_ASSERT_TRUE(family_of_request(kAck.data(), 3) == Family::Unknown);
  TEST_ASSERT_EQUAL_STRING("DIMMER", family_name(Family::Dimmer));
  TEST_ASSERT_EQUAL_STRING("SMART_PANEL", family_name(Family::SmartPanel));
  TEST_ASSERT_EQUAL_STRING("", family_name(Family::Unknown));
  TEST_ASSERT_EQUAL_STRING("", family_name(static_cast<Family>(99)));
  TEST_ASSERT_EQUAL_STRING("DIMMER_MOSFET_DIN", hw_name(0x1A));
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", hw_name(0x1E));
  TEST_ASSERT_EQUAL_STRING("", hw_name(0x77));
}

// Per address: polls, replies, missed replies, retries and other errors; SN from SETLOCADDR, hwType from SEEK + it;
// the hwType name wins over the inferred family; the first inferred family stays.
void test_modules_table_counts_and_types()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kStatus9, 1000), ev);
  t.part(part_of(PartKind::Frame, kDimmerStatus, 1500), ev);
  t.part(part_of(PartKind::Frame, kStatus9, 10000), ev);
  t.poll(30000, ev);
  t.part(part_of(PartKind::Frame, kStatus9, 31000), ev);
  t.part(part_of(PartKind::Frame, kIo8Status, 31500), ev);
  const Bytes junk = {0x13};
  t.part(part_of(PartKind::Garbage, junk, 31800), ev);
  const ModuleInfo &m = t.modules().at(9);
  TEST_ASSERT_EQUAL_UINT32(3, m.polls);
  TEST_ASSERT_EQUAL_UINT32(2, m.replies);
  TEST_ASSERT_EQUAL_UINT32(1, m.missed);
  TEST_ASSERT_EQUAL_UINT32(1, m.retries);
  TEST_ASSERT_EQUAL_UINT32(1, m.errors);
  TEST_ASSERT_TRUE(m.family == Family::Dimmer);
  TEST_ASSERT_EQUAL_STRING("DIMMER", type_name(m));
  TEST_ASSERT_FALSE(m.sn_known);
  TEST_ASSERT_TRUE(t.modules().active(9));
  TEST_ASSERT_FALSE(t.modules().active(8));
  // Every error names the module of its request.
  TEST_ASSERT_EQUAL_UINT32(3, ev.errors.size());
  t.part(part_of(PartKind::Frame, kSeek, 100000), ev);
  t.part(part_of(PartKind::Frame, kSeekReply, 200000), ev);
  t.part(part_of(PartKind::Frame, kSetLocAddr9, 1200000), ev);
  TEST_ASSERT_TRUE(t.modules().at(9).sn_known);
  TEST_ASSERT_EQUAL_UINT32(0xDE005A01u, t.modules().at(9).sn);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", type_name(t.modules().at(9)));
  // SETLOCADDR of an SN without SEEK: SN known, no hwType.
  Bytes set = kSetLocAddr9;
  set[3] = 0x02;
  set[7] = 0x08;
  set.back() = 0;
  for (std::size_t i = 0; i + 1 < set.size(); ++i)
  {
    set.back() ^= set[i];
  }
  t.part(part_of(PartKind::Frame, set, 1300000), ev);
  TEST_ASSERT_TRUE(t.modules().at(8).sn_known);
  TEST_ASSERT_EQUAL_UINT8(0, t.modules().at(8).hw);
  TEST_ASSERT_EQUAL_STRING("", type_name(t.modules().at(8)));
}

// An error carries the address, hwType and family of its context request; a broadcast context has address 0.
void test_modules_error_names_module()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kStatus9, 1000), ev);
  t.part(part_of(PartKind::Frame, kDimmerStatus, 1500), ev);
  t.part(part_of(PartKind::Frame, kStatus9, 10000), ev);
  t.poll(30000, ev);
  TEST_ASSERT_EQUAL_UINT32(1, ev.errors.size());
  TEST_ASSERT_EQUAL_UINT8(9, ev.errors[0].addr);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(Family::Dimmer), ev.errors[0].family);
  t.part(part_of(PartKind::Frame, kForceAsk, 40000), ev);
  const Bytes junk = {0x13};
  t.part(part_of(PartKind::Garbage, junk, 40500), ev);
  TEST_ASSERT_EQUAL_UINT8(0, ev.errors[1].addr);
  t.part(part_of(PartKind::Frame, kSetOutOff, 50000), ev);
  t.part(part_of(PartKind::Frame, kNack, 50400), ev);
  TEST_ASSERT_EQUAL_UINT8(13, ev.errors[2].addr);
}

// ---------------------------------------------------------------- line facts

// The line is the fixed 115200 8N1: 10 bits and 86 805 ns per character; the receive time-out is 4 characters.
void test_line_facts_115200_8n1()
{
  TEST_ASSERT_EQUAL_UINT32(115200, kBaud);
  TEST_ASSERT_EQUAL_UINT8(8, kDataBits);
  TEST_ASSERT_EQUAL_UINT8(1, kStopBits);
  TEST_ASSERT_EQUAL_UINT8(10, kBitsPerChar);
  TEST_ASSERT_EQUAL_UINT32(86805, kCharNs);
  TEST_ASSERT_EQUAL_UINT8(4, kRxTimeoutChars);
}

// A time-out chunk ended 4 characters (347 us) before its event, a threshold chunk at it; never below 0.
void test_line_chunk_end()
{
  TEST_ASSERT_TRUE(chunk_end_us(10000, false) == 10000);
  TEST_ASSERT_TRUE(chunk_end_us(10000, true) == 10000 - 347);
  TEST_ASSERT_TRUE(chunk_end_us(347, true) == 0);
  TEST_ASSERT_TRUE(chunk_end_us(348, true) == 1);
  TEST_ASSERT_TRUE(chunk_end_us(100, true) == 0);
}

// ---------------------------------------------------------------- module table additions

// The time of the last valid reply is kept per address; reset_counts() keeps it, reset() forgets it.
void test_modules_last_reply_time()
{
  Tracker t;
  Events ev;
  t.part(part_of(PartKind::Frame, kStatus9, 1000), ev);
  t.part(part_of(PartKind::Frame, kAck, 1700), ev);
  TEST_ASSERT_TRUE(t.modules().at(9).last_reply_us == 1700 - 4 * kCharUs);
  TEST_ASSERT_TRUE(t.modules().at(11).last_reply_us == 0);
  t.part(part_of(PartKind::Frame, kStatus9, 50000), ev);
  t.poll(80000, ev);
  TEST_ASSERT_TRUE(t.modules().at(9).last_reply_us == 1700 - 4 * kCharUs);
  t.reset_module_counts();
  TEST_ASSERT_TRUE(t.modules().at(9).last_reply_us == 1700 - 4 * kCharUs);
  t.reset();
  TEST_ASSERT_TRUE(t.modules().at(9).last_reply_us == 0);
}

// A seeded address has its serial and type at once; a SETLOCADDR of the same serial keeps them, one of another
// serial (a swapped module) drops the old type; addresses 0 and 255 are refused.
void test_modules_seed_and_swap()
{
  ModuleTable m;
  m.reset();
  TEST_ASSERT_FALSE(m.seed(0, 1, 0x1E));
  TEST_ASSERT_FALSE(m.seed(255, 1, 0x1E));
  TEST_ASSERT_FALSE(m.active(0));
  TEST_ASSERT_TRUE(m.seed(9, 0xDE005A01u, 0x1E));
  TEST_ASSERT_TRUE(m.at(9).sn_known);
  TEST_ASSERT_EQUAL_UINT32(0xDE005A01u, m.at(9).sn);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", type_name(m.at(9)));
  TEST_ASSERT_TRUE(m.active(9));
  m.note_request(kSetLocAddr9.data(), static_cast<uint8_t>(kSetLocAddr9.size()));
  TEST_ASSERT_EQUAL_UINT8(0x1E, m.at(9).hw);
  // The same serial at another address takes the type from the SEEK table the seed filled.
  Bytes set = kSetLocAddr9;
  set[7] = 0x0A;
  set.back() = static_cast<uint8_t>(set.back() ^ 0x09 ^ 0x0A);
  m.note_request(set.data(), static_cast<uint8_t>(set.size()));
  TEST_ASSERT_EQUAL_UINT8(0x1E, m.at(10).hw);
  // Another serial at address 9: the old type goes, the dimmer family it showed too.
  m.note_reply(kStatus9.data(), 4, kDimmerStatus.data(), static_cast<uint8_t>(kDimmerStatus.size()), 5000);
  set = kSetLocAddr9;
  set[3] = 0x02;
  set.back() = static_cast<uint8_t>(set.back() ^ 0x01 ^ 0x02);
  m.note_request(set.data(), static_cast<uint8_t>(set.size()));
  TEST_ASSERT_EQUAL_UINT32(0xDE005A02u, m.at(9).sn);
  TEST_ASSERT_EQUAL_UINT8(0, m.at(9).hw);
  TEST_ASSERT_TRUE(m.at(9).family == Family::Unknown);
  // A seed without a type gives the serial only.
  TEST_ASSERT_TRUE(m.seed(12, 77, 0));
  TEST_ASSERT_EQUAL_UINT8(0, m.at(12).hw);
  TEST_ASSERT_TRUE(m.at(12).sn_known);
}

// ---------------------------------------------------------------- pipeline

// Two observers get every part, transaction and error in the same order; a third registration of the same observer
// is refused, as is one beyond kMaxObservers; start() keeps them.
void test_analyzer_observers()
{
  ErrorLog log;
  Analyzer a(log);
  Recorder r1;
  Recorder r2;
  Recorder spare[kMaxObservers];
  TEST_ASSERT_TRUE(a.add_observer(r1));
  TEST_ASSERT_TRUE(a.add_observer(r2));
  TEST_ASSERT_FALSE(a.add_observer(r1));
  TEST_ASSERT_TRUE(a.add_observer(spare[0]));
  TEST_ASSERT_TRUE(a.add_observer(spare[1]));
  TEST_ASSERT_FALSE(a.add_observer(spare[2]));
  a.start();
  const Bytes both = cat({kStatus11, kAck});
  a.bytes(both.data(), both.size(), 10000, true);
  a.bytes(both.data(), both.size(), 40000, true);
  a.bytes(kStatus9.data(), 4, 70000, true);
  a.poll(100000, true);
  for (const Recorder *r : {&r1, &r2})
  {
    TEST_ASSERT_EQUAL_UINT32(5, r->parts.size());
    TEST_ASSERT_TRUE(r->parts[0].bytes == kStatus11);
    TEST_ASSERT_TRUE(r->parts[1].bytes == kAck);
    TEST_ASSERT_EQUAL_UINT32(3, r->txns.size());
    TEST_ASSERT_TRUE(r->txns[0].req == kStatus11);
    TEST_ASSERT_TRUE(r->txns[0].rep == kAck);
    TEST_ASSERT_TRUE(r->txns[2].rep.empty());
    TEST_ASSERT_EQUAL_UINT32(1, r->errors.size());
    TEST_ASSERT_TRUE(r->errors[0].kind == ErrorKind::MissingReply);
  }
  TEST_ASSERT_EQUAL_UINT32(1, log.count(ErrorKind::MissingReply));
  TEST_ASSERT_EQUAL_UINT32(3, a.counts().transactions);
  TEST_ASSERT_TRUE(a.counts().frames == 5);
  TEST_ASSERT_TRUE(a.counts().parts == 5);
  TEST_ASSERT_TRUE(a.counts().bytes == 20);
  a.start();
  a.bytes(both.data(), both.size(), 10000, true);
  a.finish(11000);
  TEST_ASSERT_EQUAL_UINT32(7, r1.parts.size());
  TEST_ASSERT_EQUAL_UINT32(4, r2.txns.size());
}

// Without an observer the pipeline still counts and logs.
void test_analyzer_no_observer()
{
  ErrorLog log;
  Analyzer a(log);
  a.start();
  a.bytes(kStatus11.data(), 4, 1000, true);
  a.poll(50000, true);
  TEST_ASSERT_EQUAL_UINT32(1, a.counts().transactions);
  TEST_ASSERT_EQUAL_UINT32(1, log.count(ErrorKind::MissingReply));
  TEST_ASSERT_TRUE(a.deadline_us() == 0);
}

// An observer that overrides nothing takes every part, transaction and error with the empty defaults.
void test_analyzer_default_observer()
{
  struct Quiet final : public Observer
  {
  };
  ErrorLog log;
  Analyzer a(log);
  Quiet q;
  TEST_ASSERT_TRUE(a.add_observer(q));
  a.start();
  a.bytes(kStatus11.data(), 4, 1000, true);
  a.poll(50000, true);
  TEST_ASSERT_EQUAL_UINT32(1, a.counts().transactions);
  TEST_ASSERT_EQUAL_UINT32(1, log.count(ErrorKind::MissingReply));
}

// A dimmer reply held in the splitter across a long poll is not reported missing; its latency is measured.
void test_analyzer_held_reply_not_missing()
{
  ErrorLog log;
  Analyzer a(log);
  Recorder out;
  (void)a.add_observer(out);
  a.start();
  a.bytes(kStatus11.data(), 4, 1000 + 347, true);
  const Bytes head(kDimmerStatus.begin(), kDimmerStatus.begin() + 5);
  const Bytes tail(kDimmerStatus.begin() + 5, kDimmerStatus.end());
  a.bytes(head.data(), head.size(), 3200 + 347, true);
  a.poll(22000, false);
  TEST_ASSERT_EQUAL_UINT32(0, out.errors.size());
  TEST_ASSERT_TRUE(a.deadline_us() == 3200 + kPartialTimeoutUs);
  a.bytes(tail.data(), tail.size(), 22500 + 347, true);
  a.poll(60000, true);
  TEST_ASSERT_EQUAL_UINT32(0, out.errors.size());
  TEST_ASSERT_EQUAL_UINT32(1, out.txns.size());
  TEST_ASSERT_TRUE(out.txns[0].rep == kDimmerStatus);
  TEST_ASSERT_UINT32_WITHIN(3, 3200 - 4 * kCharUs - kCharUs - 1000, out.txns[0].latency_us);
  TEST_ASSERT_UINT32_WITHIN(3, 22500 - 4 * kCharUs - 3200 - kCharUs, out.txns[0].pause_us);
  TEST_ASSERT_EQUAL_UINT32(1, a.counts().replies_timed);
  TEST_ASSERT_EQUAL_UINT32(out.txns[0].latency_us, a.counts().latency_min_us);
  TEST_ASSERT_EQUAL_UINT32(out.txns[0].latency_us, a.counts().latency_max_us);
  TEST_ASSERT_TRUE(a.deadline_us() == 0);
}

// The reply window of a request is not closed while the UART still holds unread input: a poll after the deadline
// with the line not quiet reports nothing, the reply read next is attached; on a quiet line the same poll reports the
// missing reply.
void test_analyzer_horizon_unread_input()
{
  ErrorLog log;
  Analyzer a(log);
  Recorder out;
  (void)a.add_observer(out);
  a.start();
  a.bytes(kStatus11.data(), 4, 1000 + 347, true);
  TEST_ASSERT_TRUE(a.deadline_us() == 1000 + kReplyTimeoutUs);
  a.poll(1000 + kReplyTimeoutUs + 100, false);
  TEST_ASSERT_EQUAL_UINT32(0, out.errors.size());
  TEST_ASSERT_EQUAL_UINT32(0, out.txns.size());
  // The ACK whose last byte ended right at the deadline: it started before it and belongs to the request.
  a.bytes(kAck.data(), 4, 1000 + kReplyTimeoutUs + 347, true);
  a.poll(1000 + kReplyTimeoutUs + 30000, true);
  TEST_ASSERT_EQUAL_UINT32(0, out.errors.size());
  TEST_ASSERT_EQUAL_UINT32(1, out.txns.size());
  TEST_ASSERT_TRUE(out.txns[0].rep == kAck);
  // Without input on its way the window closes at its deadline.
  a.bytes(kStatus9.data(), 4, 100000 + 347, true);
  a.poll(100000 + kReplyTimeoutUs + 100, true);
  TEST_ASSERT_EQUAL_UINT32(1, out.errors.size());
  TEST_ASSERT_TRUE(out.errors[0].kind == ErrorKind::MissingReply);
  TEST_ASSERT_TRUE(out.errors[0].t_us == 100000 + kReplyTimeoutUs);
  TEST_ASSERT_EQUAL_UINT32(2, out.txns.size());
}

// The horizon on a line with unread input before any byte was read is 0: nothing closes.
void test_analyzer_horizon_before_input()
{
  ErrorLog log;
  Analyzer a(log);
  a.start();
  a.poll(1000000, false);
  TEST_ASSERT_TRUE(a.deadline_us() == 0);
  TEST_ASSERT_EQUAL_UINT32(0, a.counts().transactions);
}

// Line errors: reported with the held bytes as context and counted; an overflow ends the held bytes as Truncated.
void test_analyzer_line_errors()
{
  ErrorLog log;
  Analyzer a(log);
  Recorder out;
  (void)a.add_observer(out);
  a.start();
  a.bytes(kStatus11.data(), 4, 1000, true);
  const Bytes head = {0xAA, 0x00, 0x07};
  a.bytes(head.data(), 3, 1500, false);
  a.line_error(ErrorKind::Framing, 1600);
  a.line_error(ErrorKind::FifoOverflow, 1700);
  TEST_ASSERT_EQUAL_UINT32(3, out.errors.size());
  TEST_ASSERT_TRUE(out.errors[0].kind == ErrorKind::Framing);
  TEST_ASSERT_TRUE(out.errors[0].bytes == head);
  TEST_ASSERT_TRUE(out.errors[0].req == kStatus11);
  TEST_ASSERT_TRUE(out.errors[1].kind == ErrorKind::FifoOverflow);
  TEST_ASSERT_TRUE(out.errors[2].kind == ErrorKind::Truncated);
  TEST_ASSERT_EQUAL_UINT32(2, out.parts.size());
  TEST_ASSERT_TRUE(out.parts[1].kind == PartKind::Truncated);
  TEST_ASSERT_EQUAL_UINT8(flag::kFraming | flag::kFifoOverflow, out.parts[1].flags);
  TEST_ASSERT_EQUAL_UINT32(1, log.count(ErrorKind::Framing));
  TEST_ASSERT_EQUAL_UINT32(1, log.count(ErrorKind::Truncated));
  a.line_error(ErrorKind::Break, 1800);
  a.line_error(ErrorKind::BufferFull, 1900);
  a.line_error(ErrorKind::Retry, 2000); // no line flag: only reported
  TEST_ASSERT_EQUAL_UINT32(6, out.errors.size());
  a.finish(30000);
  TEST_ASSERT_EQUAL_UINT32(1, out.txns.size());
  TEST_ASSERT_TRUE(out.txns[0].damaged);
  TEST_ASSERT_EQUAL_UINT32(6, out.errors.size());
}

// Request and reply in one UART chunk: no idle line between them, so the latency is below the receive time-out and
// not measured (bounded flag, latency 0, counted as a fast reply, not in min/max); a reply after an idle line is timed
// from the byte times of both chunks.
void test_analyzer_latency_same_chunk()
{
  ErrorLog log;
  Analyzer a(log);
  Recorder out;
  (void)a.add_observer(out);
  a.start();
  const Bytes both = cat({kStatus11, kAck});
  a.bytes(both.data(), both.size(), 10000, true);
  a.poll(40000, true);
  TEST_ASSERT_EQUAL_UINT32(1, out.txns.size());
  TEST_ASSERT_TRUE(out.txns[0].bounded);
  TEST_ASSERT_EQUAL_UINT32(0, out.txns[0].latency_us);
  TEST_ASSERT_EQUAL_UINT32(1, a.counts().replies_fast);
  TEST_ASSERT_EQUAL_UINT32(0, a.counts().replies_timed);
  // The STATUS chunk's last byte ended at 50000 - 347 us; the NACK chunk is taken 4 characters later than 50400, so its
  // last byte ended 4 characters after 50400 - 347 and its first byte started at 50400 - 347: 400 us after the request.
  a.bytes(kStatus9.data(), 4, 50000, true);
  a.bytes(kNack.data(), 4, 50400 + 4 * kCharUs, true);
  a.poll(90000, true);
  TEST_ASSERT_EQUAL_UINT32(2, out.txns.size());
  TEST_ASSERT_FALSE(out.txns[1].bounded);
  TEST_ASSERT_UINT32_WITHIN(3, 400, out.txns[1].latency_us);
  TEST_ASSERT_EQUAL_UINT32(1, a.counts().replies_timed);
}

// The reset of the results: the error table and the counts restart; the module identity stays, its counts restart;
// the observers stay.
void test_analyzer_reset_analysis()
{
  ErrorLog log;
  Analyzer a(log);
  Recorder out;
  (void)a.add_observer(out);
  a.start();
  const Bytes both = cat({kStatus11, kAck});
  a.bytes(kSeek.data(), 4, 1000, true);
  a.bytes(kSeekReply.data(), kSeekReply.size(), 100000, true);
  a.bytes(kSetLocAddr9.data(), kSetLocAddr9.size(), 1100000, true);
  a.bytes(both.data(), both.size(), 1200000, true);
  a.bytes(kStatus9.data(), 4, 1300000, true);
  a.poll(1400000, true);
  TEST_ASSERT_TRUE(log.total() > 0);
  TEST_ASSERT_EQUAL_UINT32(1, a.modules().at(9).missed);
  a.reset_analysis();
  TEST_ASSERT_EQUAL_UINT32(0, log.total());
  TEST_ASSERT_EQUAL_UINT32(0, log.size());
  TEST_ASSERT_TRUE(a.counts().transactions == 0);
  TEST_ASSERT_EQUAL_UINT32(0, a.modules().at(9).missed);
  TEST_ASSERT_EQUAL_UINT32(0, a.modules().at(9).polls);
  TEST_ASSERT_EQUAL_STRING("IO_MODULE_DIN_8", type_name(a.modules().at(9)));
  out.txns.clear();
  a.bytes(both.data(), both.size(), 2000000, true);
  a.poll(2100000, true);
  TEST_ASSERT_EQUAL_UINT32(1, out.txns.size());
  TEST_ASSERT_EQUAL_UINT32(1, a.counts().transactions);
}

// Every value of the analysis is zero right after the reset: error counts, error groups and their overflow, every
// address' counts, the run totals; a start() after it forgets the module identities too.
void test_analyzer_reset_then_start()
{
  ErrorLog log;
  Analyzer a(log);
  a.start();
  for (uint8_t i = 0; i < 20u; ++i)
  {
    const Bytes req = {0xAA, 0x09, static_cast<uint8_t>(0x40 + i), static_cast<uint8_t>(0xAA ^ 0x09 ^ (0x40 + i))};
    a.bytes(req.data(), 4, 1000u + i * 50000u, true);
  }
  a.bytes(kSetLocAddr9.data(), kSetLocAddr9.size(), 1100000, true);
  a.poll(5000000, true);
  TEST_ASSERT_TRUE(log.total() > 0);
  TEST_ASSERT_TRUE(a.modules().at(9).polls > 0);
  a.reset_analysis();
  TEST_ASSERT_EQUAL_UINT32(0, log.total());
  TEST_ASSERT_EQUAL_UINT32(0, log.size());
  TEST_ASSERT_EQUAL_UINT32(0, log.overflow());
  for (std::size_t k = 0; k < kErrorKinds; ++k)
  {
    TEST_ASSERT_EQUAL_UINT32(0, log.count(static_cast<ErrorKind>(k)));
  }
  for (unsigned addr = 0; addr < 256u; ++addr)
  {
    const ModuleInfo &m = a.modules().at(static_cast<uint8_t>(addr));
    TEST_ASSERT_EQUAL_UINT32(0, m.polls + m.replies + m.missed + m.retries + m.errors);
  }
  TEST_ASSERT_EQUAL_UINT32(0, a.counts().transactions);
  TEST_ASSERT_TRUE(a.counts().frames == 0);
  TEST_ASSERT_TRUE(a.modules().at(9).sn_known);
  a.start();
  TEST_ASSERT_FALSE(a.modules().at(9).sn_known);
}

// A seed through the pipeline names the module of later transactions; an address outside 1..254 is refused.
void test_analyzer_seed_module()
{
  ErrorLog log;
  Analyzer a(log);
  Recorder out;
  (void)a.add_observer(out);
  a.start();
  TEST_ASSERT_FALSE(a.seed_module(0, 5, 0x1A));
  TEST_ASSERT_TRUE(a.seed_module(9, 5, 0x1A));
  TEST_ASSERT_EQUAL_UINT8(0x1A, a.module_of(9));
  const Bytes both = cat({kStatus9, kDimmerStatus});
  a.bytes(both.data(), both.size(), 10000, true);
  a.poll(50000, true);
  TEST_ASSERT_EQUAL_UINT32(1, out.txns.size());
  TEST_ASSERT_EQUAL_UINT8(0x1A, out.txns[0].module);
}

// Replay of 1 s of steady polling of a 24-module bus (kV30): every byte forms a frame and every STATUS gets its
// reply, except the last one, whose reply lies after the end of the vector (MissingReply at the end).
void test_replay_bus_polling()
{
  ErrorLog log;
  Analyzer a(log);
  Recorder out;
  (void)a.add_observer(out);
  a.start();
  replay(a, capture::kV30Bytes, capture::kV30Records);
  TEST_ASSERT_EQUAL_UINT32(1, out.errors.size());
  TEST_ASSERT_TRUE(out.errors[0].kind == ErrorKind::MissingReply);
  TEST_ASSERT_TRUE(out.errors[0].req == (Bytes{0xAA, 0x02, 0x04, 0xAC}));
  TEST_ASSERT_TRUE(a.counts().bytes == sizeof capture::kV30Bytes);
  TEST_ASSERT_TRUE(a.counts().frames == 367);
  TEST_ASSERT_EQUAL_UINT32(184, a.counts().transactions);
  TEST_ASSERT_EQUAL_UINT32(367, out.parts.size());
  TEST_ASSERT_EQUAL_UINT32(184, out.txns.size());
}

// Replay of a controller restart (kV31, serials made up): RESET, FORCEASK answered by all modules at once (one
// collision), SETLOCADDR and the configuration without any other bus error; module 24 (a hub without a sensor)
// reports its 1-Wire state record with state 0; every address 1..24 learns its serial.
void test_replay_bus_restart()
{
  ErrorLog log;
  Analyzer a(log);
  Recorder out;
  (void)a.add_observer(out);
  a.start();
  replay(a, capture::kV31Bytes, capture::kV31Records);
  TEST_ASSERT_EQUAL_UINT32(2, out.errors.size());
  TEST_ASSERT_TRUE(out.errors[0].kind == ErrorKind::Collision);
  TEST_ASSERT_TRUE(out.errors[0].req == kForceAsk);
  TEST_ASSERT_TRUE(out.errors[1].kind == ErrorKind::OneWireError);
  TEST_ASSERT_TRUE(out.errors[1].req == (Bytes{0xAA, 0x18, 0x04, 0xB6}));
  TEST_ASSERT_TRUE(a.counts().frames == 879);
  TEST_ASSERT_EQUAL_UINT32(440, a.counts().transactions);
  // The made-up serial of address k has the bytes k, 0x5A, 0x00 (and an XOR byte), in the order of the SETLOCADDRs.
  for (uint8_t addr = 1; addr <= 24; ++addr)
  {
    TEST_ASSERT_TRUE(a.modules().at(addr).sn_known);
    TEST_ASSERT_EQUAL_HEX32(0x005A00u | addr, a.modules().at(addr).sn & 0x00FFFFFFu);
  }
}

// Unity runner of the TF-Bus analysis tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_scan_reply_lengths);
  RUN_TEST(test_scan_master_lengths);
  RUN_TEST(test_proto_payload_table);
  RUN_TEST(test_proto_expects_reply);
  RUN_TEST(test_proto_reply_kind_and_records);
  RUN_TEST(test_proto_reply_shape);
  RUN_TEST(test_proto_module_errors);
  RUN_TEST(test_events_error_names);
  RUN_TEST(test_split_dimmer_reply_with_pause);
  RUN_TEST(test_split_master_status_cut_twice);
  RUN_TEST(test_split_back_to_back_in_one_chunk);
  RUN_TEST(test_split_garbage_and_collision);
  RUN_TEST(test_split_partial_timeout);
  RUN_TEST(test_split_bad_xor_resync_at_pause);
  RUN_TEST(test_split_timeout_resync);
  RUN_TEST(test_split_bad_xor_without_pause);
  RUN_TEST(test_split_flags_and_flush);
  RUN_TEST(test_split_long_garbage_and_pause);
  RUN_TEST(test_split_time_clamp_and_reset);
  RUN_TEST(test_txn_status_and_reply);
  RUN_TEST(test_txn_missing_reply_and_retries);
  RUN_TEST(test_txn_late_and_orphan_reply);
  RUN_TEST(test_txn_extra_reply);
  RUN_TEST(test_txn_broadcast_answers_and_collision);
  RUN_TEST(test_txn_damaged_reply);
  RUN_TEST(test_txn_bad_length_and_module_errors);
  RUN_TEST(test_txn_learns_module_type);
  RUN_TEST(test_txn_seen_table_bound);
  RUN_TEST(test_txn_module_broadcast);
  RUN_TEST(test_txn_flush_inside_window);
  RUN_TEST(test_errlog_groups_repeats);
  RUN_TEST(test_errlog_retry_one_group);
  RUN_TEST(test_errlog_bounds);
  RUN_TEST(test_modules_family_inference);
  RUN_TEST(test_modules_table_counts_and_types);
  RUN_TEST(test_modules_error_names_module);
  RUN_TEST(test_line_facts_115200_8n1);
  RUN_TEST(test_line_chunk_end);
  RUN_TEST(test_modules_last_reply_time);
  RUN_TEST(test_modules_seed_and_swap);
  RUN_TEST(test_analyzer_observers);
  RUN_TEST(test_analyzer_no_observer);
  RUN_TEST(test_analyzer_default_observer);
  RUN_TEST(test_analyzer_held_reply_not_missing);
  RUN_TEST(test_analyzer_horizon_unread_input);
  RUN_TEST(test_analyzer_horizon_before_input);
  RUN_TEST(test_analyzer_line_errors);
  RUN_TEST(test_analyzer_latency_same_chunk);
  RUN_TEST(test_analyzer_reset_analysis);
  RUN_TEST(test_analyzer_reset_then_start);
  RUN_TEST(test_analyzer_seed_module);
  RUN_TEST(test_replay_bus_polling);
  RUN_TEST(test_replay_bus_restart);
  return UNITY_END();
}
