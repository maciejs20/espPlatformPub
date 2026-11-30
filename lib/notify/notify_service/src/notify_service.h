#pragma once

// Service of the fault notifier (sms-alerts.md), the MQTT part of the Node alerts service without its I/O: runs the
// policy, keeps the decided messages in a delivery queue sent one after another through the transport of the
// product's contract (notify_transport.h), refunds a message no attempt of which the broker acknowledged, keeps the log
// of the last N messages (full fault list, answer without phone numbers), the in-flight list and the path state (last
// answer, configuration fault, silent receiver), and writes the state file form `{version, state, log, path,
// inFlight}` and the state part of the page body. The notifier's own problems are warnings of the page, never a
// message. A product instantiates Service<kConfig>; the logic lives in the non-template detail::ServiceCore. One owner
// task; others read what it publishes.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "notify_config.h"
#include "notify_policy.h"
#include "notify_settings.h"
#include "notify_transport.h"

namespace notify
{

// Version of the state file (STORE_VERSION of the Node store).
inline constexpr int kStoreVersion = 1;

// One entry of the notification log.
struct LogEntry
{
  std::string id; // decision time and sequence, the page follows a test message by it
  int64_t at_ms = 0;
  std::string severity;  // critical, error, warning or test
  bool recovery = false; // the recovery message of repaired faults
  std::string recipient;
  std::string text;
  std::vector<MsgFault> faults;
  std::string outcome = "pending"; // pending, or an outcome name
  std::string ref;
  std::string error;
  std::vector<AnswerRecipient> recipients;
  std::optional<int64_t> answered_ms;
  std::string channel; // the channel the message left through; "" = MQTT, whose entries have no `channel` member
};

// A message logged as pending whose delivery has not ended: the id of its log entry and the message a refund needs.
struct InFlight
{
  std::string id;
  Message message;
};

// Last answer of the receiver.
struct LastAnswer
{
  int64_t at_ms = 0;
  std::string outcome;
  std::string error;
};

// Last configuration fault of the path.
struct ConfigFault
{
  int64_t at_ms = 0;
  std::string error;
};

// What the owner of the service should do after a pump.
struct PumpResult
{
  bool save = false;                         // the state file changed
  std::optional<SendResult> result;          // a message ended: log its result once
  std::string recipient;                     // the recipient id of the message that ended or is retried
  std::optional<Transport::RetryNote> retry; // an attempt is retried: log it
  std::string channel;                       // the channel of the message that ended ("" = MQTT)
};

// A direct channel beside MQTT (sms-alerts.md §Transport), supplied by the owner of the service: while active() it
// gets every message that starts instead of the MQTT transport, and its result is logged with `channel` = name().
// Called only from the owner task, inside pump().
class ChannelHook
{
public:
  virtual ~ChannelHook() = default;
  // Whether the channel takes messages under these settings.
  virtual bool active(const Settings &settings) = 0;
  // The channel name of the log entries (a-z, never "mqtt").
  virtual const char *name() = 0;
  // Starts a message with correlation id `ref`; false when it could not start (the message ends as noAck).
  virtual bool start(const Message &message, std::string_view ref, int64_t mono_ms) = 0;
  // Advances the running message; its result once, when it ends.
  virtual std::optional<SendResult> poll(int64_t mono_ms) = 0;
  // Called at the start of every pump with both clocks, a message running or not (a connection check advances here).
  virtual void pass(int64_t mono_ms, int64_t wall_ms)
  {
    static_cast<void>(mono_ms);
    static_cast<void>(wall_ms);
  }
  // Whether messages may go out now (configured and no backoff running); asked only while active.
  virtual bool ready(int64_t mono_ms)
  {
    static_cast<void>(mono_ms);
    return true;
  }
  // Whether the channel has its credentials: the policy then decides with the recipient = name() (the channel's own
  // number or user key stays in its store), else with none (wait reason and warning recipientMissing); a test message is refused without them.
  virtual bool configured()
  {
    return true;
  }
  // Adds the channel's members to the path object of the page body (asked whenever the hook is given).
  virtual void path_json(JsonObject path)
  {
    static_cast<void>(path);
  }
  // Adds the channel's warnings; they replace notConfigured and the MQTT warnings while the hook is active.
  virtual void warnings(JsonArray out)
  {
    static_cast<void>(out);
  }
};

// What a policy step decides with: the settings (recipient = an active hook's channel name), readiness, and whether a
// change of the active channel cleared the configuration fault.
struct StepInput
{
  Settings settings;
  bool ready = false;
  bool cleared = false;
  bool require_recipient = false; // an active hook: without the recipient every severity waits and is warned about
};

// What the warnings of the notifier are decided from.
struct WarningInput
{
  bool mqtt_enabled = false;               // MQTT switched on
  bool connected = false;                  // broker connected
  bool bridge_silent = false;              // the last message got no answer
  bool answer_always = false;              // the contract always awaits the answer
  bool recipient_required = false;         // a recipient is required (recipient_needed)
  std::optional<std::string> config_fault; // error of the last configuration fault
  std::vector<Severity> missing_recipient; // the policy warning recipientMissing, none when empty
  ChannelHook *channel = nullptr;          // an active direct channel: its warnings replace notConfigured and MQTT's
};

// Result of a test message request.
struct TestOutcome
{
  TestRefusal refusal = TestRefusal::None;
  std::string id;   // log entry id, followed by the page
  std::string text; // text of the test message
};

// The warnings (pure): none while the master switch is off; under an active channel hook its warnings, else
// `notConfigured` with an empty prefix; `mqttOff` or
// `brokerDown` (with a required recipient only when an enabled severity has one, else always); `bridgeSilent` only
// when the answer is awaited (always or Settings::await_answer); then `configFault` with its error, then
// `recipientMissing` with its severities.
void service_warnings(const Settings &settings, const WarningInput &input, JsonArray out);
// The in-flight messages of the state file: items with a text `id` and a message under `sms` (the key of the Node
// file form) that message_from_json reads, at most `limit`; none when `json` is no array.
std::vector<InFlight> in_flight_from_json(JsonArrayConst json, std::size_t limit);
// Settles the messages in flight at the last save (stop or crash with deliveries open): none is known to have left,
// so each is refunded and its log entry becomes `noAck` with error ''.
void settle_in_flight(State &state, std::vector<LogEntry> &log, const std::vector<InFlight> &items);
// Log entries of the state file, objects only, at most `limit`; a `channel` of mqtt (or the older ztebridge) reads as
// "".
std::vector<LogEntry> log_from_json(JsonArrayConst json, std::size_t limit);
// The JSON of the log; `channel` only when not "".
void log_to_json(const std::vector<LogEntry> &log, JsonArray out);

namespace detail
{

// The runtime view of a Config the service core uses.
struct ServiceContext
{
  std::string_view ref_slug;
  uint8_t faults_max;
  uint8_t outbox;
  uint16_t log_entries;
  bool recipient_required;
  const ZteFormat *zte; // Config::zte: the zteBridge order spec, nullptr = generic contract only
};

// The service logic shared by every configuration.
class ServiceCore
{
public:
  explicit ServiceCore(const ServiceContext &context);
  // See Service::load.
  bool load(JsonVariantConst file);
  // Whether the last load() settled any in-flight message.
  bool settled_on_load() const
  {
    return settled_on_load_;
  }
  // See Service::save.
  void save(JsonObject out) const;
  // Keeps the settings the deliveries read (name, await_answer).
  void follow(const Settings &settings);
  // The settings, readiness and queue channel of a step or test (see Service::step); `hook` nullptr = MQTT only and no
  // channel check of queued messages. A change of the active channel clears the configuration fault (`cleared`).
  StepInput route(const Settings &settings, ChannelHook *hook, int64_t mono_ms, bool mqtt_ready);
  // The policy state, moved out for a step or copied for a test.
  State take_state();
  const State &state() const
  {
    return state_;
  }
  // Takes a step result: state, queue, warnings; logs and queues every message. `before` = the state text before the
  // step; true when the state file should be written.
  bool stepped(StepResult result, const std::string &before);
  // Takes a test result; see Service::send_test.
  TestOutcome tested(TestResult result);
  // See Service::pump.
  PumpResult pump(int64_t mono_ms, int64_t wall_ms, bool connected, std::string_view prefix, Port &port,
                  ChannelHook *hook);
  // See Service::on_answer.
  void on_answer(std::string_view payload, int64_t wall_ms);
  // See Service::status_json.
  void status_json(const Settings &settings, bool mqtt_enabled, bool connected, JsonObject out,
                   ChannelHook *hook) const;
  // See Service::warning_count.
  std::size_t warning_count(const Settings &settings, bool mqtt_enabled, bool connected, ChannelHook *hook) const;

private:
  // A queued message and the id of its log entry.
  struct Delivery
  {
    Message message;
    std::string entry_id;
    std::string channel; // the hook's name once started through it; "" = MQTT
    std::optional<std::string> queued; // the channel chosen when it was decided ("" = MQTT); none: not followed
    bool channel_changed = false;      // refused: its queued channel is no longer the chosen one
  };

