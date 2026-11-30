// Native tests of the TF-Bus module monitor (lib/diag/diag_tfbus_monitor): the rules module silent, missed replies
// over the bucket window and supply low at their limits, the frozen state while the bus is not alive, the bus
// summary, the supply records, the learned map and its JSON form; with the capture vectors of a 24-module bus and the
// per-address totals of a 27.8 h run (test/native/fixtures).
// Run: pio test -e native -f native/diag/test_tfbus_monitor
#include <unity.h>

#include <ArduinoJson.h>

#include <memory>
#include <vector>

#include "tfbus_analyzer.h"
#include "tfbus_capture_vectors.h"
#include "tfbus_module_totals.h"
#include "tfbus_monitor.h"

using namespace diag_tfbus_monitor;
namespace tfa = ::diag_tfbus_analysis;

// Nothing to set up: every test builds its own objects.
void setUp() {}
// Nothing to tear down.
void tearDown() {}

namespace
{

using Bytes = std::vector<uint8_t>;

// The decided limits (op. 2026-11-03 of the first product that uses them): silent 10 s, bus alive 2 s, 12 buckets of
// 5 min with 11 measured, 10 / 8 per mille, supply 22.00 V with 0.20 V hysteresis and 60 s hold, stall 300 ms.
constexpr Limits kLimits{10000, 2000, 300000, 60000, 300, 10, 8, 2200, 20, 12, 11};
static_assert(limits_valid(kLimits));
// One second and one bucket in microseconds.
constexpr uint64_t kS = 1000000u;
constexpr uint64_t kBucket = 300u * kS;

// The ACK of a module.
const Bytes kAck = {0xAA, 0x00, 0x01, 0xAB};
// An IO8 status reply of the 24-module capture: DI, DO and the supply 0x096A = 24.10 V.
const Bytes kIo8Status = {0xAA, 0x00, 0x0F, 0x03, 0x00, 0x01, 0x01, 0x08, 0x01,
                          0x01, 0x01, 0x00, 0x02, 0x02, 0x10, 0x6A, 0x09, 0xDC};

// `b` with its last byte set to the XOR of the others.
Bytes with_xor(Bytes b)
{
  uint8_t x = 0;
  for (std::size_t i = 0; i + 1 < b.size(); ++i)
  {
    x ^= b[i];
  }
  b.back() = x;
  return b;
}

// A status reply with one supply record of `cv` (1/100 V).
Bytes supply_reply(uint16_t cv)
{
  return with_xor({0xAA, 0x00, 0x07, 0x01, 0x02, 0x02, 0x10, static_cast<uint8_t>(cv & 0xFF),
                   static_cast<uint8_t>(cv >> 8), 0x00});
}

// The analysis' module table and a monitor fed by hand: a poll is a STATUS request with or without a reply.
struct Bus
{
  // Empty table, monitor started at 0.
  explicit Bus(const Limits &l) : mon(l)
  {
    table.reset();
    mon.start(0);
  }

  // A STATUS poll of `addr` ending at `t_us`, answered by `reply` (empty = no reply) `latency_us` later; `bounded`:
  // the reply came in the same UART chunk (not timed).
  void poll(uint8_t addr, uint64_t t_us, const Bytes &reply, uint32_t latency_us = 500, bool bounded = false)
  {
    const Bytes req = with_xor({0xAA, addr, 0x04, 0x00});
    table.note_request(req.data(), 4);
    tfa::Transaction tx;
    tx.req = req.data();
    tx.req_len = 4;
    tx.req_end_us = t_us;
    if (!reply.empty())
    {
      table.note_reply(req.data(), 4, reply.data(), static_cast<uint8_t>(reply.size()), t_us + latency_us);
      tx.rep = reply.data();
      tx.rep_len = static_cast<uint8_t>(reply.size());
      tx.replies = 1;
      tx.latency_us = bounded ? 0u : latency_us;
      tx.latency_bounded = bounded;
    }
    mon.transaction(tx);
  }

  // Polls `addr` once per second from `from_us` up to (without) `to_us`, every one answered by `reply`.
  void answer_each_second(uint8_t addr, uint64_t from_us, uint64_t to_us, const Bytes &reply)
  {
    for (uint64_t t = from_us; t < to_us; t += kS)
    {
      poll(addr, t, reply);
    }
  }

  // Findings now.
  std::vector<Finding> found() const
  {
    std::vector<Finding> out(64);
    out.resize(mon.findings(out.data(), out.size()));
    return out;
  }

  // True when address `addr` has condition `c`.
  bool has(uint8_t addr, Code c) const
  {
    for (const Finding &f : found())
    {
      if (f.addr == addr && f.code == c)
      {
        return true;
      }
    }
    return false;
  }

