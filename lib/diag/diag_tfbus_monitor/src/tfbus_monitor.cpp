// TF-Bus module monitor: statistics, rules, summary and the learned map (see tfbus_monitor.h).

#include "tfbus_monitor.h"

#include "tfbus_facts.h"
#include "tfbus_line.h"
#include "tfbus_proto.h"

namespace diag_tfbus_monitor
{

namespace
{

namespace tfa = ::diag_tfbus_analysis;

// Status record of an analog value and its sizes (F-81, F-113; analog-din.md:97-108).
constexpr uint8_t kRecAnalog = 0x02;
constexpr uint8_t kSupplyBytes = 2;
constexpr uint8_t kAnalogInBytes = 14;
// hwTypes seen to report their supply (design of the monitor, 3.3; names in tfbus_modules.h hw_name()):
// LED_RGBW_DIN, ANALOG_IN_DIN, TOUCH_PANEL_FM_8, TOUCH_PANEL_FM_4, LED_RGBW_FM, IO_MODULE_DIN_8, IO_MODULE_FM,
// ROLLER_SH_DIN_3.
constexpr uint8_t kSupplyTypes[] = {0x18, 0x19, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x2A};
// Bit of condition `c` in a codes mask.
constexpr uint8_t bit_of(Code c)
{
  return static_cast<uint8_t>(1u << static_cast<uint8_t>(c));
}

// Little-endian u16 at `p`.
uint16_t le16(const uint8_t *p)
{
  return static_cast<uint16_t>(p[0] | p[1] << 8);
}

// The larger of two times.
uint64_t later(uint64_t a, uint64_t b)
{
  return a > b ? a : b;
}

// Time from `from` to `to`, 0 when `to` is earlier.
uint64_t age(uint64_t from, uint64_t to)
{
  return to > from ? to - from : 0;
}

} // namespace

// The hwType decides when known, else the family.
bool supply_reported(uint8_t hw, uint8_t family)
{
  if (hw != 0)
  {
    for (const uint8_t t : kSupplyTypes)
    {
      if (t == hw)
      {
        return true;
      }
    }
    return false;
  }
  const auto f = static_cast<tfa::Family>(family);
  return f == tfa::Family::RollerShutter || f == tfa::Family::LedRgbw || f == tfa::Family::TouchPanel ||
         f == tfa::Family::AnalogIn;
}

// The last supply record of a status record list wins; an implausible one is reported as rejected.
bool supply_of_reply(uint8_t req_code, const uint8_t *rep, uint8_t len, uint16_t &cv, bool &rejected)
{
  rejected = false;
  if ((req_code != tfa::tf::kCodeStatus && req_code != tfa::tf::kCodeForceGetStatus) ||
      tfa::reply_kind(req_code, rep, len) != tfa::ReplyKind::Records)
  {
    return false;
  }
  bool found = false;
  (void)tfa::walk_records(rep + 3, len - tfa::kMinFrame, [&](const tfa::RecordView &r) {
    if (r.type != kRecAnalog || (r.byte_nr != kSupplyBytes && r.byte_nr != kAnalogInBytes))
    {
      return;
    }
    const uint16_t v = le16(r.data + r.byte_nr - kSupplyBytes);
    const bool plausible = v >= kSupplyMinCv && v <= kSupplyMaxCv;
    rejected = rejected || !plausible;
    if (plausible)
    {
      cv = v;
      found = true;
    }
  });
  return found;
}

// Limits kept; the day ring covers one day of buckets (at least one, at most kMaxDayBuckets).
Monitor::Monitor(const Limits &limits) : limits_(limits)
{
  const uint32_t per_day = limits_.bucket_ms > 0 ? kDayMs / limits_.bucket_ms : 1u;
  day_buckets_ = static_cast<uint16_t>(per_day == 0 ? 1u : (per_day > kMaxDayBuckets ? kMaxDayBuckets : per_day));
}

// Every count and condition goes; serial, type and family of each address stay.
void Monitor::start(uint64_t now_us)
{
  for (Slot &s : slots_)
  {
    Slot fresh;
    fresh.sn = s.sn;
    fresh.sn_known = s.sn_known;
    fresh.hw = s.hw;
    fresh.family = s.family;
    fresh.active = s.active;
    s = fresh;
  }
  for (std::size_t i = 0; i < kMaxBuckets; ++i)
  {
    bytes_[i] = 0;
    damaged_[i] = 0;
    latency_max_[i] = 0;
    complete_[i] = false;
    lost_[i] = false;
  }
  for (uint16_t &n : stalls_)
  {
    n = 0;
  }
  for (uint32_t &n : errors_)
  {
    n = 0;
  }
  cur_ = 0;
  day_cur_ = 0;
  bucket_start_us_ = now_us;
  last_tick_us_ = now_us;
  last_any_reply_us_ = 0;
  last_frame_us_ = 0;
  last_part_end_us_ = 0;
  lost_buckets_ = 0;
  supply_rejected_ = 0;
  started_ = true;
}

// Marked once per bucket.
void Monitor::line_loss(uint64_t t_us)
{
  roll(t_us);
  if (!lost_[cur_])
  {
    lost_[cur_] = true;
    ++lost_buckets_;
  }
}

// Each finished bucket is complete; the next one starts empty, also in every address and in the day ring.  A gap of
// many buckets clears at most the whole ring.
void Monitor::roll(uint64_t t_us)
{
  const uint64_t period = static_cast<uint64_t>(limits_.bucket_ms) * 1000u;
  if (!started_ || period == 0 || t_us < bucket_start_us_ + period)
  {
    return;
  }
  const uint64_t steps = (t_us - bucket_start_us_) / period;
  bucket_start_us_ += steps * period;
  const uint64_t n = steps < kMaxDayBuckets ? steps : kMaxDayBuckets;
  for (uint64_t k = 0; k < n; ++k)
  {
    complete_[cur_] = true;
    cur_ = static_cast<uint8_t>((cur_ + 1u) % limits_.buckets);
    bytes_[cur_] = 0;
    damaged_[cur_] = 0;
    latency_max_[cur_] = 0;
    complete_[cur_] = false;
    lost_[cur_] = false;
    for (Slot &s : slots_)
    {
      s.windows[cur_] = 0;
      s.missed[cur_] = 0;
      s.supply_min[cur_] = 0;
      s.latency_max[cur_] = 0;
      s.timed[cur_] = 0;
      s.fast[cur_] = 0;
    }
    day_cur_ = static_cast<uint16_t>((day_cur_ + 1u) % day_buckets_);
    stalls_[day_cur_] = 0;
  }
}

// Complete buckets other than the current one, without lost bytes.
uint8_t Monitor::measured() const
{
  uint8_t n = 0;
  for (std::size_t i = 0; i < limits_.buckets; ++i)
  {
    n = static_cast<uint8_t>(n + (i != cur_ && complete_[i] && !lost_[i] ? 1u : 0u));
  }
  return n;
}

// The current bucket counts unless it lost bytes; the others once complete and measured.
bool Monitor::counts_in_window(std::size_t i) const
{
  return !lost_[i] && (i == cur_ || complete_[i]);
}

// Sets or clears one bit.
void Monitor::set_code(Slot &s, Code c, bool on)
{
  s.codes = static_cast<uint8_t>(on ? s.codes | bit_of(c) : s.codes & ~bit_of(c));
}

// Sums over the buckets of the window.
void Monitor::window_sums(const Slot &s, uint64_t &windows, uint64_t &missed) const
{
  windows = 0;
  missed = 0;
  for (std::size_t i = 0; i < limits_.buckets; ++i)
  {
    if (counts_in_window(i))
    {
      windows += s.windows[i];
      missed += s.missed[i];
    }
  }
}

// Silent by the age of the last reply; no-reply by the window rate with its clear limit; supply by the hold and the
// hysteresis.
void Monitor::judge(Slot &s, uint64_t now_us, uint8_t measured_buckets)
{
  if (s.last_reply_us != 0)
  {
    set_code(s, Code::ModuleSilent, age(s.last_reply_us, now_us) >= static_cast<uint64_t>(limits_.silent_ms) * 1000u);
  }
  uint64_t windows = 0;
  uint64_t missed = 0;
  window_sums(s, windows, missed);
  if (measured_buckets >= limits_.min_buckets && windows != 0)
  {
    if (missed * 1000u >= windows * limits_.miss_warn_permille)
    {
      set_code(s, Code::ModuleNoReply, true);
    }
    else if (missed * 1000u < windows * limits_.miss_clear_permille)
    {
      set_code(s, Code::ModuleNoReply, false);
    }
  }
  if (s.supply_cv == 0)
  {
    return;
  }
  if (s.supply_cv >= limits_.supply_low_cv + limits_.supply_hysteresis_cv)
  {
    set_code(s, Code::SupplyLow, false);
  }
  else if (s.low_since_us != 0 && supply_reported(s.hw, s.family) &&
           age(s.low_since_us, now_us) >= static_cast<uint64_t>(limits_.supply_hold_ms) * 1000u)
  {
    set_code(s, Code::SupplyLow, true);
  }
}

// Latest value, the bucket minimum and the start of a low run (a value at or above the limit ends the run).
void Monitor::supply(Slot &s, uint16_t cv, uint64_t t_us)
{
  s.supply_cv = cv;
  s.supply_at_us = t_us;
  uint16_t &low = s.supply_min[cur_];
  low = low == 0 || cv < low ? cv : low;
  if (cv >= limits_.supply_low_cv)
  {
    s.low_since_us = 0;
  }
  else if (s.low_since_us == 0)
  {
    s.low_since_us = t_us != 0 ? t_us : 1u;
  }
}

// Identities from the table, then the rules unless the bus is not alive.
void Monitor::tick(uint64_t now_us, const diag_tfbus_analysis::ModuleTable &table)
{
  roll(now_us);
  last_tick_us_ = now_us;
  const bool alive = bus_alive(now_us);
  const uint8_t m = measured();
  for (unsigned a = 1; a < kAddresses - 1u; ++a)
  {
    const auto addr = static_cast<uint8_t>(a);
    const tfa::ModuleInfo &info = table.at(addr);
    Slot &s = slots_[a];
    s.sn = info.sn;
    s.sn_known = info.sn_known;
    s.hw = info.hw;
    s.family = static_cast<uint8_t>(info.family);
    s.last_reply_us = info.last_reply_us;
    s.active = s.active || table.active(addr);
    if (alive && s.active)
    {
      judge(s, now_us, m);
    }
  }
}

// The kept map is updated in place (no second copy on the owner's stack); a difference marks the change.
bool Monitor::take_map_change(const diag_tfbus_analysis::ModuleTable &table, ModuleMap &out)
{
  bool changed = false;
  uint8_t n = 0;
  for (unsigned a = 1; a < kAddresses - 1u; ++a)
  {
    const tfa::ModuleInfo &info = table.at(static_cast<uint8_t>(a));
    if (!info.sn_known)
    {
      continue;
    }
    ModuleMap::Entry &e = map_.entries[n];
    if (n >= map_.count || e.addr != a || e.sn != info.sn || e.hw != info.hw)
    {
      changed = true;
      e.addr = static_cast<uint8_t>(a);
      e.sn = info.sn;
      e.hw = info.hw;
    }
    ++n;
  }
  changed = changed || n != map_.count;
  map_.count = n;
  if (changed)
  {
    out = map_;
  }
  return changed;
}

// One row per active address, ascending.
std::size_t Monitor::rows(ModuleRow *out, std::size_t cap) const
{
  std::size_t n = 0;
  for (unsigned a = 0; a < kAddresses && n < cap; ++a)
  {
    if (slots_[a].active)
    {
      fill_row(static_cast<uint8_t>(a), out[n++]);
    }
  }
  return n;
}

// Window sums, the supply minimum over the window and the identity of one address.
void Monitor::fill_row(uint8_t addr, ModuleRow &row) const
{
  const Slot &s = slots_[addr];
  row = ModuleRow{};
  row.addr = addr;
  row.hw = s.hw;
  row.family = s.family;
  row.sn = s.sn;
  row.sn_known = s.sn_known;
  row.last_reply_us = s.last_reply_us;
  uint64_t windows = 0;
  uint64_t missed = 0;
  window_sums(s, windows, missed);
  row.windows_hour = static_cast<uint32_t>(windows > UINT32_MAX ? UINT32_MAX : windows);
  row.missed_hour = static_cast<uint32_t>(missed > UINT32_MAX ? UINT32_MAX : missed);
  row.retries = s.retries;
  row.buckets_measured = measured();
  row.supply_cv = s.supply_cv;
  row.supply_at_us = s.supply_at_us;
  for (std::size_t i = 0; i < limits_.buckets; ++i)
  {
    const uint16_t v = s.supply_min[i];
    if (v != 0 && (i == cur_ || complete_[i]) && (row.supply_min_hour_cv == 0 || v < row.supply_min_hour_cv))
    {
      row.supply_min_hour_cv = v;
    }
  }
  row.codes = s.codes;
  for (std::size_t i = 0; i < limits_.buckets; ++i)
  {
    if (i == cur_ || complete_[i])
    {
      const uint32_t lat = s.latency_max[i];
      row.latency_max_hour_us = lat > row.latency_max_hour_us ? lat : row.latency_max_hour_us;
      row.timed_hour += s.timed[i];
      row.fast_hour += s.fast[i];
    }
  }
}

// Load of the last complete bucket (the current one before the first is complete), sums of the window and the day.
BusSummary Monitor::summary() const
{
  BusSummary b;
  b.last_frame_us = last_frame_us_;
  const std::size_t prev = (cur_ + limits_.buckets - 1u) % limits_.buckets;
  const bool have_prev = prev != cur_ && complete_[prev];
  const uint64_t bytes = have_prev ? bytes_[prev] : bytes_[cur_];
  const uint64_t span_us =
      have_prev ? static_cast<uint64_t>(limits_.bucket_ms) * 1000u : age(bucket_start_us_, last_tick_us_);
  if (span_us != 0)
  {
    const uint64_t busy_us = bytes * tfa::kCharNs / 1000u;
    const uint64_t permille = busy_us * 1000u / span_us;
    b.load_permille = static_cast<uint16_t>(permille > 1000u ? 1000u : permille);
  }
  for (std::size_t i = 0; i < limits_.buckets; ++i)
  {
    if (i == cur_ || complete_[i])
    {
      b.damaged_hour += damaged_[i];
      b.latency_max_hour_us = latency_max_[i] > b.latency_max_hour_us ? latency_max_[i] : b.latency_max_hour_us;
    }
  }
  for (std::size_t i = 0; i < day_buckets_; ++i)
  {
    b.stalls_day += stalls_[i];
  }
  b.lost_buckets = lost_buckets_;
  b.supply_rejected = supply_rejected_;
  for (std::size_t k = 0; k < tfa::kErrorKinds; ++k)
  {
    b.errors[k] = errors_[k];
  }
  return b;
}

// By address, then by code.
std::size_t Monitor::findings(Finding *out, std::size_t cap) const
{
  std::size_t n = 0;
  for (unsigned a = 0; a < kAddresses; ++a)
  {
    const Slot &s = slots_[a];
    for (std::size_t c = 0; c < kCodes && s.codes != 0; ++c)
    {
      const auto code = static_cast<Code>(c);
      if ((s.codes & bit_of(code)) == 0 || n >= cap)
      {
        continue;
      }
      Finding &f = out[n++];
      f.code = code;
      f.addr = static_cast<uint8_t>(a);
      f.sn = s.sn;
      f.sn_known = s.sn_known;
      f.hw = s.hw;
      f.value = finding_value(static_cast<uint8_t>(a), code);
    }
  }
  return n;
}

// Silent: ms since the last reply at the last tick; no-reply: the window rate in ppm; supply: the latest value.
uint32_t Monitor::finding_value(uint8_t addr, Code c) const
{
  const Slot &s = slots_[addr];
  switch (c)
  {
  case Code::ModuleSilent:
  {
    const uint64_t ms = age(s.last_reply_us, last_tick_us_) / 1000u;
    return static_cast<uint32_t>(ms > UINT32_MAX ? UINT32_MAX : ms);
  }
  case Code::ModuleNoReply:
  {
    uint64_t windows = 0;
    uint64_t missed = 0;
    window_sums(s, windows, missed);
    return windows == 0 ? 0u : static_cast<uint32_t>(missed * 1000000u / windows);
  }
  case Code::SupplyLow: return s.supply_cv;
  }
  return 0;
}

// Some address answered recently.
bool Monitor::bus_alive(uint64_t now_us) const
{
  return last_any_reply_us_ != 0 &&
         age(last_any_reply_us_, now_us) <= static_cast<uint64_t>(limits_.bus_alive_ms) * 1000u;
}

// Bytes and damage of the bucket, the last valid frame, and a pause above the stall limit since the previous part.
void Monitor::part(const diag_tfbus_analysis::Part &p)
{
  roll(p.end_us);
  bytes_[cur_] += p.len;
  if (p.kind != tfa::PartKind::Frame)
  {
    ++damaged_[cur_];
  }
  else
  {
    last_frame_us_ = later(last_frame_us_, p.end_us);
  }
  if (last_part_end_us_ != 0 &&
      p.start_us > last_part_end_us_ + static_cast<uint64_t>(limits_.stall_ms) * 1000u &&
      stalls_[day_cur_] != UINT16_MAX)
  {
    ++stalls_[day_cur_];
  }
  last_part_end_us_ = later(last_part_end_us_, p.end_us);
}

// An addressed request that expects a reply is a window, missed without a valid reply; a reply keeps the bus alive
// and may carry the supply.
void Monitor::transaction(const diag_tfbus_analysis::Transaction &t)
{
  roll(t.req_end_us);
  const uint8_t addr = tfa::ModuleTable::request_address(t.req, t.req_len);
  if (addr == 0)
  {
    return;
  }
  Slot &s = slots_[addr];
  s.active = true;
  if (tfa::expects_reply(t.req, t.req_len))
  {
    ++s.windows[cur_];
    s.missed[cur_] += t.replies == 0 ? 1u : 0u;
  }
  if (t.replies == 0)
  {
    return;
  }
  last_any_reply_us_ = later(last_any_reply_us_, t.req_end_us);
  reply_time(s, t);
  uint16_t cv = 0;
  bool rejected = false;
  if (supply_of_reply(t.req[2], t.rep, t.rep_len, cv, rejected))
  {
    supply(s, cv, t.req_end_us);
  }
  supply_rejected_ += rejected ? 1u : 0u;
}

// A timed reply (an idle line before it) counts in the slot and sets the longest reply of the slot and of the bus in
// the current bucket; a fast one (same UART chunk, latency_bounded) is only counted.  The counts stop at UINT16_MAX.
void Monitor::reply_time(Slot &s, const diag_tfbus_analysis::Transaction &t)
{
  if (t.latency_bounded)
  {
    s.fast[cur_] = static_cast<uint16_t>(s.fast[cur_] < UINT16_MAX ? s.fast[cur_] + 1u : UINT16_MAX);
    return;
  }
  if (t.latency_us == UINT32_MAX)
  {
    return;
  }
  s.timed[cur_] = static_cast<uint16_t>(s.timed[cur_] < UINT16_MAX ? s.timed[cur_] + 1u : UINT16_MAX);
  s.latency_max[cur_] = t.latency_us > s.latency_max[cur_] ? t.latency_us : s.latency_max[cur_];
  latency_max_[cur_] = t.latency_us > latency_max_[cur_] ? t.latency_us : latency_max_[cur_];
}

// Counted by kind; a retry for its address; lost bytes mark the bucket.
void Monitor::error(const diag_tfbus_analysis::ErrorEvent &e)
{
  const auto k = static_cast<std::size_t>(e.kind);
  if (k < tfa::kErrorKinds)
  {
    ++errors_[k];
  }
  if (e.kind == tfa::ErrorKind::Retry && e.addr != 0)
  {
    ++slots_[e.addr].retries;
  }
  if (e.kind == tfa::ErrorKind::FifoOverflow || e.kind == tfa::ErrorKind::BufferFull)
  {
    line_loss(e.t_us);
  }
}

namespace
{

// Reads one map element into `e`; false for a missing field or a wrong type or value.
bool read_entry(JsonVariantConst v, ModuleMap::Entry &e)
{
  if (!v.is<JsonObjectConst>())
  {
    return false;
  }
  const JsonVariantConst addr = v["address"];
  const JsonVariantConst sn = v["serial"];
  const JsonVariantConst hw = v["hwType"];
  if (!addr.is<uint8_t>() || !sn.is<uint32_t>() || !hw.is<uint8_t>())
  {
    return false;
  }
  const uint8_t a = addr.as<uint8_t>();
  if (a == 0 || a == tfa::tf::kBroadcast)
  {
    return false;
  }
  e.addr = a;
  e.sn = sn.as<uint32_t>();
  e.hw = hw.as<uint8_t>();
  return true;
}

} // namespace

// Checked in a first pass (fields, values, no address twice: a bit per address), so `out` changes only on success and
// no second map lives on the caller's stack; then inserted sorted by address.
bool map_from_json(JsonObjectConst in, ModuleMap &out)
{
  const JsonVariantConst list = in["modules"];
  if (!list.is<JsonArrayConst>() || list.size() > kMapEntries)
  {
    return false;
  }
  uint32_t seen[kAddresses / 32u] = {};
  for (const JsonVariantConst v : list.as<JsonArrayConst>())
  {
    ModuleMap::Entry e;
    if (!read_entry(v, e) || (seen[e.addr / 32u] & (1u << (e.addr % 32u))) != 0)
    {
      return false;
    }
    seen[e.addr / 32u] |= 1u << (e.addr % 32u);
  }
  out.count = 0;
  for (const JsonVariantConst v : list.as<JsonArrayConst>())
  {
    ModuleMap::Entry e;
    (void)read_entry(v, e);
    std::size_t i = out.count;
    while (i > 0 && out.entries[i - 1u].addr > e.addr)
    {
      out.entries[i] = out.entries[i - 1u];
      --i;
    }
    out.entries[i] = e;
    ++out.count;
  }
  return true;
}

// The entries in their order.
void map_to_json(const ModuleMap &m, JsonObject out)
{
  JsonArray list = out["modules"].to<JsonArray>();
  for (std::size_t i = 0; i < m.count; ++i)
  {
    JsonObject o = list.add<JsonObject>();
    o["address"] = m.entries[i].addr;
    o["serial"] = m.entries[i].sn;
    o["hwType"] = m.entries[i].hw;
  }
}

} // namespace diag_tfbus_monitor
