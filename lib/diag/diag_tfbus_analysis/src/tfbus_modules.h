#pragma once

// Module table of the TF-Bus analysis: per bus address the module type, the
// serial number when seen, and the counts that show a misbehaving module (requests, replies, missed
// replies, retries, other errors).
//
// Type: the hwType of a SEEK reply (SN, hwType; tfbus2-protocol.md §3) is tied to an address by the SETLOCADDR of that
// SN (the SN of a SETLOCADDR is kept for its address in any case).  A capture that started without a CLU restart sees
// no SEEK, so the module family is inferred from what only one family sends (the module
// protocol references; the examples of the 24-module bus capture of 2026-10-23):
//   - a 13-byte SmartPanel status block, or a request with a SmartPanel-only code 0x17, 0x18, 0x30, 0x31
//     (smartpanel tfbus-protocol.md §2.1, §3)                         -> SMART_PANEL;
//   - status record 0x06 BUTTON (touch-panel.md:15)                                            -> TOUCH_PANEL;
//   - status record 0x16 ROLLER_POSITION (roller-shutter.md, roller-sh-din-4.md)               -> ROLLER_SHUTTER;
//   - status record 0x01 with byte_nr 2 (u16 target ‰: dimmer-mosfet-hw1.md:101, dimmer-mosfet.md:87; the other
//     modules send the DO mask with byte_nr 1)                                                 -> DIMMER;
//   - status record 0x04 RGBW (led-rgbw-din.md, led-rgbw-fm.md)                                -> LED_RGBW;
//   - status record 0x02 with byte_nr 14 (7 analog values, analog-din.md 2.4)                  -> ANALOG_IN_DIN;
//   - status record 0x0E DALI state (dali-master.md:64)                                        -> DALI_MASTER.
// DI/DO/voltage records alone are sent by several module types (IO8, IO_MODULE_FM, DIN_MINI, relays), so they infer
// nothing.  The first inferred family of an address stays (a hwType learned later wins over it).
//
// Value class, no heap (≈ 9 KB, placed in PSRAM by the owner).  One writer (the receive task); readers copy under the
// owner's lock.  Pure logic, tested in test/native/diag/test_tfbus_analysis.

#include <cstddef>
#include <cstdint>

#include "tfbus_events.h"

namespace diag_tfbus_analysis
{

// SN -> hwType pairs kept from SEEK replies (the captured bus has 24 modules).
constexpr std::size_t kSeenModules = 32;

// Module family inferred from the frames (see the file comment).
enum class Family : uint8_t
{
  Unknown = 0,
  SmartPanel,
  TouchPanel,
  RollerShutter,
  Dimmer,
  LedRgbw,
  AnalogIn,
  DaliMaster,
};

// Name of `f` ("SMART_PANEL", "TOUCH_PANEL", …); "" for Unknown and outside the enum.
const char *family_name(Family f);

// Module name of hwType `hw` as the SEEK replies of the captured bus and the controller's project tree show it (
// 0x03 SMART_PANEL, 0x18 LED_RGBW_DIN, 0x19 ANALOG_IN_DIN, 0x1A DIMMER_MOSFET_DIN, 0x1B TOUCH_PANEL_FM_8,
// 0x1C TOUCH_PANEL_FM_4, 0x1D LED_RGBW_FM, 0x1E IO_MODULE_DIN_8, 0x1F IO_MODULE_FM, 0x2A ROLLER_SH_DIN_3,
// 0x37 DIGITAL_INPUT_MINI_FM); "" for another value.
const char *hw_name(uint8_t hw);

// Family a module reply `rep` (`len` bytes) to request code `req_code` shows, Unknown when it shows none.
Family family_of_reply(uint8_t req_code, const uint8_t *rep, uint8_t len);

// Family an addressed request `req` (`len` bytes) shows (SmartPanel-only codes), Unknown otherwise.
Family family_of_request(const uint8_t *req, uint8_t len);

// What is known of one bus address.
struct ModuleInfo
{
  uint32_t sn = 0;
  bool sn_known = false;
  uint8_t hw = 0;                 // hwType from SEEK + SETLOCADDR; 0 = not learned
  Family family = Family::Unknown; // inferred family
  uint32_t polls = 0;             // requests addressed to it
  uint32_t replies = 0;           // valid first replies
  uint32_t missed = 0;            // MissingReply
  uint32_t retries = 0;           // Retry
  uint32_t errors = 0;            // other errors with its request as context
  uint64_t last_reply_us = 0;     // start of its last valid first reply (0 = none since reset(); a reply never starts
                                  // at time 0, it follows its request)
};

// Name of the module type of `m`: the hwType name (or "" for an unnamed hwType, see hw_name), else the family name,
// else "" (the page shows „nieznany typ”).
const char *type_name(const ModuleInfo &m);

// The table (see the file comment).
class ModuleTable
{
public:
  // Forgets every address and SN.
  void reset();