  tfa::ModuleTable table;
  Monitor mon;
};

// Polls `n` windows of each address of `addrs` in bucket `b` (evenly spread), of which the first `missed[i]` of
// address i get no reply; then ticks at the start of the next bucket.
void fill_bucket(Bus &bus, uint64_t b, const std::vector<uint8_t> &addrs, uint32_t n,
                 const std::vector<uint32_t> &missed)
{
  const uint64_t step = kBucket / n;
  for (uint32_t k = 0; k < n; ++k)
  {
    for (std::size_t i = 0; i < addrs.size(); ++i)
    {
      bus.poll(addrs[i], b * kBucket + k * step + 1u, k < missed[i] ? Bytes{} : kAck);
    }
  }
  bus.mon.tick((b + 1u) * kBucket, bus.table);
}

template <std::size_t B, std::size_t R>
// Feeds a capture vector to `a` as UART chunks at their record times (+1 ms) and ticks `mon` every 100 ms of it.
void replay(tfa::Analyzer &a, Monitor &mon, const uint8_t (&bytes)[B], const capture::CaptureRecord (&recs)[R])
{
  const uint64_t t0 = static_cast<uint64_t>(recs[0].t_ms) * 1000u;
  uint64_t next_tick = 100000;
  for (const capture::CaptureRecord &r : recs)
  {
    const uint64_t t = static_cast<uint64_t>(r.t_ms) * 1000u - t0 + 1000u;
    while (next_tick <= t)
    {
      a.poll(next_tick, true);
      mon.tick(next_tick, a.modules());
      next_tick += 100000;
    }
    a.poll(t, true);
    a.bytes(bytes + r.offset, r.len, t, true);
  }
}

} // namespace

// ---------------------------------------------------------------- limits

// The decided limits are valid; each broken relation is refused.
void test_limits_valid()
{
  TEST_ASSERT_TRUE(limits_valid(kLimits));
  Limits l = kLimits;
  l.silent_ms = 0;
  TEST_ASSERT_FALSE(limits_valid(l));
  l = kLimits;
  l.buckets = kMaxBuckets + 1u;
  TEST_ASSERT_FALSE(limits_valid(l));
  l = kLimits;
  l.min_buckets = 13;
  TEST_ASSERT_FALSE(limits_valid(l));
  l = kLimits;
  l.min_buckets = 0;
  TEST_ASSERT_FALSE(limits_valid(l));
  l = kLimits;
  l.miss_clear_permille = 11;
  TEST_ASSERT_FALSE(limits_valid(l));
  l = kLimits;
  l.miss_warn_permille = 1001;
  l.miss_clear_permille = 8;
  TEST_ASSERT_FALSE(limits_valid(l));
  l = kLimits;
  l.supply_low_cv = 499;
  TEST_ASSERT_FALSE(limits_valid(l));
  l = kLimits;
  l.supply_low_cv = 3990;
  TEST_ASSERT_FALSE(limits_valid(l));
  l.supply_hysteresis_cv = 10;
  TEST_ASSERT_TRUE(limits_valid(l));
}

// ---------------------------------------------------------------- module silent

// An address that answered at 1 s is silent at 10.000 s after its reply, not at 9.999 s, while another address keeps
// the bus alive; its next reply clears it; the finding carries the silent time.
void test_silent_at_limit()
{
  auto bus = std::make_unique<Bus>(kLimits);
  bus->poll(3, 1 * kS, kAck); // reply starts at 1.0005 s
  const uint64_t reply = 1 * kS + 500u;
  bus->answer_each_second(4, 1 * kS, 12 * kS, kAck);
  bus->mon.tick(reply + 9999000u, bus->table);
  TEST_ASSERT_FALSE(bus->has(3, Code::ModuleSilent));
  bus->mon.tick(reply + 10000000u, bus->table);
  TEST_ASSERT_TRUE(bus->has(3, Code::ModuleSilent));
  bus->mon.tick(reply + 10001000u, bus->table);
  TEST_ASSERT_TRUE(bus->has(3, Code::ModuleSilent));
  const std::vector<Finding> f = bus->found();
  TEST_ASSERT_EQUAL_UINT32(1, f.size());
  TEST_ASSERT_EQUAL_UINT8(3, f[0].addr);
  TEST_ASSERT_EQUAL_UINT32(10001, f[0].value);
  TEST_ASSERT_FALSE(bus->has(4, Code::ModuleSilent));
  bus->poll(3, 11 * kS + 100000u, kAck);
  bus->mon.tick(11 * kS + 200000u, bus->table);
  TEST_ASSERT_EQUAL_UINT32(0, bus->found().size());
}

// Polled and silent, or no longer polled at all (detached): both go silent after the limit while others answer.
void test_silent_polled_and_detached()
{
  auto bus = std::make_unique<Bus>(kLimits);
  bus->poll(5, 1 * kS, kAck);
  bus->poll(6, 1 * kS, kAck);
  for (uint64_t t = 2 * kS; t < 14 * kS; t += kS)
  {
    bus->poll(5, t, Bytes{}); // polled, never answers
    bus->poll(7, t, kAck);    // keeps the bus alive; address 6 is not polled any more
  }
  bus->mon.tick(13 * kS, bus->table);
  TEST_ASSERT_TRUE(bus->has(5, Code::ModuleSilent));
  TEST_ASSERT_TRUE(bus->has(6, Code::ModuleSilent));
  TEST_ASSERT_FALSE(bus->has(7, Code::ModuleSilent));
}

