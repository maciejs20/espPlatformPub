// Module table of the TF-Bus analysis: type learning, family inference and per-address counts (see tfbus_modules.h).

#include "tfbus_modules.h"

#include "tfbus_proto.h"
#include "tfbus_facts.h"

namespace diag_tfbus_analysis
{

namespace
{

namespace link = ::diag_tfbus_analysis::tf;

// SEEK reply data: SN LE32 then hwType; SETLOCADDR payload: SN LE32, address (tfbus2-protocol.md §3).
constexpr std::size_t kSeekHwOffset = 4;
constexpr uint8_t kSetLocAddrLen = 9;
// SmartPanel-only request codes (smartpanel tfbus-protocol.md §2.1).
constexpr uint8_t kCodeSetKeyboardMode = 0x17;
constexpr uint8_t kCodeTestKeyboard = 0x18;
constexpr uint8_t kCodePanel30 = 0x30;
constexpr uint8_t kCodePanel31 = 0x31;
// Status record types and sizes the inference reads (see the file comment of tfbus_modules.h).
constexpr uint8_t kRecDo = 0x01;
constexpr uint8_t kRecAnalog = 0x02;
constexpr uint8_t kRecRgbw = 0x04;
constexpr uint8_t kRecButton = 0x06;
constexpr uint8_t kRecDali = 0x0E;
constexpr uint8_t kRecRoller = 0x16;
constexpr uint8_t kDimmerDoBytes = 2;
constexpr uint8_t kAnalogInBytes = 14;

// Little-endian u32 at `p`.
uint32_t le32(const uint8_t *p)
{
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
         static_cast<uint32_t>(p[3]) << 24;
}

// Family one status record shows.
Family family_of_record(const RecordView &r)
{
  switch (r.type)
  {
  case kRecButton: return Family::TouchPanel;
  case kRecRoller: return Family::RollerShutter;
  case kRecRgbw: return Family::LedRgbw;
  case kRecDali: return Family::DaliMaster;
  case kRecDo: return r.byte_nr == kDimmerDoBytes ? Family::Dimmer : Family::Unknown;
  case kRecAnalog: return r.byte_nr == kAnalogInBytes ? Family::AnalogIn : Family::Unknown;
  default: return Family::Unknown;
  }
}

} // namespace

// Names in the order of Family.
const char *family_name(Family f)
{
  static constexpr const char *kNames[] = {"",        "SMART_PANEL", "TOUCH_PANEL",   "ROLLER_SHUTTER",
                                           "DIMMER",  "LED_RGBW",    "ANALOG_IN_DIN", "DALI_MASTER"};
  const auto i = static_cast<std::size_t>(f);
  return i < sizeof kNames / sizeof kNames[0] ? kNames[i] : "";
}

// The hwTypes seen in the SEEK replies of the 24-module bus capture.
const char *hw_name(uint8_t hw)
{
  static constexpr struct
  {
    uint8_t hw;
    const char *name;
  } kNames[] = {{0x03, "SMART_PANEL"},      {0x18, "LED_RGBW_DIN"},     {0x19, "ANALOG_IN_DIN"},
                {0x1A, "DIMMER_MOSFET_DIN"}, {0x1B, "TOUCH_PANEL_FM_8"}, {0x1C, "TOUCH_PANEL_FM_4"},
                {0x1D, "LED_RGBW_FM"},       {0x1E, "IO_MODULE_DIN_8"},  {0x1F, "IO_MODULE_FM"},
                {0x2A, "ROLLER_SH_DIN_3"},   {0x37, "DIGITAL_INPUT_MINI_FM"}};
  for (const auto &n : kNames)
  {
    if (n.hw == hw)
    {
      return n.name;
    }
  }
  return "";
}

// A SmartPanel block, else the first record that shows a family.
Family family_of_reply(uint8_t req_code, const uint8_t *rep, uint8_t len)
{
  const ReplyKind kind = reply_kind(req_code, rep, len);
  if (kind == ReplyKind::Block)
  {
    return Family::SmartPanel;
  }
  if (kind != ReplyKind::Records || (req_code != link::kCodeStatus && req_code != link::kCodeForceGetStatus))
  {
    return Family::Unknown;
  }
  Family f = Family::Unknown;
  (void)walk_records(rep + 3, len - kMinFrame, [&f](const RecordView &r) {
    const Family g = family_of_record(r);
    f = f == Family::Unknown ? g : f;
  });
  return f;
}

// Only the codes the SmartPanel alone frames.
Family family_of_request(const uint8_t *req, uint8_t len)
{
  if (len < kMinFrame || req[1] == link::kBroadcast || req[1] == link::kReplyAddress)
  {
    return Family::Unknown;
  }
  const uint8_t c = req[2];
  const bool panel = c == kCodeSetKeyboardMode || c == kCodeTestKeyboard || c == kCodePanel30 || c == kCodePanel31;
  return panel ? Family::SmartPanel : Family::Unknown;
}

// The learned hwType first, then the family.
const char *type_name(const ModuleInfo &m)
{
  return m.hw != 0 ? hw_name(m.hw) : family_name(m.family);
}

// Every address and SN forgotten.
void ModuleTable::reset()
{
  for (ModuleInfo &m : info_)
  {
    m = ModuleInfo{};
  }
  seen_count_ = 0;
  seen_next_ = 0;
}

// Counts only.
void ModuleTable::reset_counts()
{
  for (ModuleInfo &m : info_)
  {
    m.polls = 0;
    m.replies = 0;
    m.missed = 0;
    m.retries = 0;
    m.errors = 0;
  }
}

// Polls, the SETLOCADDR SN (and hwType of a known SN), SmartPanel-only codes.
void ModuleTable::note_request(const uint8_t *req, uint8_t len)
{
  const uint8_t addr = address_of(req, len);
  if (addr != 0)
  {
    ++info_[addr].polls;
    const Family f = family_of_request(req, len);
    info_[addr].family = info_[addr].family == Family::Unknown ? f : info_[addr].family;
  }
  if (len != kSetLocAddrLen || req[2] != link::kCodeSetLocAddr)
  {
    return;
  }
  assign(req[7], le32(req + 3));
}

// The SN, and the hwType the SEEK table holds for it; a changed SN first drops what was learned for the old one.
void ModuleTable::assign(uint8_t addr, uint32_t sn)
{
  ModuleInfo &m = info_[addr];
  if (m.sn_known && m.sn != sn)
  {
    m.hw = 0;
    m.family = Family::Unknown;
  }
  m.sn = sn;
  m.sn_known = true;
  for (uint8_t i = 0; i < seen_count_; ++i)
  {
    if (seen_[i].sn == sn)
    {
      m.hw = seen_[i].hw;
      return;
    }
  }
}

// A kept map entry: the SEEK table first (a known hwType), then the address as a SETLOCADDR would set it.
bool ModuleTable::seed(uint8_t addr, uint32_t sn, uint8_t hw)
{
  if (addr == 0 || addr == link::kBroadcast)
  {
    return false;
  }
  if (hw != 0)
  {
    remember(sn, hw);
  }
  assign(addr, sn);
  return true;
}

// SEEK replies teach SN -> hwType; an addressed request's reply counts, keeps its time and may show the family.
void ModuleTable::note_reply(const uint8_t *req, uint8_t req_len, const uint8_t *rep, uint8_t rep_len, uint64_t t_us)
{
  if (req_len < kMinFrame)
  {
    return;
  }
  if (req[2] == link::kCodeSeek)
  {
    learn_seek(rep, rep_len);
    return;
  }
  const uint8_t addr = address_of(req, req_len);
  if (addr == 0)
  {
    return;
  }
  ModuleInfo &m = info_[addr];
  ++m.replies;
  m.last_reply_us = t_us;
  m.family = m.family == Family::Unknown ? family_of_reply(req[2], rep, rep_len) : m.family;
}

// A SEEK reply with its data: SN and hwType.
void ModuleTable::learn_seek(const uint8_t *rep, uint8_t len)
{
  if (reply_kind(link::kCodeSeek, rep, len) != ReplyKind::Data || len < kMinFrame + kSeekHwOffset + 1u)
  {
    return;
  }
  remember(le32(rep + 3), rep[3 + kSeekHwOffset]);
}

// Updates a known SN, else adds it (the oldest slot is replaced when the table is full).
void ModuleTable::remember(uint32_t sn, uint8_t hw)
{
  for (uint8_t i = 0; i < seen_count_; ++i)
  {
    if (seen_[i].sn == sn)
    {
      seen_[i].hw = hw;
      return;
    }
  }
  if (seen_count_ < kSeenModules)
  {
    seen_[seen_count_++] = Seen{sn, hw};
    return;
  }
  seen_[seen_next_] = Seen{sn, hw};
  seen_next_ = static_cast<uint8_t>((seen_next_ + 1u) % kSeenModules);
}

// Missed replies and retries have their own counts; everything else is "other".
void ModuleTable::note_error(ErrorKind kind, const uint8_t *req, uint8_t len)
{
  const uint8_t addr = address_of(req, len);
  if (addr == 0)
  {
    return;
  }
  ModuleInfo &m = info_[addr];
  if (kind == ErrorKind::MissingReply)
  {
    ++m.missed;
  }
  else if (kind == ErrorKind::Retry)
  {
    ++m.retries;
  }
  else
  {
    ++m.errors;
  }
}

// Seen through a request, an SN or a type.
bool ModuleTable::active(uint8_t addr) const
{
  const ModuleInfo &m = info_[addr];
  return m.polls != 0 || m.sn_known || m.hw != 0 || m.family != Family::Unknown;
}

// 1..254 of an addressed master request; broadcasts, replies and short frames have none.
uint8_t ModuleTable::address_of(const uint8_t *req, uint8_t len)
{
  if (req == nullptr || len < kMinFrame || req[1] == link::kBroadcast || req[1] == link::kReplyAddress)
  {
    return 0;
  }
  return req[1];
}

} // namespace diag_tfbus_analysis
