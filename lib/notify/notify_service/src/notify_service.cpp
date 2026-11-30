// Service of the fault notifier (notify_service.h). The order of a step and of a delivery is that of the Node alerts
// service: follow the settings, step, log and queue every decided message, save on a change; a delivery sends the
// message through the transport, updates its log entry and the path state and refunds a message no attempt of which
// the broker acknowledged.

#include "notify_service.h"

#include <algorithm>
#include <utility>

#include "notify_service_json.h"

namespace notify
{

using detail::number_of;
using detail::optional_json;
using detail::recipients_json;
using detail::text_or;

namespace
{

// The refusal of a message queued on a channel no longer chosen (the HTTPS transport's configuration error code) and
// the channel name of an MQTT message in its recipient entry.
constexpr const char *kRecipientMissingError = "recipientMissing";
constexpr const char *kChannelChangedDetail = "channel changed";
constexpr std::string_view kMqttName = "mqtt";

// The path state of the state file and of the page body (without the connection fields).
void path_json(const std::optional<LastAnswer> &last, const std::optional<ConfigFault> &fault, bool silent,
               JsonObject out)
{
  if (last.has_value())
  {
    JsonObject item = out["lastAnswer"].to<JsonObject>();
    item["atMs"] = last->at_ms;
    item["outcome"] = last->outcome;
    item["error"] = last->error;
  }
  else
  {
    out["lastAnswer"] = nullptr;
  }
  if (fault.has_value())
  {
    JsonObject item = out["configFault"].to<JsonObject>();
    item["atMs"] = fault->at_ms;
    item["error"] = fault->error;
  }
  else
  {
    out["configFault"] = nullptr;
  }
  out["bridgeSilent"] = silent;
}

// Whether a message can be addressed: the master switch on, a severity enabled and the recipient set.
bool addressed(const Settings &settings)
{
  return settings.enabled && !settings.recipient.empty() &&
         std::any_of(settings.severities.begin(), settings.severities.end(),
                     [](const SeveritySettings &item) { return item.enabled; });
}

// The MQTT warnings of service_warnings: mqttOff or brokerDown, then bridgeSilent.
void mqtt_warnings(const Settings &settings, const WarningInput &input, JsonArray out)
{
  const bool relevant = !input.recipient_required || addressed(settings);
  if (relevant && !input.mqtt_enabled)
  {
    out.add<JsonObject>()["code"] = "mqttOff";
  }
  else if (relevant && !input.connected)
  {
    out.add<JsonObject>()["code"] = "brokerDown";
  }
  if (input.bridge_silent && (input.answer_always || settings.await_answer))
  {
    out.add<JsonObject>()["code"] = "bridgeSilent";
  }
}

} // namespace

// See notify_service.h.
void service_warnings(const Settings &settings, const WarningInput &input, JsonArray out)
{
  if (!settings.enabled)
  {
    return;
  }
  if (input.channel != nullptr)
  {
    input.channel->warnings(out);
  }
  else
  {
    if (settings.prefix.empty())
    {
      out.add<JsonObject>()["code"] = "notConfigured";
    }
    mqtt_warnings(settings, input, out);
  }
  if (input.config_fault.has_value())
  {
    JsonObject item = out.add<JsonObject>();
    item["code"] = "configFault";
    item["error"] = *input.config_fault;
  }
  if (!input.missing_recipient.empty())
  {
    JsonObject item = out.add<JsonObject>();
    item["code"] = "recipientMissing";
    JsonArray severities = item["severities"].to<JsonArray>();
    for (const Severity severity : input.missing_recipient)
    {
      severities.add(severity_name(severity));
    }
  }
}

namespace detail
{

// See notify_service.h.
std::string state_text(const State &state)
{
  JsonDocument doc;
  state_to_json(state, doc.to<JsonObject>());
  std::string text;
  serializeJson(doc, text);
  return text;
}

// See notify_service.h.
ServiceCore::ServiceCore(const ServiceContext &context)
    : context_(context), transport_(context.ref_slug, context.faults_max)
{
}

// See notify_service.h.
bool ServiceCore::load(JsonVariantConst file)
{
  if (!file["version"].is<int>() || file["version"].as<int>() != kStoreVersion)
  {
    return false;
  }
  state_ = state_from_json(file["state"]);
  log_ = log_from_json(file["log"].as<JsonArrayConst>(), context_.log_entries);
  const JsonVariantConst path = file["path"];
  const JsonVariantConst last = path["lastAnswer"];
  if (last.is<JsonObjectConst>())
  {
    last_answer_ = LastAnswer{ number_of(last["atMs"]).value_or(0), text_or(last["outcome"]), text_or(last["error"]) };
  }
  const JsonVariantConst fault = path["configFault"];
  if (fault.is<JsonObjectConst>())
  {
    config_fault_ = ConfigFault{ number_of(fault["atMs"]).value_or(0), text_or(fault["error"]) };
  }
  bridge_silent_ = path["bridgeSilent"].is<bool>() && path["bridgeSilent"].as<bool>();
  const std::vector<InFlight> in_flight =
      in_flight_from_json(file["inFlight"].as<JsonArrayConst>(), context_.log_entries);
  settle_in_flight(state_, log_, in_flight);
  settled_on_load_ = !in_flight.empty();
  return true;
}

// See notify_service.h.
void ServiceCore::save(JsonObject out) const
{
  out["version"] = kStoreVersion;
  state_to_json(state_, out["state"].to<JsonObject>());
  log_to_json(log_, out["log"].to<JsonArray>());
  path_json(last_answer_, config_fault_, bridge_silent_, out["path"].to<JsonObject>());
  // The messages whose delivery has not ended (the current one, then the queue), so a restart refunds them.
  JsonArray in_flight = out["inFlight"].to<JsonArray>();
  const auto add = [&in_flight](const Delivery &delivery)
  {
    JsonObject item = in_flight.add<JsonObject>();
    item["id"] = delivery.entry_id;
    message_to_json(delivery.message, item["sms"].to<JsonObject>());
  };
  if (current_.has_value())
  {
    add(*current_);
  }
  for (const Delivery &delivery : outbox_)
  {
    add(delivery);
  }
}

// See notify_service.h.
void ServiceCore::follow(const Settings &settings)
{
  settings_ = settings;
}

// See notify_service.h.
StepInput ServiceCore::route(const Settings &settings, ChannelHook *hook, int64_t mono_ms, bool mqtt_ready)
{
  StepInput input{ settings, mqtt_ready && !settings.prefix.empty(), false, false };
  ChannelHook *active = hook != nullptr && hook->active(settings) ? hook : nullptr;
  queue_channel_.reset();
  if (hook == nullptr)
  {
    return input;
  }
  queue_channel_ = active != nullptr ? active->name() : "";
  if (channel_seen_.has_value() && *channel_seen_ != *queue_channel_)
  {
    input.cleared = config_fault_.has_value();
    config_fault_.reset();
  }
  channel_seen_ = queue_channel_;
  if (active != nullptr)
  {
    input.settings.recipient = active->configured() ? active->name() : "";
    input.ready = active->ready(mono_ms);
    input.require_recipient = true;
  }
  return input;
}

// See notify_service.h.
State ServiceCore::take_state()
{
  return std::move(state_);
}

// See notify_service.h.
bool ServiceCore::stepped(StepResult result, const std::string &before)
{
  state_ = std::move(result.state);
  queue_ = std::move(result.queue);
  missing_recipient_ = std::move(result.missing_recipient);
  for (const Message &message : result.messages)
  {
    dispatch(message);
  }
  return !result.messages.empty() || state_text(state_) != before;
}

// See notify_service.h.
TestOutcome ServiceCore::tested(TestResult result)
{
  TestOutcome out;
  out.refusal = result.refusal;
  if (!result.message.has_value())
  {
    return out;
  }
  state_ = std::move(result.state);
  out.text = result.message->text;
  out.id = dispatch(*result.message);
  return out;
}

// See notify_service.h.
std::string ServiceCore::dispatch(const Message &message)
{
  ++sequence_;
  LogEntry entry;
  entry.id = std::to_string(message.sent_ms) + "-" + std::to_string(sequence_);
  entry.at_ms = message.sent_ms;
  entry.severity = message_severity_name(message);
  entry.recovery = message.recovery;
  entry.recipient = message.recipient;
  entry.text = message.text;
  entry.faults = message.faults;
  for (MsgFault &fault : entry.faults)
  {
    fault.previous.reset();
  }
  entry.channel = queue_channel_.value_or("");
  if (outbox_.size() >= context_.outbox)
  {
    entry.outcome = outcome_name(Outcome::NoAck);
    state_ = refund(std::move(state_), message);
  }
  else
  {
    outbox_.push_back({ message, entry.id, {}, queue_channel_ });
  }
  std::string id = entry.id;
  log_.insert(log_.begin(), std::move(entry));
  if (log_.size() > context_.log_entries)
  {
    log_.resize(context_.log_entries);
  }
  return id;
}

// See notify_service.h.
PumpResult ServiceCore::pump(int64_t mono_ms, int64_t wall_ms, bool connected, std::string_view prefix, Port &port,
                             ChannelHook *hook)
{
  PumpResult out;
  std::optional<SendResult> ended;
  if (hook != nullptr)
  {
    hook->pass(mono_ms, wall_ms);
  }
  if (!current_.has_value() && !outbox_.empty())
  {
    ended = start_next(mono_ms, wall_ms, hook);
  }
  if (!current_.has_value())
  {
    return out;
  }
  out.recipient = current_->message.recipient;
  out.channel = current_->channel;
  out.result = ended.has_value() ? ended : advance(mono_ms, wall_ms, connected, prefix, port, hook, out);
  if (out.result.has_value())
  {
    delivered(*current_, *out.result, wall_ms);
    current_.reset();
    out.save = true;
  }
  return out;
}

// See notify_service.h.
std::optional<SendResult> ServiceCore::start_next(int64_t mono_ms, int64_t wall_ms, ChannelHook *hook)
{
  current_ = std::move(outbox_.front());
  outbox_.pop_front();
  const bool active = hook != nullptr && hook->active(settings_);
  if (current_->queued.has_value() && *current_->queued != (active ? hook->name() : ""))
  {
    current_->channel = *current_->queued;
    current_->channel_changed = true;
    return refuse_channel_changed();
  }
  if (!active)
  {
    transport_.start(contract_spec(settings_.contract, context_.zte), current_->message, settings_.name,
                     settings_.await_answer);
    return std::nullopt;
  }
  current_->channel = hook->name();
  const std::string ref = make_ref(context_.ref_slug, wall_ms, ++hook_counter_);
  if (hook->start(current_->message, ref, mono_ms))
  {
    return std::nullopt;
  }
  SendResult failed;
  failed.ref = ref;
  return failed;
}

// See notify_service.h.
std::optional<SendResult> ServiceCore::advance(int64_t mono_ms, int64_t wall_ms, bool connected,
                                               std::string_view prefix, Port &port, ChannelHook *hook,
                                               PumpResult &out)
{
  if (current_->channel.empty())
  {
    std::optional<SendResult> result = transport_.poll(mono_ms, wall_ms, connected, prefix, port);
    out.retry = transport_.take_retry();
    return result;
  }
  if (hook == nullptr || !hook->active(settings_))
  {
    return SendResult{};
  }
  return hook->poll(mono_ms);
}

// See notify_service.h.
SendResult ServiceCore::refuse_channel_changed()
{
  SendResult result;
  result.outcome = Outcome::ConfigError;
  result.error = kRecipientMissingError;
  result.recipients.push_back({ current_->message.recipient,
                                current_->channel.empty() ? std::string(kMqttName) : current_->channel, "failed",
                                kRecipientMissingError, kChannelChangedDetail });
  return result;
}

// See notify_service.h.
void ServiceCore::delivered(const Delivery &delivery, const SendResult &result, int64_t wall_ms)
{
  if (LogEntry *item = entry(delivery.entry_id); item != nullptr)
  {
    item->outcome = outcome_name(result.outcome);
    item->ref = result.ref;
    item->error = result.error;
    item->recipients = result.recipients;
    item->answered_ms = result.answered_ms;
    item->channel = delivery.channel;
  }
  if (!delivery.channel_changed && delivery.channel.empty())
  {
    record_path(result);
  }
  else if (!delivery.channel_changed)
  {
    record_hook_path(result, wall_ms);
  }
  if (!result.acked)
  {
    state_ = refund(std::move(state_), delivery.message);
  }
}

// See notify_service.h.
void ServiceCore::record_path(const SendResult &result)
{
  if (result.outcome == Outcome::Timeout)
  {
    bridge_silent_ = true;
  }
  if (!result.answered_ms.has_value())
  {
    return;
  }
  bridge_silent_ = false;
  last_answer_ = LastAnswer{ *result.answered_ms, outcome_name(result.outcome), result.error };
  if (result.outcome == Outcome::ConfigError)
  {
    config_fault_ = ConfigFault{ *result.answered_ms, result.error };
  }
  else if (result.outcome == Outcome::Sent)
  {
    config_fault_.reset();
  }
}

// See notify_service.h.
void ServiceCore::record_hook_path(const SendResult &result, int64_t wall_ms)
{
  if (result.answered_ms.has_value())
  {
    last_answer_ = LastAnswer{ *result.answered_ms, outcome_name(result.outcome), result.error };
  }
  if (result.outcome == Outcome::ConfigError)
  {
    config_fault_ = ConfigFault{ result.answered_ms.value_or(wall_ms), result.error };
  }
  else if (result.outcome == Outcome::Sent)
  {
    config_fault_.reset();
  }
}

// See notify_service.h.
LogEntry *ServiceCore::entry(const std::string &id)
{
  for (LogEntry &item : log_)
  {
    if (item.id == id)
    {
      return &item;
    }
  }
  return nullptr;
}

// See notify_service.h.
void ServiceCore::on_answer(std::string_view payload, int64_t wall_ms)
{
  if (const std::optional<Answer> answer = parse_answer(payload); answer.has_value())
  {
    transport_.on_answer(*answer, wall_ms);
  }
}

// See notify_service.h.
void ServiceCore::warnings_json(const Settings &settings, bool mqtt_enabled, bool connected, JsonArray out,
                                ChannelHook *hook) const
{
  WarningInput input;
  input.mqtt_enabled = mqtt_enabled;
  input.connected = connected;
  input.bridge_silent = bridge_silent_;
  input.answer_always = contract_spec(settings.contract, context_.zte).answer_always;
  input.recipient_required = recipient_needed(context_.recipient_required, context_.zte, settings.contract);
  if (config_fault_.has_value())
  {
    input.config_fault = config_fault_->error;
  }
  input.missing_recipient = missing_recipient_;
  input.channel = hook != nullptr && hook->active(settings) ? hook : nullptr;
  service_warnings(settings, input, out);
}

// See notify_service.h.
std::size_t ServiceCore::warning_count(const Settings &settings, bool mqtt_enabled, bool connected,
                                       ChannelHook *hook) const
{
  JsonDocument doc;
  warnings_json(settings, mqtt_enabled, connected, doc.to<JsonArray>(), hook);
  return doc.size();
}

// See notify_service.h.
void ServiceCore::status_json(const Settings &settings, bool mqtt_enabled, bool connected, JsonObject out,
                              ChannelHook *hook) const
{
  JsonObject path = out["path"].to<JsonObject>();
  path["mqttEnabled"] = mqtt_enabled;
  path["connected"] = connected;
  path_json(last_answer_, config_fault_, bridge_silent_, path);
  if (hook != nullptr)
  {
    hook->path_json(path);
  }
  warnings_json(settings, mqtt_enabled, connected, out["warnings"].to<JsonArray>(), hook);
  JsonObject today = out["today"].to<JsonObject>();
  today["day"] = state_.day;
  for (const Severity severity : kSeverities)
  {
    today[severity_name(severity)] = state_.counts[rank(severity)];
  }
  today["total"] = state_.total;
  queue_to_json(queue_, out["queue"].to<JsonArray>());
  log_to_json(log_, out["log"].to<JsonArray>());
}

} // namespace detail

} // namespace notify
