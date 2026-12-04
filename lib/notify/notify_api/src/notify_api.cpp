// Web API of the fault notifier (notify_api.h): refusal texts, catalogue JSON, stored file state, request decisions,
// route access and the status body composition.

#include "notify_api.h"

#include <array>
#include <cstring>

namespace notify
{

namespace
{

// Refusal of a key the schema does not have.
constexpr const char *kUnknownField = "Nieznane pole ustawień powiadomień.";
// Refusal of the severities object by the product's windows per severity (index = windows - 1).
constexpr std::array<const char *, kWindowsMax> kSeverityTexts = {
  "Wagi: jedno okno GG:MM-GG:MM, zbieranie 0–60 min, powtórka 0 lub 15 min–7 dni, limit 0–50.",
  "Wagi: od 1 do 2 okien GG:MM-GG:MM, zbieranie 0–60 min, powtórka 0 lub 15 min–7 dni, limit 0–50.",
  "Wagi: od 1 do 3 okien GG:MM-GG:MM, zbieranie 0–60 min, powtórka 0 lub 15 min–7 dni, limit 0–50.",
  "Wagi: od 1 do 4 okien GG:MM-GG:MM, zbieranie 0–60 min, powtórka 0 lub 15 min–7 dni, limit 0–50.",
};
// The success message of a queued test without its text.
constexpr std::string_view kTestQueuedPrefix = "Wysłano powiadomienie: ";
// The field a refused test names (the recipient setting it is sent to).
constexpr const char *kRecipientField = "recipient";

} // namespace

// See notify_api.h.
const char *refusal_text(Field field, uint8_t windows)
{
  switch (field)
  {
    case Field::Enabled:
      return "Wysyłanie powiadomień: wybierz tak lub nie.";
    case Field::Prefix:
      return "Prefiks tematów: litery, cyfry, /, _ lub -, najwyżej 47 znaków.";
    case Field::Name:
      return "Nazwa w powiadomieniu: od 1 do 20 znaków.";
    case Field::DailyCap:
      return "Limit dzienny: liczba od 0 do 100.";
    case Field::Segments:
      return "Długość jak SMS: od 1 do 5 segmentów po 160 znaków.";
    case Field::Recipient:
      return kTestRefusedRecipient;
    case Field::Severities:
      return kSeverityTexts[windows >= 1 && windows <= kWindowsMax ? windows - 1 : 0];
    case Field::Codes:
      return "Wybór usterek: nieznany kod albo niedozwolona waga.";
    case Field::AwaitAnswer:
      return "Czekaj na odpowiedź odbiorcy: wybierz tak lub nie.";
    case Field::MqttFormat: // its text is ZteFormat::refusal, linked only into a private build (save_reply)
    case Field::None:
    case Field::Unknown:
      break;
  }
  return kUnknownField;
}

// See notify_api.h.
const char *key_of(Field field, const Keys &keys)
{
  switch (field)
  {
    case Field::Enabled:
      return keys.enabled;
    case Field::Prefix:
      return keys.prefix;
    case Field::Name:
      return keys.name;
    case Field::DailyCap:
      return keys.daily_cap;
    case Field::Segments:
      return keys.segments;
    case Field::Recipient:
      return keys.recipient;
    case Field::Severities:
      return keys.severities;
    case Field::Codes:
      return keys.codes;
    case Field::AwaitAnswer:
      return keys.await_answer;
    case Field::MqttFormat:
      return keys.mqtt_format;
    case Field::None:
    case Field::Unknown:
      break;
  }
  return nullptr;
}

// See notify_api.h.
void catalog_json(std::span<const CatalogEntry> catalogue, const Settings &settings, JsonArray out)
{
  for (const CatalogEntry &entry : catalogue)
  {
    const auto change = settings.codes.find(entry.code);
    const bool changed = change != settings.codes.end();
    JsonObject item = out.add<JsonObject>();
    item["code"] = entry.code;
    item["text"] = entry.text;
    item["source"] = entry.source;
    item["severity"] = severity_name(entry.severity);
    item["chosen"] = severity_name(changed ? change->second.severity : entry.severity);
    item["enabled"] = changed ? change->second.enabled : entry.default_enabled;
    item["defaultEnabled"] = entry.default_enabled;
    item["selectable"] = is_selectable(catalogue, entry.code);
  }
}

// See notify_api.h.
FileState file_state(bool exists, bool read_ok, bool json_object)
{
  if (!exists)
  {
    return FileState::Missing;
  }
  if (!read_ok)
  {
    return FileState::Unread;
  }
  return json_object ? FileState::Loaded : FileState::Damaged;
}

// See notify_api.h.
bool save_allowed(FileState state)
{
  return state != FileState::Unread;
}

// See notify_api.h.
TestReply test_reply_of(TestRefusal refusal)
{
  switch (refusal)
  {
    case TestRefusal::Recipient:
      return TestReply::RefusedRecipient;
    case TestRefusal::Cap:
      return TestReply::RefusedCap;
    case TestRefusal::NotConfigured:
      return TestReply::NotConfigured;
    case TestRefusal::None:
      break;
  }
  return TestReply::Queued;
}

// See notify_api.h.
RequestReply test_reply(TestReply reply, const Keys &keys)
{
  switch (reply)
  {
    case TestReply::Queued:
      return { 200, nullptr, nullptr };
    case TestReply::RefusedRecipient:
      return { 400, kTestRefusedRecipient, kRecipientField };
    case TestReply::RefusedCap:
      return { 400, kTestRefusedCap, kRecipientField };
    case TestReply::NotConfigured:
      return { 400, kNotConfiguredText, keys.prefix };
    case TestReply::NoClock:
      return { 409, kNoClockText, nullptr };
    case TestReply::Unavailable:
      break;
  }
  return { 503, kTestBusyText, nullptr };
}

// See notify_api.h.
std::string test_queued_text(std::string_view text)
{
  std::string answer(kTestQueuedPrefix);
  answer += text;
  return answer;
}

// See notify_api.h.
RequestReply save_reply(const SaveOutcome &outcome, uint8_t windows, const ZteFormat *zte)
{
  if (outcome.saved)
  {
    return { 200, outcome.pending ? kSavedPendingText : kSavedText, nullptr };
  }
  if (outcome.unread)
  {
    return { 503, kStoredNotReadText, nullptr };
  }
  if (outcome.busy)
  {
    return { 503, kBusyText, nullptr };
  }
  if (!outcome.patch.ok)
  {
    const char *text = outcome.refusal;
    if (text == nullptr)
    {
      const bool format = outcome.patch.kind == Field::MqttFormat && zte != nullptr;
      text = format ? zte->refusal : refusal_text(outcome.patch.kind, windows);
    }
    return { 400, text, outcome.patch.field };
  }
  return { 500, kNotStoredText, nullptr };
}

// See notify_api.h.
web_session::Access route_access(RouteKind kind)
{
  return kind == RouteKind::Status || kind == RouteKind::Catalog ? web_session::Access::OpenRead
                                                                 : web_session::Access::Session;
}

// See notify_api.h.
void page_json(const PageFacts &facts, JsonObject out)
{
  out["windows"] = facts.windows;
  out["budget"] = facts.budget_visible;
  out["recipientRequired"] = facts.recipient_required;
  out["logEntries"] = facts.log_entries;
  out["channels"] = facts.channels;
  const Keys &k = *facts.keys;
  JsonObject keys = out["keys"].to<JsonObject>();
  keys["enabled"] = k.enabled;
  keys["prefix"] = k.prefix;
  keys["name"] = k.name;
  keys["dailyCap"] = k.daily_cap;
  keys["segments"] = k.segments;
  keys["severities"] = k.severities;
  keys["codes"] = k.codes;
  keys["awaitAnswer"] = k.await_answer;
  keys["recipient"] = k.recipient;
  if (facts.zte != nullptr)
  {
    keys["mqttFormat"] = k.mqtt_format;
    JsonArray formats = out["mqttFormats"].to<JsonArray>();
    JsonArray generic = formats.add<JsonArray>();
    generic.add(detail::contract_name(Contract::Generic, *facts.zte));
    generic.add(facts.zte->generic_label);
    JsonArray zte = formats.add<JsonArray>();
    zte.add(facts.zte->name);
    zte.add(facts.zte->label);
    zte.add(facts.zte->topic_text);
  }
  const Routes &r = *facts.routes;
  JsonObject routes = out["routes"].to<JsonObject>();
  routes["status"] = r.status;
  routes["catalog"] = r.catalog;
  routes["settings"] = r.settings;
  routes["test"] = r.test;
  if (facts.channels && r.check != nullptr)
  {
    routes["check"] = r.check;
  }
}

// See notify_api.h.
std::string head_text(JsonObjectConst page, JsonObjectConst settings)
{
  std::string page_text;
  serializeJson(page, page_text);
  std::string settings_text;
  serializeJson(settings, settings_text);
  return "{\"page\":" + page_text + ",\"settings\":" + settings_text + ",";
}

// See notify_api.h.
std::string status_head(const Settings &settings, const PageFacts &facts)
{
  JsonDocument page;
  page_json(facts, page.to<JsonObject>());
  JsonDocument doc;
  detail::settings_to_json(settings, *facts.keys, facts.windows, facts.zte, doc.to<JsonObject>());
  return head_text(page.as<JsonObjectConst>(), doc.as<JsonObjectConst>());
}

// See notify_api.h.
std::size_t status_length(std::string_view head, std::string_view state)
{
  return state.empty() ? 0 : head.size() + state.size() - 1;
}

// See notify_api.h.
std::size_t compose_status(std::string_view head, std::string_view state, char *out, std::size_t capacity)
{
  if (head.empty() || state.size() < 2 || state.front() != '{' || state.back() != '}' ||
      capacity < status_length(head, state))
  {
    return 0;
  }
  // An empty state object would leave a trailing comma: the head's comma becomes the closing brace.
  if (state.size() == 2)
  {
    std::memcpy(out, head.data(), head.size() - 1);
    out[head.size() - 1] = '}';
    return head.size();
  }
  std::memcpy(out, head.data(), head.size());
  std::memcpy(out + head.size(), state.data() + 1, state.size() - 1);
  return head.size() + state.size() - 1;
}

} // namespace notify
