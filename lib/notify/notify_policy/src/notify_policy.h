#pragma once

// Policy of the fault notifier (sms-alerts.md §Policy, §Aggregation): a pure step from the active faults, the
// settings, the persisted state and the time to the messages to send, the new state, the queue shown on the page and
// the warnings. No I/O, no clock of its own. Also refund() of a message the channel never accepted and the test
// message. A product instantiates Policy<kConfig> with its constexpr Config: the number of windows, the recovery
// messages (one per notified fault once it is gone, under the policy of its severity) and the recipient rule are
// fixed there; with recovery off the recovery code is never referenced. The JSON forms (state file, message, queue)
// are fixed: a state file of an earlier build stays readable. Pure: any task.

#include <ArduinoJson.h>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "notify_catalog.h"
#include "notify_config.h"
#include "notify_settings.h"

namespace notify
{

// One active fault handed to the policy.
struct Fault
{
  std::string code;
  std::string source; // "" = none
  int64_t first_seen_ms = 0;
  bool held = false;     // state unknown (paused diagnostics): neither sent nor treated as cleared
  bool silenced = false; // silenced by the admin: active, but never sent and owes no recovery
};

// Last message of a fault: when, the first-seen time of the occurrence it reported, when the fault was seen gone and
// when its recovery message went (or was dropped); recovered_ms 0 = recovery owed.
struct Notified
{
  int64_t sent_ms = 0;
  int64_t first_seen_ms = 0;
  std::optional<int64_t> cleared_ms; // none while the fault is active
  int64_t recovered_ms = 0;
};

// A fault waiting for its message.
struct Pending
{
  std::string code;
  std::string source;
  Severity severity = Severity::Warning;
  int64_t first_seen_ms = 0;
  int64_t since_ms = 0;
};

// Persisted policy state; keys of `notified` and `pending` are `<code>|<source>`.
struct State
{
  std::string day;                 // local date YYYY-MM-DD of the counters, "" before the first step
  std::array<int64_t, 3> counts{}; // messages of that day by severity rank
  int64_t total = 0;               // messages of that day, all severities and tests
  std::map<std::string, Notified> notified;
  std::map<std::string, Pending> pending;
  std::array<std::optional<int64_t>, 3> gather{};          // start of the open gather window by rank
  std::array<std::optional<int64_t>, 3> recovery_gather{}; // the same for the recovery messages
};

// One fault of a message (the full list kept in the log).
struct MsgFault
{
  std::string code;
  std::string source;
  Severity severity = Severity::Warning;
  int64_t first_seen_ms = 0;
  int64_t since_ms = 0; // the time the message reports: first seen, for a recovery message seen gone
  std::string text;     // catalogue text
  // Alert only: the record this message replaced, none for a first message or a recovery message; refund() restores
  // it. The log does not keep it.
  std::optional<Notified> previous{};
};

// A message decided by the policy.
struct Message
{
  bool test = false;                     // the test message; `severity` is then meaningless
  bool recovery = false;                 // the recovery message of repaired faults
  Severity severity = Severity::Warning; // highest severity
  std::string recipient;
  std::string text;
  std::vector<MsgFault> faults;
  bool cap_reached = false; // the last message a daily cap allows
  int64_t sent_ms = 0;
  std::string day; // local date the message counts against
};

// Why a fault waits.
enum class Reason : uint8_t
{
  Gather,
  Hours,
  Repeat,
  Cap,
  Recipient,
  Path,
  Held,
};

// A waiting fault as the queue shows it.
struct QueueEntry
{
  std::string code;
  std::string source;
  Severity severity = Severity::Warning;
  Reason reason = Reason::Gather;
  std::optional<int64_t> due_ms; // unknown for cap, recipient, path, held and hours without a window
  bool recovery = false;         // the recovery message of a repaired fault waits (else the fault's message)
};

// Result of a step.
struct StepResult
{
  std::vector<Message> messages; // to send now, at most one alert and one recovery per severity
  State state;
  std::vector<QueueEntry> queue;
  std::vector<Severity> missing_recipient; // enabled severities without a recipient (only when one is required)
};

// Why a test message was refused.
enum class TestRefusal : uint8_t
{
  None,
  Recipient,
  Cap,
  NotConfigured, // empty prefix: the channel is not configured (refused by Service::send_test before the policy)
};

// Result of Policy::test().
struct TestResult
{
  std::optional<Message> message;
  State state;
  TestRefusal refusal = TestRefusal::None;
};

// Fault key `<code>|<source>`.
std::string fault_key(std::string_view code, std::string_view source);
// Severity of a code under the settings; Never when it is not sent (unknown, never, switched off, severity off). A
// code without a per-code change is switched off when its catalogue entry has default_enabled false.
Severity effective_severity(std::span<const CatalogEntry> catalogue, std::string_view code, const Settings &settings);
// Undoes a message the channel never accepted: its counters back while the day is the same; the faults of an alert
// get back the record this message replaced or, for a first message, lose their record, so the next step queues them
// again; those of a recovery message owe their recovery again.
State refund(State state, const Message &message);

// State from its persisted JSON: a damaged file keeps its valid parts.
State state_from_json(JsonVariantConst raw);
// Persisted JSON of a state.
void state_to_json(const State &state, JsonObject out);
// JSON of the faults of a message: [{code, source, severity, firstSeenMs, sinceMs, text}], plus `previous` (the record
// or null) on every item when `with_previous`; the log never has it.
void faults_to_json(const std::vector<MsgFault> &faults, JsonArray out, bool with_previous = false);
// The faults of a message from that JSON; entries without a known severity or texts are skipped; `sinceMs` missing is
// the first-seen time; `previous` missing or not a valid record reads as none.
std::vector<MsgFault> faults_from_json(JsonArrayConst json);
// JSON of a message: {severity, recovery, recipient, text, faults, capReached, sentMs, day}; the faults of an alert
// carry `previous`, so a refund from this JSON restores the replaced record.
void message_to_json(const Message &message, JsonObject out);
// The message of that JSON (the in-flight message of the state file); false when the severity is unknown, `faults` is
// no array or a text member is missing.
bool message_from_json(JsonVariantConst json, Message &out);
// JSON of the queue: [{code, source, severity, reason, dueMs, recovery}].
void queue_to_json(const std::vector<QueueEntry> &queue, JsonArray out);
// Name of a reason: gather, hours, repeat, cap, recipient, path, held.
const char *reason_name(Reason reason);
// Name of a message severity in JSON: critical, error, warning, or test.
const char *message_severity_name(const Message &message);

namespace detail
{

// The runtime view of a Config the step helpers use.
struct Context
{
  std::span<const CatalogEntry> catalogue;
  const Texts *texts;
  uint8_t windows;
  bool recovery;
  bool recipient_required;
};

// An active fault with its severity.
struct Active
{
  Fault fault;
  Severity severity = Severity::Warning;
};
using ActiveMap = std::map<std::string, Active>;

// Moves the counters to a new local day of the zone of `settings`.
void roll_day(State &state, int64_t now_ms, const Settings &settings);
// The active faults the settings send, by key.
ActiveMap active_faults(const std::vector<Fault> &faults, const Settings &settings, const Context &context);
// Follows the recovery each notified fault owes (recovery products only).
void track_recoveries(State &state, const ActiveMap &active, const Settings &settings, const Context &context,
                      int64_t now_ms, bool settled);
// Drops the last-message records the repeat interval no longer needs.
void prune_notified(State &state, const ActiveMap &active, const Settings &settings, const Context &context,
                    int64_t now_ms, bool settled);
// Updates the waiting list; returns the faults waiting for their repeat interval.
std::vector<QueueEntry> refresh_pending(State &state, const ActiveMap &active, const Settings &settings,
                                        int64_t now_ms);
// The faults waiting for their message that may be sent now (not held).
std::vector<Pending> waiting_faults(const State &state, const ActiveMap &active);
// The recoveries owed now (recovery products only).
std::vector<Pending> owed_recoveries(const State &state, const Settings &settings, const Context &context);
// One kind of message of one severity: opens or closes its gather window, queues its items or sends them.
void step_kind(Severity severity, bool recovery, const std::vector<Pending> &waiting, const Settings &settings,
               const Context &context, int64_t now_ms, bool ready, StepResult &result);
// Clears the queue state while the master switch is off.
void switched_off(State &state);
// Adds the held faults to the queue, sorts it and fills the recipient warning.
void finish(StepResult &result, const ActiveMap &active, const Settings &settings, const Context &context);
// The test message (see Policy::test).
TestResult test_message(const Settings &settings, State state, int64_t now_ms, const Context &context);

} // namespace detail

// The policy of one product configuration.
template <const Config &kConfig> struct Policy
{
  static_assert(valid(kConfig), "notify::Config invalid: windows 1-4, catalogue unique, texts <= 40, log >= 1, "
                                "faults 1-20, outbox 1-16, slug a-z0-9 1-20");

  // The runtime view of kConfig.
  static constexpr detail::Context context()
  {
    return { kConfig.catalogue, &kConfig.texts, kConfig.windows, kConfig.recovery, kConfig.recipient_required };
  }

  // One step: `ready` = the channel is up; `settled` = the diagnostics confirmed every issue since their start or
  // reset; while false a notified fault missing from `faults` is held (no clear time, no recovery, record kept).
  // `require_recipient` makes a recipient required for this step also when kConfig does not (a direct channel, whose
  // recipient is its name only while it is configured); the zteBridge order of Settings::contract requires one too
  // (recipient_needed).
  static StepResult step(const std::vector<Fault> &faults, const Settings &settings, State state, int64_t now_ms,
                         bool ready, bool settled, bool require_recipient = false)
  {
    detail::Context step_context = context();
    step_context.recipient_required = recipient_needed(kConfig, settings.contract) || require_recipient;
    StepResult result;
    result.state = std::move(state);
    detail::roll_day(result.state, now_ms, settings);
    const detail::ActiveMap active = detail::active_faults(faults, settings, step_context);
    if constexpr (kConfig.recovery)
    {
      detail::track_recoveries(result.state, active, settings, step_context, now_ms, settled);
    }
    detail::prune_notified(result.state, active, settings, step_context, now_ms, settled);
    if (!settings.enabled)
    {
      detail::switched_off(result.state);
    }
    else
    {
      result.queue = detail::refresh_pending(result.state, active, settings, now_ms);
      // The alert of a severity goes before its recovery message (faults first when a cap has room for one only).
      for (const Severity severity : kSeverities)
      {
        detail::step_kind(severity, false, detail::waiting_faults(result.state, active), settings, step_context, now_ms,
                          ready, result);
        if constexpr (kConfig.recovery)
        {
          detail::step_kind(severity, true, detail::owed_recoveries(result.state, settings, step_context), settings,
                            step_context, now_ms, ready, result);
        }
      }
    }
    detail::finish(result, active, settings, step_context);
    return result;
  }

  // See notify::refund.
  static State refund(State state, const Message &message)
  {
    return notify::refund(std::move(state), message);
  }

  // The test message the admin triggers, to Settings::recipient: ignores windows, gather and repeat, counts against
  // the global cap only; a recipient that is set (or required, recipient_needed) must be a recipient id.
  static TestResult test(const Settings &settings, State state, int64_t now_ms)
  {
    detail::Context test_context = context();
    test_context.recipient_required = recipient_needed(kConfig, settings.contract);
    return detail::test_message(settings, std::move(state), now_ms, test_context);
  }
};

} // namespace notify
