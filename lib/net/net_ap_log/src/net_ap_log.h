#pragma once

// Log of the configuration AP's clients (since 0.26.0, op. 2026-11-20): what a client connect, address, leave, drop or
// wrong password looks like in the log, and how repeated attempts of one client collapse into one summary line per
// window.  Pure logic without hardware; src/net/link/wifi_ap_log.cpp maps the SDK events to Event and logs the lines.
//
// Threads: every function is pure or works on its own object; Collapser has one owner, the net task (not thread-safe).

#include <cstddef>
#include <cstdint>

namespace ap_log
{

// Kind of AP client event (WIFI_EVENT_AP_STACONNECTED, IP_EVENT_AP_STAIPASSIGNED, WIFI_EVENT_AP_STADISCONNECTED,
// WIFI_EVENT_AP_WRONG_PASSWORD).
enum class Kind : uint8_t
{
  Connected,
  IpAssigned,
  Disconnected,
  WrongPassword,
};

// RSSI value meaning "not known" (since 0.27.0): the driver reports only negative dBm values, so 0 never is a reading.
constexpr int8_t kRssiUnknown = 0;

// One AP client event, 15 B, copied through the driver's FreeRTOS queue.
struct Event
{
  Kind kind = Kind::Connected;
  uint8_t mac[6] = {};
  uint8_t aid = 0;      // association id (Connected)
  uint16_t reason = 0;  // 802.11 / IDF reason code (Disconnected)
  uint8_t ip[4] = {};   // assigned address (IpAssigned)
  // Client signal in dBm (since 0.27.0), set by the net task before the event is logged: the current reading for
  // Connected and IpAssigned, the last known one for Disconnected and WrongPassword; kRssiUnknown when none.
  int8_t rssi = kRssiUnknown;
};

// Whether an event is a normal step (Ok, logged as info) or a failure (Failed, logged as warning).
enum class Outcome : uint8_t
{
  Ok,
  Failed,
};

// One log line: the event itself (repeats 0) or a summary of `repeats` further equal events over `span_ms`.
struct Line
{
  Event event;
  uint16_t repeats = 0;
  uint32_t span_ms = 0;
};

constexpr uint8_t kSlots = 8; // clients followed at once; the AP admits 4 (Arduino softAP default), margin for churn
// A phone with a wrong key retries every few seconds: one summary per minute per client keeps the log readable and
// still shows the attempts within a minute (op. 2026-11-20).
constexpr uint32_t kRepeatWindowMs = 60000;
constexpr std::size_t kLineCap = 160;      // longest line incl. NUL (test_format_longest_fits)
constexpr std::size_t kReasonTextMax = 48; // longest reason text incl. NUL (test_reason_text_fits)

// Lines produced by one Collapser call, in slot order; at most one per slot plus the new event.
struct Lines
{
  Line items[kSlots + 1];
  uint8_t count = 0;
};

// Returns the English text of a disconnect reason code; "unknown reason" for any other code, never nullptr.
const char *reason_text(uint16_t reason);
// Returns true for the reasons of a client's own, normal leave (3, 8, 36).
bool is_leave_reason(uint16_t reason);
// Returns Ok for Connected, IpAssigned and a Disconnected with a leave reason; Failed otherwise.
Outcome outcome(const Event &e);
// Returns true when the line is logged as a warning (its event failed).
bool is_warning(const Line &l);
// Writes the line text into `out`; returns false and leaves "" (when cap > 0) when cap < kLineCap.
bool format_line(const Line &l, char *out, std::size_t cap);

// Last known signal per client (since 0.27.0): the net task stores the readings of the AP's station list and stamps
// each event with the value of its MAC, so a dropped client's line still shows the signal it had.  Fixed table of
// kSlots entries, no allocation; a new client takes a free entry or replaces the oldest written one.  One owner (net
// task).
class RssiTable
{
public:
  // Stores the reading `rssi` (dBm) of client `mac`; kRssiUnknown is ignored.
  void put(const uint8_t (&mac)[6], int8_t rssi);
  // Returns the last reading of `mac`, kRssiUnknown when none.
  int8_t get(const uint8_t (&mac)[6]) const;
  // Forgets every reading (new AP run).
  void clear();

private:
  struct Entry
  {
    bool used = false;
    uint8_t mac[6] = {};
    int8_t rssi = kRssiUnknown;
    uint32_t seq = 0; // write order, for replacing the oldest entry
  };
  Entry entries_[kSlots];
  uint32_t seq_ = 0;
};

// Collapses repeated equal events of one client (same MAC, kind, reason and address) into one summary per
// kRepeatWindowMs.  `now` is a millisecond clock that may wrap.  One owner (net task).
class Collapser
{
public:
  // Takes one event; returns the lines to log now (summaries of ended runs, then the event when it starts a run).
  Lines on_event(const Event &e, uint32_t now);
  // Periodic step; returns the summaries of runs whose window ended, frees quiet slots.
  Lines on_tick(uint32_t now);
  // Ends every run; returns the summaries of runs with repeats, frees every slot.
  Lines flush();

private:
  struct Slot
  {
    bool used = false;
    Event event;
    uint32_t first_ms = 0;
    uint32_t last_ms = 0;
    uint16_t repeats = 0;
  };

  void end_other_outcomes(const Event &e, Lines &out);
  Slot *find_same_key(const Event &e);
  Slot &take_slot(Lines &out);
  Slot slots_[kSlots];
};

// --- periodic AP statistics line (since 0.32.0, contract section 27) ---

constexpr std::size_t kStatsCap = 192; // longest stats line incl. NUL (test_stats_line_longest_fits)

// One AP client of the statistics line.
struct StatsClient
{
  uint8_t mac[6] = {};
  int8_t rssi = kRssiUnknown; // dBm; kRssiUnknown = not known ("?")
};

// Values of one statistics line.
struct Stats
{
  uint8_t clients = 0;      // clients the driver lists
  uint8_t channel = 0;      // AP channel
  const char *ps = "?";     // power save name (net_text::ps_name)
  uint32_t heap_free = 0;   // internal heap free bytes
  uint32_t heap_largest = 0; // its largest free block
};

// Writes "AP stats: <n> clients, ch <ch>, PS <ps>, internal heap <free> B (largest <blk> B); <mac> <rssi> dBm; ..."
// into `out`; clients that do not fit are counted as " +<k>".  Returns false and leaves "" (when cap > 0) when
// cap < kStatsCap or `out` is nullptr.
bool format_stats(const Stats &st, const StatsClient *list, std::size_t n, char *out, std::size_t cap);

} // namespace ap_log