// While no address answers (the bus is not alive) no condition changes: a module silent before stays silent, none is
// raised; an address that never answered is never silent.
void test_frozen_while_bus_not_alive()
{
  auto bus = std::make_unique<Bus>(kLimits);
  bus->poll(3, 1 * kS, kAck);
  bus->poll(4, 1 * kS, kAck);
  bus->poll(9, 1 * kS, Bytes{});
  bus->answer_each_second(4, 2 * kS, 13 * kS, kAck);
  bus->mon.tick(12 * kS, bus->table);
  TEST_ASSERT_TRUE(bus->has(3, Code::ModuleSilent));
  TEST_ASSERT_FALSE(bus->has(9, Code::ModuleSilent));
  // 2.000 s after the last answered request the bus is still alive, 2.000001 s after it is not: then address 4 is
  // not judged silent.
  TEST_ASSERT_TRUE(bus->mon.bus_alive(12 * kS + 2000000u));
  TEST_ASSERT_FALSE(bus->mon.bus_alive(12 * kS + 2000001u));
  bus->mon.tick(40 * kS, bus->table);
  TEST_ASSERT_FALSE(bus->has(4, Code::ModuleSilent));
  TEST_ASSERT_TRUE(bus->has(3, Code::ModuleSilent));
  // A fresh monitor has no reply at all: never alive.
  Monitor fresh(kLimits);
  TEST_ASSERT_FALSE(fresh.bus_alive(0));
}

// Replay of a controller restart (RESET, ≈ 4 s without traffic, SETLOCADDR, configuration): no finding at any time,
// every serial learned, the map (taken once a second) changes once.
void test_restart_replay_no_finding()
{
  tfa::ErrorLog log;
  tfa::Analyzer a(log);
  auto mon = std::make_unique<Monitor>(kLimits);
  TEST_ASSERT_TRUE(a.add_observer(*mon));
  a.start();
  mon->start(0);
  auto map = std::make_unique<ModuleMap>();
  int changes = 0;
  const uint64_t t0 = static_cast<uint64_t>(capture::kV31Records[0].t_ms) * 1000u;
  uint64_t next_tick = 100000;
  std::size_t worst = 0;
  for (const capture::CaptureRecord &r : capture::kV31Records)
  {
    const uint64_t t = static_cast<uint64_t>(r.t_ms) * 1000u - t0 + 1000u;
    while (next_tick <= t)
    {
      a.poll(next_tick, true);
      mon->tick(next_tick, a.modules());
      // The map is taken once a second, as a product saving it at most that often would.
      changes += next_tick % kS == 0 && mon->take_map_change(a.modules(), *map) ? 1 : 0;
      Finding f[8];
      const std::size_t n = mon->findings(f, 8);
      worst = n > worst ? n : worst;
      next_tick += 100000;
    }
    a.poll(t, true);
    a.bytes(capture::kV31Bytes + r.offset, r.len, t, true);
  }
  mon->tick(next_tick, a.modules());
  changes += mon->take_map_change(a.modules(), *map) ? 1 : 0;
  TEST_ASSERT_EQUAL_UINT32(0, worst);
  TEST_ASSERT_EQUAL_INT(1, changes);
  TEST_ASSERT_EQUAL_UINT8(24, map->count);
  TEST_ASSERT_EQUAL_UINT8(1, map->entries[0].addr);
  TEST_ASSERT_EQUAL_HEX32(0x005A01u, map->entries[0].sn & 0x00FFFFFFu);
  TEST_ASSERT_EQUAL_UINT8(24, map->entries[23].addr);
  TEST_ASSERT_FALSE(mon->take_map_change(a.modules(), *map));
}

// ---------------------------------------------------------------- missed replies

// Over a full window of 11 complete buckets: 9 per mille is no warning, 10 and 11 are; before 11 buckets are
// measured nothing is judged.
void test_no_reply_rate_limits()
{
  auto bus = std::make_unique<Bus>(kLimits);
  const std::vector<uint8_t> addrs = {5, 6, 7};
  for (uint64_t b = 0; b < 10; ++b)
  {
    fill_bucket(*bus, b, addrs, 1000, {9, 10, 11});
  }
  TEST_ASSERT_EQUAL_UINT32(0, bus->found().size());
  ModuleRow rows[8];
  TEST_ASSERT_EQUAL_UINT32(3, bus->mon.rows(rows, 8));
  TEST_ASSERT_EQUAL_UINT8(10, rows[0].buckets_measured);
  fill_bucket(*bus, 10, addrs, 1000, {9, 10, 11});
  TEST_ASSERT_FALSE(bus->has(5, Code::ModuleNoReply));
  TEST_ASSERT_TRUE(bus->has(6, Code::ModuleNoReply));
  TEST_ASSERT_TRUE(bus->has(7, Code::ModuleNoReply));
  TEST_ASSERT_EQUAL_UINT32(3, bus->mon.rows(rows, 8));
  TEST_ASSERT_EQUAL_UINT8(5, rows[0].addr);
  TEST_ASSERT_EQUAL_UINT32(11000, rows[0].windows_hour);
  TEST_ASSERT_EQUAL_UINT32(99, rows[0].missed_hour);
  TEST_ASSERT_EQUAL_UINT8(11, rows[0].buckets_measured);
  TEST_ASSERT_EQUAL_UINT8(1u << static_cast<uint8_t>(Code::ModuleNoReply), rows[2].codes);
  const std::vector<Finding> f = bus->found();
  TEST_ASSERT_EQUAL_UINT32(2, f.size());
  TEST_ASSERT_EQUAL_UINT32(10000, f[0].value); // 10 per mille in ppm
  TEST_ASSERT_EQUAL_UINT32(11000, f[1].value);
}

