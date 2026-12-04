// MQTT transport of the fault notifier (notify_transport.h). The attempts follow send() of the Node transport: an
// attempt that got no broker acknowledgement or a `busy` answer is retried after kRetryDelayMs while attempts <=
// retries; every other end is final; without an awaited answer the acknowledgement ends it as sent.

#include "notify_transport.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <array>
#include <utility>

#include "notify_time.h"
#include "utf8.h"

namespace notify
{

namespace
{

// The generic notification: `<prefix>/notify`, the answer on `<prefix>/notify/result` only with await_answer
// (sms-alerts.md §Transport).
constexpr ContractSpec kGeneric = { "/notify", "/notify/result", false, true, &notify_payload };

// Answer errors that are configuration faults of the receiver or of these settings: no retry (sms-alerts.md
// §Transport; zteBridge answer codes).
constexpr std::array<std::string_view, 5> kConfigErrors = { "unknownRecipient", "sendDisabled", "invalidOrder",
                                                            "emptyText", "textTooLong" };
// Outcomes with their JSON names, in enum order.
constexpr std::array<const char *, 6> kOutcomeNames = { "sent", "configError", "notSent", "timeout", "busy", "noAck" };

// Text of an answer field, cut to kFieldMax UTF-16 units; "" for anything but text.
std::string field(JsonVariantConst value)
{
  if (!value.is<const char *>())
  {
    return std::string();
  }
  const std::string_view text = value.as<const char *>();
  return std::string(text.substr(0, core_text::utf16_cut(text, kFieldMax)));
}

// The kind of a message: test, recovery or fault.
const char *kind_name(const Message &message)
{
  if (message.test)
  {
    return "test";
  }
  return message.recovery ? "recovery" : "fault";
}

} // namespace

// See notify_transport.h.
std::string notify_payload(const PayloadInput &input)
{
  const Message &message = input.message;
  JsonDocument doc;
  doc["ref"] = input.ref;
  doc["name"] = input.name;
  doc["kind"] = kind_name(message);
  doc["severity"] = message.test ? "" : severity_name(message.severity);
  doc["to"] = message.recipient;
  doc["text"] = message.text;
  JsonArray faults = doc["faults"].to<JsonArray>();
  const std::size_t listed = message.test ? 0 : std::min<std::size_t>(message.faults.size(), input.faults_max);
  for (std::size_t index = 0; index < listed; ++index)
  {
    const MsgFault &fault = message.faults[index];
    JsonObject item = faults.add<JsonObject>();
    item["code"] = fault.code;
    item["severity"] = severity_name(fault.severity);
    item["text"] = fault.text;
    item["source"] = fault.source;
    item["since"] = static_cast<const char *>(utc_iso(fault.since_ms).text);
  }
  doc["more"] = message.test ? 0 : message.faults.size() - listed;
  doc["ts"] = static_cast<const char *>(utc_iso(input.wall_ms).text);
  std::string payload;
  serializeJson(doc, payload);
  return payload;
}

// See notify_transport.h.
const ContractSpec &contract_spec(Contract contract, const ZteFormat *zte)
{
  return contract == Contract::ZteOrder && zte != nullptr ? *zte->spec : kGeneric;
}

namespace
{

// A topic of `spec`: `level` under `prefix` for a prefixed contract, else `level` alone (a fixed topic).
std::string topic_of(const ContractSpec &spec, std::string_view prefix, const char *level)
{
  std::string topic;
  if (spec.prefixed)
  {
    topic = prefix;
  }
  topic += level;
  return topic;
}

} // namespace

// See notify_transport.h.
std::string send_topic(const ContractSpec &spec, std::string_view prefix)
{
  return topic_of(spec, prefix, spec.send_topic);
}

// See notify_transport.h.
std::string answer_topic(const ContractSpec &spec, std::string_view prefix)
{
  return topic_of(spec, prefix, spec.answer_topic);
}

// See notify_transport.h.
bool is_answer_topic(std::string_view topic, const ZteFormat *zte)
{
  if (zte != nullptr && topic == zte->spec->answer_topic)
  {
    return true;
  }
  return topic.ends_with(kGeneric.answer_topic);
}

// See notify_transport.h.
std::string make_ref(std::string_view slug, int64_t wall_ms, uint32_t n)
{
  std::string ref = std::string(slug) + "-" + std::to_string(wall_ms) + "-" + std::to_string(n);
  if (ref.size() > kRefMax)
  {
    ref.resize(kRefMax);
  }
  return ref;
}

// See notify_transport.h.
std::optional<Answer> parse_answer(std::string_view payload)
{
  JsonDocument body;
  if (deserializeJson(body, payload.data(), payload.size()) != DeserializationError::Ok ||
      !body["ref"].is<const char *>() || !body["ok"].is<bool>())
  {
    return std::nullopt;
  }
  Answer answer;
  answer.ref = body["ref"].as<const char *>();
  answer.ok = body["ok"].as<bool>();
  answer.error = field(body["error"]);
  answer.detail = field(body["detail"]);
  for (JsonVariantConst item : body["recipients"].as<JsonArrayConst>())
  {
    if (item.is<JsonObjectConst>())
    {
      answer.recipients.push_back(
          { field(item["id"]), field(item["channel"]), field(item["status"]), field(item["hint"]),
            field(item["detail"]) });
    }
  }
  return answer;
}

// See notify_transport.h.
Outcome answer_outcome(const Answer &answer)
{
  if (answer.error == "busy")
  {
    return Outcome::Busy;
  }
  if (std::find(kConfigErrors.begin(), kConfigErrors.end(), answer.error) != kConfigErrors.end())
  {
    return Outcome::ConfigError;
  }
  return answer.ok ? Outcome::Sent : Outcome::NotSent;
}

// See notify_transport.h.
const char *outcome_name(Outcome outcome)
{
  return kOutcomeNames[static_cast<std::size_t>(outcome)];
}

// See notify_transport.h.
Transport::Transport(std::string_view ref_slug, uint8_t faults_max) : ref_slug_(ref_slug), faults_max_(faults_max)
{
}

// See notify_transport.h.
void Transport::start(const ContractSpec &spec, const Message &message, std::string_view name, bool await_answer,
                      int retries)
{
  spec_ = &spec;
  phase_ = Phase::Publish;
  message_ = message;
  name_ = name;
  await_answer_ = await_answer || spec_->answer_always;
  ref_.clear();
  retries_ = retries;
  attempts_ = 0;
  acked_ = false;
  answer_.reset();
  retry_.reset();
}

// See notify_transport.h.
std::optional<SendResult> Transport::poll(int64_t mono_ms, int64_t wall_ms, bool connected, std::string_view prefix,
                                          Port &port)
{
  switch (phase_)
  {
    case Phase::Idle:
      return std::nullopt;
    case Phase::Publish:
      return publish(mono_ms, wall_ms, connected, prefix, port);
    case Phase::AwaitAck:
      return await_ack(mono_ms, port);
    case Phase::AwaitAnswer:
      return evaluate(mono_ms);
    case Phase::RetryWait:
      if (mono_ms >= deadline_)
      {
        phase_ = Phase::Publish;
        return publish(mono_ms, wall_ms, connected, prefix, port);
      }
      return std::nullopt;
  }
  return std::nullopt;
}

// See notify_transport.h.
std::optional<SendResult> Transport::publish(int64_t mono_ms, int64_t wall_ms, bool connected,
                                             std::string_view prefix, Port &port)
{
  ++attempts_;
  ++counter_;
  ref_ = make_ref(ref_slug_, wall_ms, counter_);
  answer_.reset();
  // Not connected: the publish is refused at once; no message may wait in the client's outbox and go out after a
  // retry has been sent (a doubled notification).
  if (connected)
  {
    const PayloadInput input{ ref_, name_, message_, wall_ms, faults_max_ };
    message_id_ = port.publish(send_topic(*spec_, prefix), spec_->payload(input));
  }
  else
  {
    message_id_ = -1;
  }
  if (message_id_ < 0)
  {
    return attempt_failed(Outcome::NoAck, mono_ms);
  }
  phase_ = Phase::AwaitAck;
  deadline_ = mono_ms + kAckTimeoutMs;
  return std::nullopt;
}

// See notify_transport.h.
std::optional<SendResult> Transport::await_ack(int64_t mono_ms, Port &port)
{
  // An answer before the PUBACK proves the broker took the message.
  if (answer_.has_value() || port.acked(message_id_))
  {
    acked_ = true;
    if (!await_answer_)
    {
      return finish(Outcome::Sent);
    }
    phase_ = Phase::AwaitAnswer;
    deadline_ = mono_ms + kAnswerTimeoutMs;
    return evaluate(mono_ms);
  }
  return mono_ms >= deadline_ ? attempt_failed(Outcome::NoAck, mono_ms) : std::nullopt;
}

// See notify_transport.h.
std::optional<SendResult> Transport::evaluate(int64_t mono_ms)
{
  if (!answer_.has_value())
  {
    return mono_ms >= deadline_ ? std::optional<SendResult>(finish(Outcome::Timeout)) : std::nullopt;
  }
  const Outcome outcome = answer_outcome(*answer_);
  return outcome == Outcome::Busy ? attempt_failed(outcome, mono_ms) : std::optional<SendResult>(finish(outcome));
}

// See notify_transport.h.
std::optional<SendResult> Transport::attempt_failed(Outcome outcome, int64_t mono_ms)
{
  if (attempts_ > retries_)
  {
    return finish(outcome);
  }
  retry_ = RetryNote{ ref_, outcome, {} };
  phase_ = Phase::RetryWait;
  deadline_ = mono_ms + kRetryDelayMs;
  return std::nullopt;
}

// See notify_transport.h.
SendResult Transport::finish(Outcome outcome)
{
  SendResult result;
  result.ref = ref_;
  result.outcome = outcome;
  result.acked = acked_;
  result.attempts = attempts_;
  if (outcome != Outcome::Timeout && answer_.has_value())
  {
    result.error = answer_->error;
    result.detail = answer_->detail;
    result.recipients = answer_->recipients;
    result.answered_ms = answered_ms_;
  }
  phase_ = Phase::Idle;
  answer_.reset();
  return result;
}

// See notify_transport.h.
void Transport::on_answer(const Answer &answer, int64_t wall_ms)
{
  if (await_answer_ && (phase_ == Phase::AwaitAck || phase_ == Phase::AwaitAnswer) && answer.ref == ref_)
  {
    answer_ = answer;
    answered_ms_ = wall_ms;
  }
}

// See notify_transport.h.
std::optional<Transport::RetryNote> Transport::take_retry()
{
  std::optional<RetryNote> note = std::move(retry_);
  retry_.reset();
  return note;
}

} // namespace notify
