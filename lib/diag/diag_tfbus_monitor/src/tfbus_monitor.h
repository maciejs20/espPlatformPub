#pragma once

// TF-Bus module monitor: an observer of the bus analysis (diag_tfbus_analysis Analyzer) that keeps per bus address the
// reply windows and missed replies in time buckets, the controller's retries, the last supply voltage the module
// reported and the time of its last valid reply, a summary of the bus (load, damaged frames, stalls, longest reply,
// error counts), and turns three conditions into findings:
//   - ModuleSilent: an address that answered before has had no valid reply for `silent_ms` while the bus is alive
//     (some address answered within `bus_alive_ms`); covers a polled module that stays silent and one the controller
//     stopped polling; cleared by its next valid reply;
//   - ModuleNoReply: missed windows / reply windows of the address over the bucket window (`buckets` of `bucket_ms`)
//     at or above `miss_warn_permille`, only once `min_buckets` complete buckets are measured; cleared below
//     `miss_clear_permille`;
//   - SupplyLow: the latest supply value of a module type that reports its supply stayed below `supply_low_cv` for
//     `supply_hold_ms`; cleared by a value at or above `supply_low_cv` + `supply_hysteresis_cv`.
// While the bus is not alive (a controller restart: RESET, seconds of silence, configuration) no rule changes state.
// A bucket in which bytes were lost (UART FIFO overflow, driver ring full) is not measured and is left out.
//
// Counting: a reply window is an addressed request that expects a reply (tfbus_proto.h expects_reply); a missed
// window got no valid reply (a MissingReply, or a damaged part instead of the reply).  Supply: status record 0x02 with
// byte_nr 2 is the supply (u16 LE, 1/100 V, F-81, F-113); with byte_nr 14 (ANALOG_IN_DIN, analog-din.md:97-108) the
// last of its seven values is.  Values outside kSupplyMinCv..kSupplyMaxCv are no supply: counted, not used.  A supply
// finding is raised only for the module types seen to report their supply (rollers, IO8, IO_FM, LED_RGBW DIN/FM, touch
// panels, ANALOG_IN_DIN; supply_reported()); another type shows its value without a finding (hypothesis: such a type
// might send a 2-byte 0x02 record for an analog input).
//
// The limits are the product's (its config constants citing its decisions), never a user setting.  Times are the
// analysis' times (µs of the receive task's clock).  The learned map (address -> serial, hwType) is handed out on a
// change for the product to persist, and read back by the product through Analyzer::seed_module().
//
// Value class, no heap (≈ 70 KB since 0.11.0, placed in PSRAM by the owner).  One owner task (the receive task, under the
// analysis lock); readers copy rows, summary and findings under that lock.  Pure logic (C++ std, ArduinoJson for the
// map), tested in test/native/diag/test_tfbus_monitor.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

#include "tfbus_analyzer.h"
#include "tfbus_events.h"
#include "tfbus_modules.h"