// A warning stays while the window rate is at the clear limit (8 per mille) and clears below it, as the old buckets
// roll out of the window.
void test_no_reply_clear_with_rollover()
{
  auto bus = std::make_unique<Bus>(kLimits);
  for (uint64_t b = 0; b < 11; ++b)
  {
    fill_bucket(*bus, b, {6}, 1000, {10});
  }
  TEST_ASSERT_TRUE(bus->has(6, Code::ModuleNoReply));
  for (uint64_t b = 11; b < 23; ++b)
  {
    fill_bucket(*bus, b, {6}, 1000, {8});
  }
  TEST_ASSERT_TRUE(bus->has(6, Code::ModuleNoReply));
  ModuleRow row[1];
  TEST_ASSERT_EQUAL_UINT32(1, bus->mon.rows(row, 1));
  TEST_ASSERT_EQUAL_UINT32(88, row[0].missed_hour);
  fill_bucket(*bus, 23, {6}, 1000, {7});
  TEST_ASSERT_FALSE(bus->has(6, Code::ModuleNoReply));
}

// A bucket with lost bytes is left out: while it is one of the 11 complete buckets of the window only 10 are
// measured and nothing is judged; once it rolled out of the ring the window is judged again.  The lost bucket counts
// once in the summary.
void test_no_reply_lost_bucket()
{
  auto bus = std::make_unique<Bus>(kLimits);
  for (uint64_t b = 0; b < 15; ++b)
  {
    if (b == 4)
    {
      bus->mon.line_loss(b * kBucket + 10u);
      bus->mon.line_loss(b * kBucket + 20u);
    }
    fill_bucket(*bus, b, {7}, 1000, {11});
  }
  TEST_ASSERT_FALSE(bus->has(7, Code::ModuleNoReply));
  TEST_ASSERT_EQUAL_UINT32(1, bus->mon.summary().lost_buckets);
  fill_bucket(*bus, 15, {7}, 1000, {11});
  TEST_ASSERT_TRUE(bus->has(7, Code::ModuleNoReply));
  ModuleRow row[1];
  (void)bus->mon.rows(row, 1);
  TEST_ASSERT_EQUAL_UINT32(11000, row[0].windows_hour);
}

// The per-address totals of a 27.8 h run (the two dimmers at about 0.33 % and 0.29 %) give no finding over an hour.
void test_series_totals_no_finding()
{
  auto bus = std::make_unique<Bus>(kLimits);
  std::vector<uint8_t> addrs;
  std::vector<uint32_t> windows;
  std::vector<uint32_t> missed;
  for (const capture::ModuleTotals &m : capture::kModuleTotals)
  {
    addrs.push_back(m.addr);
    const uint64_t bucket_s = kBucket / kS;
    windows.push_back(static_cast<uint32_t>(m.polls * bucket_s / capture::kTotalsRunS));
    missed.push_back(static_cast<uint32_t>(((m.polls - m.replies) * bucket_s + capture::kTotalsRunS / 2u) /
                                           capture::kTotalsRunS));
  }
  for (uint64_t b = 0; b < 12; ++b)
  {
    const uint32_t most = 2400;
    const uint64_t step = kBucket / most;
    for (uint32_t k = 0; k < most; ++k)
    {
      for (std::size_t i = 0; i < addrs.size(); ++i)
      {
        if (k < windows[i])
        {
          bus->poll(addrs[i], b * kBucket + k * step + 1u, k < missed[i] ? Bytes{} : kAck);
        }
      }
    }
    bus->mon.tick((b + 1u) * kBucket, bus->table);
  }
  TEST_ASSERT_EQUAL_UINT32(0, bus->found().size());
  ModuleRow rows[32];
  TEST_ASSERT_EQUAL_UINT32(24, bus->mon.rows(rows, 32));
  TEST_ASSERT_EQUAL_UINT8(12, rows[11].addr);
  TEST_ASSERT_EQUAL_UINT32(11u * 2291u, rows[11].windows_hour);
  TEST_ASSERT_EQUAL_UINT32(11u * 8u, rows[11].missed_hour);
}

// ---------------------------------------------------------------- supply

// The supply of a status reply: the IO8 frame of the capture (24.10 V), the 7th value of ANALOG_IN_DIN, an
// implausible value rejected, other request codes and kinds give none.
void test_supply_of_reply()
{
  uint16_t cv = 0;
  bool rejected = true;
  TEST_ASSERT_TRUE(supply_of_reply(0x04, kIo8Status.data(), static_cast<uint8_t>(kIo8Status.size()), cv, rejected));
  TEST_ASSERT_EQUAL_UINT16(2410, cv);
  TEST_ASSERT_FALSE(rejected);
  const Bytes analog = with_xor({0xAA, 0x00, 0x13, 0x01, 0x02, 0x0E, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                 0x00, 0x00, 0x00, 0x00, 0x00, 0x88, 0x09, 0x00});
  TEST_ASSERT_TRUE(supply_of_reply(0x0B, analog.data(), static_cast<uint8_t>(analog.size()), cv, rejected));
  TEST_ASSERT_EQUAL_UINT16(2440, cv);
  cv = 7;
  const Bytes low = supply_reply(499);
  TEST_ASSERT_FALSE(supply_of_reply(0x04, low.data(), static_cast<uint8_t>(low.size()), cv, rejected));
  TEST_ASSERT_TRUE(rejected);
  TEST_ASSERT_EQUAL_UINT16(7, cv);
  const Bytes high = supply_reply(4001);
  TEST_ASSERT_FALSE(supply_of_reply(0x04, high.data(), static_cast<uint8_t>(high.size()), cv, rejected));
  TEST_ASSERT_TRUE(rejected);
  const Bytes edge = supply_reply(500);
  TEST_ASSERT_TRUE(supply_of_reply(0x04, edge.data(), static_cast<uint8_t>(edge.size()), cv, rejected));
  TEST_ASSERT_EQUAL_UINT16(500, cv);
  TEST_ASSERT_FALSE(supply_of_reply(0xF0, kIo8Status.data(), static_cast<uint8_t>(kIo8Status.size()), cv, rejected));
  TEST_ASSERT_FALSE(supply_of_reply(0x04, kAck.data(), 4, cv, rejected));
  const Bytes dimmer = {0xAA, 0x00, 0x07, 0x01, 0x01, 0x02, 0x10, 0x00, 0x00, 0xBF};
  TEST_ASSERT_FALSE(supply_of_reply(0x04, dimmer.data(), static_cast<uint8_t>(dimmer.size()), cv, rejected));
  TEST_ASSERT_FALSE(rejected);
}