  // Zeroes the counts of every address and keeps what identifies the modules (SN, hwType, inferred family, the
  // SEEK SN table) and the time of the last reply: they describe the bus, not the capture (decision of 2026-10-24 on
  // the capture file reset).
  void reset_counts();

  // A master request: counts a poll for an addressed request, keeps the SN of a SETLOCADDR for its address (with the
  // hwType when a SEEK reply gave it), infers from SmartPanel-only codes.  A SETLOCADDR that gives an address another
  // SN than it had (a swapped module) also drops the hwType and family learned for the old one, unless the SEEK table
  // knows the new SN's hwType.
  void note_request(const uint8_t *req, uint8_t len);

  // The first valid reply `rep` to request `req`, starting at `t_us`: counts it and keeps its time, learns
  // SN -> hwType from a SEEK reply, infers the family.
  void note_reply(const uint8_t *req, uint8_t req_len, const uint8_t *rep, uint8_t rep_len, uint64_t t_us);

  // Address `addr` (1..254) gets serial `sn` and hwType `hw` (0 = unknown) of a map kept from an earlier run, and the
  // SEEK table the pair when `hw` is known, as if a SEEK reply and a SETLOCADDR had shown them; the family and counts
  // stay.  False (nothing changed) for an address outside 1..254.
  bool seed(uint8_t addr, uint32_t sn, uint8_t hw);

  // An error of kind `kind` whose context request is `req` (`len` bytes, 0 = none): counted for its address.
  void note_error(ErrorKind kind, const uint8_t *req, uint8_t len);

  // Address of request `req` (`len` bytes) when it is an addressed master request (1..254), else 0.
  static uint8_t request_address(const uint8_t *req, uint8_t len) { return address_of(req, len); }

  // Info of address `addr`.
  const ModuleInfo &at(uint8_t addr) const { return info_[addr]; }

  // True when address `addr` was seen (a request, an SN or a type).
  bool active(uint8_t addr) const;

  // The whole table (256 addresses) for a copy.
  const ModuleInfo *all() const { return info_; }

private:
  // Address of request `req` when it is addressed (1..254), else 0.
  static uint8_t address_of(const uint8_t *req, uint8_t len);
  // Remembers SN -> hwType of a SEEK reply.
  void learn_seek(const uint8_t *rep, uint8_t len);
  // Remembers SN -> hwType (updates a known SN, else adds it; the oldest slot is replaced when the table is full).
  void remember(uint32_t sn, uint8_t hw);
  // Gives address `addr` serial `sn` (a SETLOCADDR or a seed); a new SN drops the type of the old one.
  void assign(uint8_t addr, uint32_t sn);

  ModuleInfo info_[256];
  struct Seen
  {
    uint32_t sn;
    uint8_t hw;
  };
  Seen seen_[kSeenModules] = {};
  uint8_t seen_count_ = 0;
  uint8_t seen_next_ = 0; // slot replaced when the table is full
};

} // namespace diag_tfbus_analysis