namespace diag_tfbus_monitor
{

// Most buckets of the statistics window (12 x 5 min = one hour in the decided limits).
constexpr std::size_t kMaxBuckets = 12;
// Buckets of the day ring of the stall count (24 h of 5-minute buckets).
constexpr std::size_t kMaxDayBuckets = 288;
// Length of a day in milliseconds (the stall count covers it).
constexpr uint32_t kDayMs = 86400000u;
// Bus addresses of the per-address table (0..255; modules use 1..254).
constexpr std::size_t kAddresses = 256;
// Entries of a learned map: every module address 1..254.
constexpr std::size_t kMapEntries = 254;
// Plausible supply range in 1/100 V (5.00–40.00 V): a value outside is no supply (design of the monitor, 3.3).
constexpr uint16_t kSupplyMinCv = 500;
constexpr uint16_t kSupplyMaxCv = 4000;

// The product's limits (see the file comment).
struct Limits
{
  uint32_t silent_ms;            // ModuleSilent after this long without a valid reply
  uint32_t bus_alive_ms;         // the bus is alive while some address answered within this
  uint32_t bucket_ms;            // length of one statistics bucket
  uint32_t supply_hold_ms;       // SupplyLow after the supply stayed low this long
  uint32_t stall_ms;             // a pause between two parts longer than this is a stall of the controller
  uint16_t miss_warn_permille;   // ModuleNoReply at or above this missed rate (‰)
  uint16_t miss_clear_permille;  // cleared below this rate (‰)
  uint16_t supply_low_cv;        // SupplyLow below this supply (1/100 V)
  uint16_t supply_hysteresis_cv; // cleared at supply_low_cv + this or more
  uint8_t buckets;               // buckets of the statistics window (1..kMaxBuckets)
  uint8_t min_buckets;           // complete measured buckets before ModuleNoReply is judged (1..buckets)
};

// True when `l` can be used: every time above 0, 1 <= min_buckets <= buckets <= kMaxBuckets, 0 < clear <= warn <= 1000
// and the supply limit with its hysteresis inside the plausible range.  For a static_assert in the product.
constexpr bool limits_valid(const Limits &l)
{
  return l.silent_ms > 0 && l.bus_alive_ms > 0 && l.bucket_ms > 0 && l.supply_hold_ms > 0 && l.stall_ms > 0 &&
         l.buckets >= 1 && l.buckets <= kMaxBuckets && l.min_buckets >= 1 && l.min_buckets <= l.buckets &&
         l.miss_clear_permille > 0 && l.miss_clear_permille <= l.miss_warn_permille && l.miss_warn_permille <= 1000 &&
         l.supply_low_cv >= kSupplyMinCv && l.supply_low_cv + l.supply_hysteresis_cv <= kSupplyMaxCv;
}

// The conditions the monitor reports (bit 1 << code in ModuleRow::codes).
enum class Code : uint8_t
{
  ModuleSilent = 0,
  ModuleNoReply,
  SupplyLow,
};
constexpr std::size_t kCodes = 3;

// One active condition of one address.
struct Finding
{
  Code code = Code::ModuleSilent;
  uint8_t addr = 0;
  uint32_t sn = 0;
  bool sn_known = false;
  uint8_t hw = 0;     // hwType, 0 = unknown
  uint32_t value = 0; // ModuleSilent: ms since its last valid reply; ModuleNoReply: missed rate in ppm; SupplyLow:
                      // the supply in 1/100 V
};

// What the monitor knows of one active address.
struct ModuleRow
{
  uint8_t addr = 0;
  uint8_t hw = 0;                  // hwType, 0 = unknown
  uint8_t family = 0;              // inferred family (diag_tfbus_analysis::Family), 0 = unknown
  uint32_t sn = 0;
  bool sn_known = false;
  uint64_t last_reply_us = 0;      // 0 = no valid reply seen
  uint32_t windows_hour = 0;       // reply windows over the measured buckets of the window
  uint32_t missed_hour = 0;        // of them without a valid reply
  uint32_t retries = 0;            // the controller's retries since start()
  uint8_t buckets_measured = 0;    // complete measured buckets in the window (the same for every address)
  uint16_t supply_cv = 0;          // latest supply, 0 = never reported
  uint16_t supply_min_hour_cv = 0; // lowest supply over the window, 0 = none
  uint64_t supply_at_us = 0;       // time of the latest supply value
  uint8_t codes = 0;               // active conditions, bit 1 << Code
  // Reply times over the window (0.11.0), counted like the bus summary's longest reply: a timed reply had an idle
  // line between request and reply (not latency_bounded); a fast one followed in the same UART chunk, below the
  // timing resolution (latency_bounded).
  uint32_t latency_max_hour_us = 0; // longest timed reply, 0 = none timed
  uint32_t timed_hour = 0;          // timed replies
  uint32_t fast_hour = 0;           // fast (untimed) replies
};

// Summary of the bus.
struct BusSummary
{
  uint64_t last_frame_us = 0;        // end of the last valid frame, 0 = none
  uint16_t load_permille = 0;        // busy line time over the last complete bucket (the current one before)
  uint32_t damaged_hour = 0;         // damaged parts (bad XOR, truncated, garbage) over the window
  uint32_t stalls_day = 0;           // pauses above stall_ms over the last day
  uint32_t latency_max_hour_us = 0;  // longest timed reply over the window
  uint32_t lost_buckets = 0;         // buckets not measured since start() (bytes lost)
  uint32_t supply_rejected = 0;      // supply records outside the plausible range since start()
  uint32_t errors[diag_tfbus_analysis::kErrorKinds] = {}; // bus errors by kind since start()
};

// The learned map: every address with a known serial.
struct ModuleMap
{
  struct Entry
  {
    uint8_t addr = 0;
    uint8_t hw = 0; // 0 = unknown
    uint32_t sn = 0;
  };
  Entry entries[kMapEntries];
  uint8_t count = 0; // entries in use, by address ascending
};

// True when the module type `hw` (or, unknown, the inferred `family`) is seen to report its supply.
bool supply_reported(uint8_t hw, uint8_t family);

// The supply a reply `rep` (`len` bytes) to request code `req_code` reports into `cv` (1/100 V); false when it holds
// none.  `rejected` is set when it holds a supply record outside the plausible range (then the result is false).
bool supply_of_reply(uint8_t req_code, const uint8_t *rep, uint8_t len, uint16_t &cv, bool &rejected);

// The monitor (see the file comment).
class Monitor final : public diag_tfbus_analysis::Observer
{
public:
  // Works with `limits` (limits_valid(limits) is the caller's duty).
  explicit Monitor(const Limits &limits);

  // Starts at `now_us`: every count, bucket, supply value and condition empty; the identities and the map kept.
  void start(uint64_t now_us);

  // Bytes were lost at `t_us`: the current bucket is not measured.
  void line_loss(uint64_t t_us);

  // At `now_us`: buckets roll, the identities of `table` are copied, the rules run (not while the bus is not alive).
  void tick(uint64_t now_us, const diag_tfbus_analysis::ModuleTable &table);