// The types and families that report their supply.
void test_supply_reported_types()
{
  TEST_ASSERT_TRUE(supply_reported(0x1E, 0));
  TEST_ASSERT_TRUE(supply_reported(0x2A, 0));
  TEST_ASSERT_FALSE(supply_reported(0x1A, 0)); // dimmer
  TEST_ASSERT_FALSE(supply_reported(0x1A, static_cast<uint8_t>(tfa::Family::RollerShutter)));
  TEST_ASSERT_TRUE(supply_reported(0, static_cast<uint8_t>(tfa::Family::RollerShutter)));
  TEST_ASSERT_TRUE(supply_reported(0, static_cast<uint8_t>(tfa::Family::AnalogIn)));
  TEST_ASSERT_FALSE(supply_reported(0, static_cast<uint8_t>(tfa::Family::Dimmer)));
  TEST_ASSERT_FALSE(supply_reported(0, 0));
}

// Limit −1 / 0 / +1 (21.99 / 22.00 / 22.01 V): only the value below raises the warning, after the 60 s hold; it
// stays at 22.19 V and clears at 22.20 V; a module of unknown type shows its value without a warning.
void test_supply_low_limit_hold_and_clear()
{
  auto bus = std::make_unique<Bus>(kLimits);
  TEST_ASSERT_TRUE(bus->table.seed(9, 1, 0x1E));
  TEST_ASSERT_TRUE(bus->table.seed(10, 2, 0x1E));
  TEST_ASSERT_TRUE(bus->table.seed(11, 3, 0x1E));
  for (uint64_t t = 1 * kS; t < 62 * kS; t += kS)
  {
    bus->poll(9, t, supply_reply(2199));
    bus->poll(10, t, supply_reply(2200));
    bus->poll(11, t, supply_reply(2201));
    bus->poll(12, t, supply_reply(2100)); // unknown type
  }
  bus->mon.tick(1 * kS + 59999000u, bus->table);
  TEST_ASSERT_FALSE(bus->has(9, Code::SupplyLow));
  bus->mon.tick(1 * kS + 60000000u, bus->table);
  TEST_ASSERT_TRUE(bus->has(9, Code::SupplyLow));
  TEST_ASSERT_FALSE(bus->has(10, Code::SupplyLow));
  TEST_ASSERT_FALSE(bus->has(11, Code::SupplyLow));
  TEST_ASSERT_FALSE(bus->has(12, Code::SupplyLow));
  const std::vector<Finding> f = bus->found();
  TEST_ASSERT_EQUAL_UINT32(1, f.size());
  TEST_ASSERT_EQUAL_UINT32(2199, f[0].value);
  TEST_ASSERT_TRUE(f[0].sn_known);
  TEST_ASSERT_EQUAL_UINT32(1, f[0].sn);
  TEST_ASSERT_EQUAL_UINT8(0x1E, f[0].hw);
  ModuleRow rows[8];
  TEST_ASSERT_EQUAL_UINT32(4, bus->mon.rows(rows, 8));
  TEST_ASSERT_EQUAL_UINT16(2100, rows[3].supply_cv);
  TEST_ASSERT_EQUAL_UINT16(2100, rows[3].supply_min_hour_cv);
  TEST_ASSERT_TRUE(rows[3].supply_at_us == 61 * kS);
  bus->poll(9, 62 * kS, supply_reply(2219));
  bus->mon.tick(62 * kS + 1000u, bus->table);
  TEST_ASSERT_TRUE(bus->has(9, Code::SupplyLow));
  bus->poll(9, 63 * kS, supply_reply(2220));
  bus->mon.tick(63 * kS + 1000u, bus->table);
  TEST_ASSERT_FALSE(bus->has(9, Code::SupplyLow));
  TEST_ASSERT_EQUAL_UINT32(1, bus->mon.rows(rows, 1));
  TEST_ASSERT_EQUAL_UINT16(2199, rows[0].supply_min_hour_cv);
}

// A low run broken by a value at the limit starts the hold again; an implausible value counts as rejected.
void test_supply_hold_restarts()
{
  auto bus = std::make_unique<Bus>(kLimits);
  TEST_ASSERT_TRUE(bus->table.seed(9, 1, 0x1E));
  for (uint64_t t = 1 * kS; t < 120 * kS; t += kS)
  {
    bus->poll(9, t, supply_reply(t == 40 * kS ? 2200 : 2150));
  }
  bus->poll(8, 120 * kS, supply_reply(100));
  bus->mon.tick(100 * kS, bus->table);
  TEST_ASSERT_FALSE(bus->has(9, Code::SupplyLow));
  bus->mon.tick(101 * kS, bus->table);
  TEST_ASSERT_TRUE(bus->has(9, Code::SupplyLow));
  TEST_ASSERT_EQUAL_UINT32(1, bus->mon.summary().supply_rejected);
}

