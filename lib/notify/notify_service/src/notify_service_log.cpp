// Log and in-flight JSON of the fault notifier service (notify_service.h) and the small JSON helpers its files share
// (notify_service_json.h).

#include "notify_service.h"

#include <utility>

#include "notify_service_json.h"

namespace notify
{

namespace detail
{

// Text of a JSON value, or "".
std::string text_or(JsonVariantConst value)
{
  return value.is<const char *>() ? std::string(value.as<const char *>()) : std::string();
}

// A number of a JSON value, or nothing.
std::optional<int64_t> number_of(JsonVariantConst value)
{
  return value.is<double>() && !value.is<bool>() ? std::optional<int64_t>(value.as<int64_t>()) : std::nullopt;
}

// The JSON of the recipients of an answer.
void recipients_json(const std::vector<AnswerRecipient> &recipients, JsonArray out)
{
  for (const AnswerRecipient &item : recipients)
  {
    JsonObject entry = out.add<JsonObject>();
    entry["id"] = item.id;
    entry["channel"] = item.channel;
    entry["status"] = item.status;
    entry["hint"] = item.hint;
    entry["detail"] = item.detail;
  }
}

// Writes member `key`: the number, or null.
void optional_json(JsonObject out, const char *key, const std::optional<int64_t> &value)
{
  if (value.has_value())
  {
    out[key] = *value;
  }
  else
  {
    out[key] = nullptr;
  }
}

} // namespace detail

using detail::number_of;
using detail::optional_json;
using detail::recipients_json;
using detail::text_or;

namespace
{

// The channel names of MQTT entries in older files (absent = MQTT).
constexpr std::string_view kMqttChannel = "mqtt";
constexpr std::string_view kOldMqttChannel = "ztebridge";

// The recipients of a log entry's JSON.
std::vector<AnswerRecipient> recipients_from_json(JsonArrayConst json)
{
  std::vector<AnswerRecipient> out;
  for (JsonVariantConst item : json)
  {
    out.push_back({ text_or(item["id"]), text_or(item["channel"]), text_or(item["status"]), text_or(item["hint"]),
                    text_or(item["detail"]) });
  }
  return out;
}

// One log entry of its JSON object.
LogEntry entry_from_json(JsonVariantConst item)
{
  LogEntry entry;
  entry.id = text_or(item["id"]);
  entry.at_ms = number_of(item["atMs"]).value_or(0);
  entry.severity = text_or(item["severity"]);
  entry.recovery = item["recovery"].is<bool>() && item["recovery"].as<bool>();
  entry.recipient = text_or(item["recipient"]);
  entry.text = text_or(item["text"]);
  entry.faults = faults_from_json(item["faults"].as<JsonArrayConst>());
  entry.outcome = item["outcome"].is<const char *>() ? text_or(item["outcome"]) : "pending";
  entry.ref = text_or(item["ref"]);
  entry.error = text_or(item["error"]);
  entry.recipients = recipients_from_json(item["recipients"].as<JsonArrayConst>());
  entry.answered_ms = number_of(item["answeredMs"]);
  entry.channel = text_or(item["channel"]);
  if (entry.channel == kMqttChannel || entry.channel == kOldMqttChannel)
  {
    entry.channel.clear();
  }
  return entry;
}

} // namespace

// See notify_service.h.
std::vector<LogEntry> log_from_json(JsonArrayConst json, std::size_t limit)
{
  std::vector<LogEntry> log;
  for (JsonVariantConst item : json)
  {
    if (log.size() == limit)
    {
      break;
    }
    if (item.is<JsonObjectConst>())
    {
      log.push_back(entry_from_json(item));
    }
  }
  return log;
}

// See notify_service.h.
void log_to_json(const std::vector<LogEntry> &log, JsonArray out)
{
  for (const LogEntry &entry : log)
  {
    JsonObject item = out.add<JsonObject>();
    item["id"] = entry.id;
    item["atMs"] = entry.at_ms;
    item["severity"] = entry.severity;
    item["recovery"] = entry.recovery;
    item["recipient"] = entry.recipient;
    item["text"] = entry.text;
    faults_to_json(entry.faults, item["faults"].to<JsonArray>());
    item["outcome"] = entry.outcome;
    item["ref"] = entry.ref;
    item["error"] = entry.error;
    recipients_json(entry.recipients, item["recipients"].to<JsonArray>());
    optional_json(item, "answeredMs", entry.answered_ms);
    if (!entry.channel.empty())
    {
      item["channel"] = entry.channel;
    }
  }
}

// See notify_service.h.
std::vector<InFlight> in_flight_from_json(JsonArrayConst json, std::size_t limit)
{
  std::vector<InFlight> items;
  for (JsonVariantConst item : json)
  {
    if (items.size() == limit)
    {
      break;
    }
    InFlight entry;
    if (item["id"].is<const char *>() && message_from_json(item["sms"], entry.message))
    {
      entry.id = item["id"].as<const char *>();
      items.push_back(std::move(entry));
    }
  }
  return items;
}

// See notify_service.h.
void settle_in_flight(State &state, std::vector<LogEntry> &log, const std::vector<InFlight> &items)
{
  for (const InFlight &item : items)
  {
    state = refund(std::move(state), item.message);
    for (LogEntry &entry : log)
    {
      if (entry.id == item.id)
      {
        entry.outcome = outcome_name(Outcome::NoAck);
        entry.error.clear();
      }
    }
  }
}

} // namespace notify