  // Refuses the current message whose queued channel is no longer the chosen one: configError `recipientMissing`,
  // refunded, no configuration fault (its faults wait for the new channel).
  SendResult refuse_channel_changed();
  // Path state after a result of a hook's message: last answer, configuration fault (at `wall_ms` without an answer).
  void record_hook_path(const SendResult &result, int64_t wall_ms);
  // Starts the next queued message through the active hook or the transport; a hook that cannot start it ends it.
  std::optional<SendResult> start_next(int64_t mono_ms, int64_t wall_ms, ChannelHook *hook);
  // Advances the current message on its channel; a hook message whose hook went away or turned inactive ends as noAck.
  std::optional<SendResult> advance(int64_t mono_ms, int64_t wall_ms, bool connected, std::string_view prefix,
                                    Port &port, ChannelHook *hook, PumpResult &out);

  // Logs a message as pending and queues it; returns its log entry id. A full queue gives the message back (refund)
  // and logs it as noAck.
  std::string dispatch(const Message &message);
  // Records the result of a delivery: log entry, path state, refund when no attempt was acknowledged.
  void delivered(const Delivery &delivery, const SendResult &result, int64_t wall_ms);
  // Path state after a result: last answer, configuration fault, silent receiver.
  void record_path(const SendResult &result);
  // Writes the warnings.
  void warnings_json(const Settings &settings, bool mqtt_enabled, bool connected, JsonArray out,
                     ChannelHook *hook) const;
  // The log entry of an id, nullptr when it left the log.
  LogEntry *entry(const std::string &id);