// ---------------------------------------------------------------- reply time per module (0.11.0)

// Timed replies set the module's longest reply and count as timed, a same-chunk reply counts as fast, a missed window
// counts as neither; another address keeps its own values; the bus summary sees the same longest reply.
void test_module_reply_time_timed_and_fast()
{
  auto bus = std::make_unique<Bus>(kLimits);
  bus->poll(5, 1 * kS, kAck, 700);
  bus->poll(5, 2 * kS, kAck, 1200);
  bus->poll(5, 3 * kS, kAck, 0, true);
  bus->poll(5, 4 * kS, Bytes{});
  bus->poll(6, 5 * kS, kAck, 300);
  bus->mon.tick(6 * kS, bus->table);
  ModuleRow rows[4];
  TEST_ASSERT_EQUAL_UINT32(2, bus->mon.rows(rows, 4));
  TEST_ASSERT_EQUAL_UINT32(1200, rows[0].latency_max_hour_us);
  TEST_ASSERT_EQUAL_UINT32(2, rows[0].timed_hour);
  TEST_ASSERT_EQUAL_UINT32(1, rows[0].fast_hour);
  TEST_ASSERT_EQUAL_UINT32(300, rows[1].latency_max_hour_us);
  TEST_ASSERT_EQUAL_UINT32(1, rows[1].timed_hour);
  TEST_ASSERT_EQUAL_UINT32(0, rows[1].fast_hour);
  TEST_ASSERT_EQUAL_UINT32(1200, bus->mon.summary().latency_max_hour_us);
}

// Only fast replies: no longest reply (0) and no timed reply, every reply counted as fast.
void test_module_reply_time_untimed_only()
{
  auto bus = std::make_unique<Bus>(kLimits);
  for (uint64_t k = 1; k <= 3; ++k)
  {
    bus->poll(9, k * kS, kAck, 0, true);
  }
  bus->mon.tick(4 * kS, bus->table);
  ModuleRow rows[2];
  TEST_ASSERT_EQUAL_UINT32(1, bus->mon.rows(rows, 2));
  TEST_ASSERT_EQUAL_UINT32(0, rows[0].latency_max_hour_us);
  TEST_ASSERT_EQUAL_UINT32(0, rows[0].timed_hour);
  TEST_ASSERT_EQUAL_UINT32(3, rows[0].fast_hour);
  TEST_ASSERT_EQUAL_UINT32(0, bus->mon.summary().latency_max_hour_us);
}

// A timed reply stays in the row while its bucket is in the window (the last bucket of the hour) and leaves it when
// the window rolls past that bucket.
void test_module_reply_time_window_rolls()
{
  auto bus = std::make_unique<Bus>(kLimits);
  bus->poll(5, 1 * kS, kAck, 900);
  bus->poll(5, 11u * kBucket + kS, kAck, 0, true);
  bus->mon.tick(11u * kBucket + 2 * kS, bus->table);
  ModuleRow rows[2];
  TEST_ASSERT_EQUAL_UINT32(1, bus->mon.rows(rows, 2));
  TEST_ASSERT_EQUAL_UINT32(900, rows[0].latency_max_hour_us);
  TEST_ASSERT_EQUAL_UINT32(1, rows[0].timed_hour);
  TEST_ASSERT_EQUAL_UINT32(1, rows[0].fast_hour);
  bus->mon.tick(12u * kBucket + kS, bus->table);
  TEST_ASSERT_EQUAL_UINT32(1, bus->mon.rows(rows, 2));
  TEST_ASSERT_EQUAL_UINT32(0, rows[0].latency_max_hour_us);
  TEST_ASSERT_EQUAL_UINT32(0, rows[0].timed_hour);
  TEST_ASSERT_EQUAL_UINT32(1, rows[0].fast_hour);
}

// ---------------------------------------------------------------- summary, start, errors

