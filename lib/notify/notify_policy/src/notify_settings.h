#pragma once

// Settings values of the fault notifier (sms-alerts.md §Policy): per severity enabled, allowed-hours windows, gather
// window, repeat interval and daily cap; global switch, prefix, name, daily cap, length budget, the one recipient of
// every message, per-code changes and the zone. Values only: the JSON schema and the store are the product side's. The operator
// defaults of 2026-11-09 in defaults(). Pure: any task.

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

#include "notify_catalog.h"
#include "notify_config.h"
#include "notify_time.h"

namespace notify
{

// Recipient id of the receiver: a-z 0-9 _ -, at most 32 characters.
inline constexpr std::size_t kRecipientMax = 32;
// Ranges of sms-alerts.md §Policy.
inline constexpr uint32_t kGatherMaxS = 60 * 60;
inline constexpr uint32_t kRepeatMinS = 15 * 60;
inline constexpr uint32_t kRepeatMaxS = 7 * 24 * 60 * 60;
inline constexpr uint16_t kSeverityCapMax = 50;
inline constexpr uint16_t kGlobalCapMax = 100;
inline constexpr uint8_t kSegmentsMax = 5;

// Policy settings of one severity.
struct SeveritySettings
{
  bool enabled = true;
  std::array<Window, kWindowsMax> windows{}; // allowed hours, local time of Settings::zone; first window_count used
  uint8_t window_count = 0;                  // 0 = no open hours
  uint32_t gather_s = 0;                     // gather window, 0-3600
  uint32_t repeat_s = 0;                     // repeat interval, 0 = never, else 900-604800
  uint16_t daily_cap = 0;                    // messages per local day, 0-50
};

// A per-code change of the catalogue default.
struct CodeChange
{
  bool enabled = true;
  Severity severity = Severity::Warning;
};

// Every notifier setting.
struct Settings
{
  bool enabled = true;
  std::string prefix;
  std::string name;
  uint16_t daily_cap = 15;
  uint8_t segments = 1;
  std::string recipient;                      // recipient id of every message and the test, "" = not set
  std::array<SeveritySettings, 3> severities; // by rank
  std::map<std::string, CodeChange> codes;    // only the codes that differ from the catalogue
  Zone zone = default_zone();                 // the device's zone, filled by the product from its zone setting
  bool await_answer = false;                  // the receiver answers on the result topic (generic contract)
  Contract contract = Contract::Generic;      // MQTT contract (since 0.49.0), default Config::contract
};

// The defaults (op. 2026-11-09): critical 00:00-24:00, 60 s, 2 h, 10; error 07:00-22:00, 5 min, 8 h, 5; warning
// 08:00-20:00, 15 min, never, 3; global cap 15, one segment, no recipient; name, prefix and contract of `config`.
Settings defaults(const Config &config);
// `HH:MM-HH:MM` of a window.
std::string window_text(const Window &window);
// Parses one window text (`HH:MM-HH:MM`, en dash and spaces around it accepted, trimmed, end 24:00 allowed); false
// for an invalid or empty one, `out` then unchanged.
bool parse_window(std::string_view text, Window &out);
// Whether `text` (already trimmed and lower case) is a recipient id of 1-32 characters a-z 0-9 _ -.
bool is_recipient(std::string_view text);
// A recipient in its compared form: trimmed and lower-cased (also the Kelvin sign, which JavaScript lowers to `k`);
// a non-ASCII letter stays and fails is_recipient.
std::string recipient_form(std::string_view text);

// Decodes the code point at `pos` of UTF-8 text and moves `pos` past it; an invalid byte gives -1 and moves one byte
// (cast to uint32_t the -1 is above U+10FFFF, so core_text::is_js_blank never takes it for a blank).
int32_t next_code_point(std::string_view text, std::size_t &pos);

} // namespace notify