  ServiceContext context_;
  State state_;
  std::vector<LogEntry> log_;
  std::optional<LastAnswer> last_answer_;
  std::optional<ConfigFault> config_fault_;
  bool bridge_silent_ = false;
  Settings settings_;
  std::vector<QueueEntry> queue_;
  std::vector<Severity> missing_recipient_;
  std::deque<Delivery> outbox_;
  std::optional<Delivery> current_;
  Transport transport_;
  uint32_t sequence_ = 0;
  uint32_t hook_counter_ = 0; // ref counter of the hook's messages
  std::optional<std::string> queue_channel_; // channel of the messages a step decides; none without a hook
  std::optional<std::string> channel_seen_;  // the active channel of the last routed step
  bool settled_on_load_ = false;
};

// The state as JSON text, to see whether a step changed it.
std::string state_text(const State &state);

} // namespace detail

// The service of one product configuration.
template <const Config &kConfig> class Service
{
public:
  // Takes the content of the state file; false (nothing taken) when it is not of kStoreVersion, so the owner keeps a
  // copy of the damaged file and starts empty. The messages still in flight at the last save are settled
  // (settle_in_flight); settled_on_load() then says the owner should save at once.
  bool load(JsonVariantConst file)
  {
    return core_.load(file);
  }
  // Whether the last load() settled any in-flight message.
  bool settled_on_load() const
  {
    return core_.settled_on_load();
  }
  // Writes the state file form `{version, state, log, path, inFlight}`.
  void save(JsonObject out) const
  {
    core_.save(out);
  }
  // One policy step (fault change, settings change, tick) at epoch `now_ms`; `mono_ms` is the monotonic time of a
  // channel's backoff; `ready` = MQTT on and connected; an empty prefix is never ready (channel not configured).
  // `settled` as Policy::step. Under an active `hook` the policy decides with the recipient = its name when
  // configured, else none, ready = the hook's ready(); the messages are queued on the active channel and one
  // whose channel is no longer chosen when it starts is refused. True when the state file should be written.
  bool step(const std::vector<Fault> &faults, const Settings &settings, int64_t now_ms, int64_t mono_ms, bool ready,
            bool settled = true, ChannelHook *hook = nullptr)
  {
    core_.follow(settings);
    StepInput input = core_.route(settings, hook, mono_ms, ready);
    const std::string before = detail::state_text(core_.state());
    const bool stepped = core_.stepped(
        Policy<kConfig>::step(faults, input.settings, core_.take_state(), now_ms, input.ready, settled,
                              input.require_recipient),
        before);
    return stepped || input.cleared;
  }
  // Sends the queued messages one after another; call every pass. `connected`, `prefix` and `port` are the MQTT side;
  // `hook` a direct channel (nullptr = MQTT only), which takes every message that starts while it is active.
  PumpResult pump(int64_t mono_ms, int64_t wall_ms, bool connected, std::string_view prefix, Port &port,
                  ChannelHook *hook = nullptr)
  {
    return core_.pump(mono_ms, wall_ms, connected, prefix, port, hook);
  }
  // An MQTT message of the answer topic (answer_topic()).
  void on_answer(std::string_view payload, int64_t wall_ms)
  {
    core_.on_answer(payload, wall_ms);
  }
  // The test message the admin asked for (ignores windows, gather, repeat and a backoff, counts against the global
  // cap) to Settings::recipient; an empty prefix is refused as NotConfigured before the policy runs. Under an active
  // `hook` the prefix is not asked, the hook's name is the recipient and an unconfigured hook refuses it as Recipient.
  TestOutcome send_test(const Settings &settings, int64_t now_ms, ChannelHook *hook = nullptr)
  {
    const bool active = hook != nullptr && hook->active(settings);
    if (!active && settings.prefix.empty())
    {
      return { TestRefusal::NotConfigured, {}, {} };
    }
    if (active && !hook->configured())
    {
      return { TestRefusal::Recipient, {}, {} };
    }
    core_.follow(settings);
    const StepInput input = core_.route(settings, hook, 0, true);
    return core_.tested(Policy<kConfig>::test(input.settings, core_.state(), now_ms));
  }
  // The state part of the page body: {path, warnings, today, queue, log}; the settings are the product side's. A
  // given `hook` adds its path members; an active one its warnings instead of notConfigured and the MQTT ones.
  void status_json(const Settings &settings, bool mqtt_enabled, bool connected, JsonObject out,
                   ChannelHook *hook = nullptr) const
  {
    core_.status_json(settings, mqtt_enabled, connected, out, hook);
  }
  // Number of warnings, the badge of the navigation link.
  std::size_t warning_count(const Settings &settings, bool mqtt_enabled, bool connected,
                            ChannelHook *hook = nullptr) const
  {
    return core_.warning_count(settings, mqtt_enabled, connected, hook);
  }
private:
  static constexpr detail::ServiceContext kContext = { kConfig.ref_slug,
                                                       kConfig.faults_max,  kConfig.outbox,
                                                       kConfig.log_entries, kConfig.recipient_required,
                                                       kConfig.zte };
  detail::ServiceCore core_{ kContext };
};

} // namespace notify