// Replay of 1 s of polling: load of the bytes over the time, no damage, the longest reply, the last frame; retries
// and errors by kind; start() empties the counts and keeps the identities.
void test_summary_replay_and_start()
{
  tfa::ErrorLog log;
  tfa::Analyzer a(log);
  auto mon = std::make_unique<Monitor>(kLimits);
  TEST_ASSERT_TRUE(a.add_observer(*mon));
  a.start();
  mon->start(0);
  replay(a, *mon, capture::kV30Bytes, capture::kV30Records);
  a.poll(1100000, true);
  mon->tick(1100000, a.modules());
  const BusSummary s = mon->summary();
  const uint64_t busy_us = static_cast<uint64_t>(sizeof capture::kV30Bytes) * tfa::kCharNs / 1000u;
  TEST_ASSERT_EQUAL_UINT16(busy_us * 1000u / 1100000u, s.load_permille);
  TEST_ASSERT_TRUE(s.load_permille > 240 && s.load_permille < 300);
  TEST_ASSERT_EQUAL_UINT32(0, s.damaged_hour);
  TEST_ASSERT_EQUAL_UINT32(0, s.stalls_day);
  TEST_ASSERT_EQUAL_UINT32(a.counts().latency_max_us, s.latency_max_hour_us);
  TEST_ASSERT_TRUE(s.last_frame_us > 900000 && s.last_frame_us < 1100000);
  TEST_ASSERT_EQUAL_UINT32(1, s.errors[static_cast<std::size_t>(tfa::ErrorKind::MissingReply)]);
  TEST_ASSERT_EQUAL_UINT32(0, s.lost_buckets);
  ModuleRow rows[32];
  TEST_ASSERT_EQUAL_UINT32(24, mon->rows(rows, 32));
  // Address 11, an IO8 of the capture: 24.10, 23.98, 24.12, 24.18, 24.12, 24.04, 24.07 V in that second.
  TEST_ASSERT_EQUAL_UINT8(11, rows[10].addr);
  TEST_ASSERT_EQUAL_UINT16(2407, rows[10].supply_cv);
  TEST_ASSERT_EQUAL_UINT16(2398, rows[10].supply_min_hour_cv);
  mon->start(2000000);
  const BusSummary z = mon->summary();
  TEST_ASSERT_EQUAL_UINT32(0, z.errors[static_cast<std::size_t>(tfa::ErrorKind::MissingReply)]);
  TEST_ASSERT_EQUAL_UINT16(0, z.load_permille);
  TEST_ASSERT_EQUAL_UINT32(24, mon->rows(rows, 32));
  TEST_ASSERT_EQUAL_UINT16(0, rows[10].supply_cv);
  TEST_ASSERT_EQUAL_UINT32(0, rows[10].windows_hour);
}

// Stalls (a pause above 300 ms between two parts), damaged parts, retries per address, lost bytes by an overflow.
void test_summary_stalls_damage_retries()
{
  auto mon = std::make_unique<Monitor>(kLimits);
  mon->start(0);
  const Bytes f = {0xAA, 0x09, 0x04, 0xA7};
  const Bytes junk = {0x13};
  tfa::Part p;
  p.kind = tfa::PartKind::Frame;
  p.bytes = f.data();
  p.len = 4;
  p.start_us = 1000;
  p.end_us = 1350;
  mon->part(p);
  p.start_us = 301351; // 300.001 ms after the last end
  p.end_us = 301700;
  mon->part(p);
  p.start_us = 601700; // exactly 300 ms: no stall
  p.end_us = 602050;
  mon->part(p);
  p.kind = tfa::PartKind::Garbage;
  p.bytes = junk.data();
  p.len = 1;
  p.start_us = 602100;
  p.end_us = 602200;
  mon->part(p);
  tfa::ErrorEvent e;
  e.kind = tfa::ErrorKind::Retry;
  e.addr = 9;
  e.t_us = 700000;
  mon->error(e);
  mon->error(e);
  e.kind = tfa::ErrorKind::FifoOverflow;
  e.addr = 0;
  mon->error(e);
  tfa::ModuleTable table;
  table.reset();
  table.note_request(f.data(), 4);
  mon->tick(800000, table);
  const BusSummary s = mon->summary();
  TEST_ASSERT_EQUAL_UINT32(1, s.stalls_day);
  TEST_ASSERT_EQUAL_UINT32(1, s.damaged_hour);
  TEST_ASSERT_TRUE(s.last_frame_us == 602050);
  TEST_ASSERT_EQUAL_UINT32(1, s.lost_buckets);
  TEST_ASSERT_EQUAL_UINT32(2, s.errors[static_cast<std::size_t>(tfa::ErrorKind::Retry)]);
  ModuleRow row[1];
  TEST_ASSERT_EQUAL_UINT32(1, mon->rows(row, 1));
  TEST_ASSERT_EQUAL_UINT8(9, row[0].addr);
  TEST_ASSERT_EQUAL_UINT32(2, row[0].retries);
  // The stall leaves the day ring after a day of buckets; the damage leaves the window after an hour.
  mon->tick(86400000000ull + 900000u, table);
  TEST_ASSERT_EQUAL_UINT32(0, mon->summary().stalls_day);
  TEST_ASSERT_EQUAL_UINT32(0, mon->summary().damaged_hour);
}

// ---------------------------------------------------------------- learned map