  // When the serials or types of `table` differ from the map handed out last: the new map into `out`, true.
  bool take_map_change(const diag_tfbus_analysis::ModuleTable &table, ModuleMap &out);

  // Rows of the active addresses, ascending, into `out` (at most `cap`); returns their number.
  std::size_t rows(ModuleRow *out, std::size_t cap) const;

  // The bus summary at the last tick().
  BusSummary summary() const;

  // Active conditions by address and code into `out` (at most `cap`); returns their number.
  std::size_t findings(Finding *out, std::size_t cap) const;

  // True when some address answered within bus_alive_ms before `now_us`.
  bool bus_alive(uint64_t now_us) const;

  // Observer: bytes, damaged parts, stalls, last frame.
  void part(const diag_tfbus_analysis::Part &p) override;
  // Observer: reply windows, missed windows, latency, supply.
  void transaction(const diag_tfbus_analysis::Transaction &t) override;
  // Observer: error counts, retries, lost bytes.
  void error(const diag_tfbus_analysis::ErrorEvent &e) override;

private:
  // What the monitor keeps of one address.
  struct Slot
  {
    uint32_t windows[kMaxBuckets] = {};
    uint32_t missed[kMaxBuckets] = {};
    uint16_t supply_min[kMaxBuckets] = {}; // 0 = no value in that bucket
    uint32_t latency_max[kMaxBuckets] = {}; // longest timed reply in that bucket (µs), 0 = none
    uint16_t timed[kMaxBuckets] = {};       // timed replies in that bucket (saturating)
    uint16_t fast[kMaxBuckets] = {};        // fast (latency_bounded) replies in that bucket (saturating)
    uint32_t retries = 0;
    uint32_t sn = 0;
    uint8_t hw = 0;
    uint8_t family = 0;
    bool sn_known = false;
    bool active = false;
    uint16_t supply_cv = 0;
    uint64_t supply_at_us = 0;
    uint64_t low_since_us = 0; // first time of the current run of low values, 0 = not low
    uint64_t last_reply_us = 0;
    uint8_t codes = 0;
  };

  // Moves the buckets on to the one that holds `t_us`.
  void roll(uint64_t t_us);
  // Number of complete measured buckets in the window.
  uint8_t measured() const;
  // True when bucket `i` counts in the window sums (complete and measured, or the current one when measured).
  bool counts_in_window(std::size_t i) const;
  // Sets or clears condition `c` of slot `s`.
  static void set_code(Slot &s, Code c, bool on);
  // The three rules of address slot `s` at `now_us`, with `measured` complete measured buckets in the window.
  void judge(Slot &s, uint64_t now_us, uint8_t measured);
  // Sums of reply windows and missed windows of slot `s` over the buckets of the window.
  void window_sums(const Slot &s, uint64_t &windows, uint64_t &missed) const;
  // The reply time of transaction `t` (it has a reply) in slot `s` and the bus summary, current bucket.
  void reply_time(Slot &s, const diag_tfbus_analysis::Transaction &t);
  // A supply value `cv` of slot `s` at `t_us`.
  void supply(Slot &s, uint16_t cv, uint64_t t_us);
  // Fills the row of address `addr`.
  void fill_row(uint8_t addr, ModuleRow &row) const;
  // Value of condition `c` of address `addr` for its finding.
  uint32_t finding_value(uint8_t addr, Code c) const;

  Limits limits_;
  Slot slots_[kAddresses];
  // Buckets of the window (ring, cur_ = the bucket being filled).
  uint32_t bytes_[kMaxBuckets] = {};
  uint32_t damaged_[kMaxBuckets] = {};
  uint32_t latency_max_[kMaxBuckets] = {};
  bool complete_[kMaxBuckets] = {};
  bool lost_[kMaxBuckets] = {};
  uint8_t cur_ = 0;
  uint64_t bucket_start_us_ = 0;
  // Day ring of the stall counts, one per bucket.
  uint16_t stalls_[kMaxDayBuckets] = {};
  uint16_t day_cur_ = 0;
  uint16_t day_buckets_ = 1;
  bool started_ = false;
  uint64_t last_tick_us_ = 0;
  uint64_t last_any_reply_us_ = 0;
  uint64_t last_frame_us_ = 0;
  uint64_t last_part_end_us_ = 0;
  uint32_t lost_buckets_ = 0;
  uint32_t supply_rejected_ = 0;
  uint32_t errors_[diag_tfbus_analysis::kErrorKinds] = {};
  ModuleMap map_;
};

// Reads a learned map `{"modules":[{"address":1..254,"serial":u32,"hwType":0..255},…]}` into `out`; false (`out`
// unchanged) for a damaged one: not an object with a "modules" array, an element without one of the three fields or
// with a wrong type or value, an address twice, more than kMapEntries elements.  The entries are sorted by address.
bool map_from_json(JsonObjectConst in, ModuleMap &out);

// Writes map `m` in the form map_from_json() reads.
void map_to_json(const ModuleMap &m, JsonObject out);

} // namespace diag_tfbus_monitor