// The map changes when a serial is learned, not when nothing changed, and again for a swapped module; JSON round
// trip keeps every entry.
void test_map_change_and_json_round_trip()
{
  auto mon = std::make_unique<Monitor>(kLimits);
  tfa::ModuleTable table;
  table.reset();
  auto map = std::make_unique<ModuleMap>();
  TEST_ASSERT_FALSE(mon->take_map_change(table, *map));
  TEST_ASSERT_TRUE(table.seed(12, 320003635u, 0x1A));
  TEST_ASSERT_TRUE(table.seed(3, 7, 0));
  TEST_ASSERT_TRUE(mon->take_map_change(table, *map));
  TEST_ASSERT_EQUAL_UINT8(2, map->count);
  TEST_ASSERT_EQUAL_UINT8(3, map->entries[0].addr);
  TEST_ASSERT_EQUAL_UINT8(12, map->entries[1].addr);
  TEST_ASSERT_FALSE(mon->take_map_change(table, *map));
  TEST_ASSERT_TRUE(table.seed(12, 320003636u, 0x1A));
  TEST_ASSERT_TRUE(mon->take_map_change(table, *map));
  TEST_ASSERT_EQUAL_UINT32(320003636u, map->entries[1].sn);
  JsonDocument doc;
  map_to_json(*map, doc.to<JsonObject>());
  char text[160];
  serializeJson(doc, text, sizeof text);
  TEST_ASSERT_EQUAL_STRING(
      "{\"modules\":[{\"address\":3,\"serial\":7,\"hwType\":0},{\"address\":12,\"serial\":320003636,\"hwType\":26}]}",
      text);
  auto back = std::make_unique<ModuleMap>();
  TEST_ASSERT_TRUE(map_from_json(doc.as<JsonObjectConst>(), *back));
  TEST_ASSERT_EQUAL_UINT8(2, back->count);
  TEST_ASSERT_EQUAL_UINT32(7, back->entries[0].sn);
  TEST_ASSERT_EQUAL_UINT8(26, back->entries[1].hw);
  // Unsorted input comes out sorted.
  JsonDocument in;
  TEST_ASSERT_TRUE(deserializeJson(in, "{\"modules\":[{\"address\":20,\"serial\":1,\"hwType\":0},"
                                       "{\"address\":2,\"serial\":2,\"hwType\":0},"
                                       "{\"address\":9,\"serial\":3,\"hwType\":30}]}") == DeserializationError::Ok);
  TEST_ASSERT_TRUE(map_from_json(in.as<JsonObjectConst>(), *back));
  TEST_ASSERT_EQUAL_UINT8(3, back->count);
  TEST_ASSERT_EQUAL_UINT8(2, back->entries[0].addr);
  TEST_ASSERT_EQUAL_UINT8(9, back->entries[1].addr);
  TEST_ASSERT_EQUAL_UINT8(20, back->entries[2].addr);
}

// A damaged or wrong-typed map is refused and leaves the map as it was.
void test_map_json_rejects()
{
  static const char *const kBad[] = {
      "{}",
      "{\"modules\":{}}",
      "{\"modules\":[1]}",
      "{\"modules\":[{\"address\":1,\"serial\":1}]}",
      "{\"modules\":[{\"address\":0,\"serial\":1,\"hwType\":0}]}",
      "{\"modules\":[{\"address\":255,\"serial\":1,\"hwType\":0}]}",
      "{\"modules\":[{\"address\":256,\"serial\":1,\"hwType\":0}]}",
      "{\"modules\":[{\"address\":1,\"serial\":-1,\"hwType\":0}]}",
      "{\"modules\":[{\"address\":1,\"serial\":\"5\",\"hwType\":0}]}",
      "{\"modules\":[{\"address\":1,\"serial\":4294967296,\"hwType\":0}]}",
      "{\"modules\":[{\"address\":1,\"serial\":1,\"hwType\":256}]}",
      "{\"modules\":[{\"address\":1.5,\"serial\":1,\"hwType\":0}]}",
      "{\"modules\":[{\"address\":4,\"serial\":1,\"hwType\":0},{\"address\":4,\"serial\":2,\"hwType\":0}]}",
  };
  auto map = std::make_unique<ModuleMap>();
  map->count = 1;
  map->entries[0].addr = 7;
  map->entries[0].sn = 70;
  for (const char *text : kBad)
  {
    JsonDocument doc;
    TEST_ASSERT_TRUE(deserializeJson(doc, text) == DeserializationError::Ok);
    TEST_ASSERT_FALSE_MESSAGE(map_from_json(doc.as<JsonObjectConst>(), *map), text);
    TEST_ASSERT_EQUAL_UINT8(1, map->count);
    TEST_ASSERT_EQUAL_UINT32(70, map->entries[0].sn);
  }
  // 254 entries fit, 255 do not.
  JsonDocument big;
  JsonArray list = big["modules"].to<JsonArray>();
  for (unsigned a = 1; a <= 254; ++a)
  {
    JsonObject o = list.add<JsonObject>();
    o["address"] = a;
    o["serial"] = a;
    o["hwType"] = 0;
  }
  TEST_ASSERT_TRUE(map_from_json(big.as<JsonObjectConst>(), *map));
  TEST_ASSERT_EQUAL_UINT8(254, map->count);
  JsonObject extra = list.add<JsonObject>();
  extra["address"] = 1;
  extra["serial"] = 1;
  extra["hwType"] = 0;
  TEST_ASSERT_FALSE(map_from_json(big.as<JsonObjectConst>(), *map));
}

// Unity runner of the TF-Bus monitor tests.
int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_limits_valid);
  RUN_TEST(test_silent_at_limit);
  RUN_TEST(test_silent_polled_and_detached);
  RUN_TEST(test_frozen_while_bus_not_alive);
  RUN_TEST(test_restart_replay_no_finding);
  RUN_TEST(test_no_reply_rate_limits);
  RUN_TEST(test_no_reply_clear_with_rollover);
  RUN_TEST(test_no_reply_lost_bucket);
  RUN_TEST(test_series_totals_no_finding);
  RUN_TEST(test_supply_of_reply);
  RUN_TEST(test_supply_reported_types);
  RUN_TEST(test_supply_low_limit_hold_and_clear);
  RUN_TEST(test_supply_hold_restarts);
  RUN_TEST(test_summary_replay_and_start);
  RUN_TEST(test_module_reply_time_timed_and_fast);
  RUN_TEST(test_module_reply_time_untimed_only);
  RUN_TEST(test_module_reply_time_window_rolls);
  RUN_TEST(test_summary_stalls_damage_retries);
  RUN_TEST(test_map_change_and_json_round_trip);
  RUN_TEST(test_map_json_rejects);
  return UNITY_END();
}
