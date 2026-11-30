// Policy of the fault notifier (notify_policy.h). The order of the rules is fixed: normalize and roll the day,
// selection, the recoveries the records owe, master switch, due faults, per severity (highest first) the wait reasons
// and the message with its piggyback, then the recovery message of that severity the same way, then the queue sorted
// by severity and key.

#include "notify_policy.h"

#include <algorithm>
#include <iterator>
#include <span>
#include <utility>

#include "notify_text.h"
#include "notify_time.h"

namespace notify
{

namespace
{

constexpr int64_t kSecondMs = 1000;

using detail::Active;
using detail::ActiveMap;
using detail::Context;

// The code part of a fault key.
std::string_view key_code(std::string_view key)
{
  return key.substr(0, key.find('|'));
}

// The source part of a fault key.
std::string_view key_source(std::string_view key)
{
  return key.substr(key.find('|') + 1);
}

// A finite number of a JSON value, or the fallback.
int64_t number_or(JsonVariantConst value, int64_t fallback)
{
  return value.is<double>() && !value.is<bool>() ? value.as<int64_t>() : fallback;
}

// A number of a JSON value, or none.
std::optional<int64_t> optional_number(JsonVariantConst value)
{
  return value.is<double>() && !value.is<bool>() ? std::optional<int64_t>(value.as<int64_t>()) : std::nullopt;
}

// The allowed-hours windows of a severity in use: the first window_count, at most the product's number.
std::span<const Window> windows_of(const SeveritySettings &config, const Context &context)
{
  return { config.windows.data(), std::min<std::size_t>(config.window_count, context.windows) };
}

// Repeat interval of a severity in ms.
int64_t repeat_ms(const Settings &settings, Severity severity)
{
  return static_cast<int64_t>(settings.severities[rank(severity)].repeat_s) * kSecondMs;
}

// Whether an active fault is due for a message: never notified, a new occurrence with "never", or its interval passed.
// With "never" a record still open (no recovery recorded) keeps the occurrence when its first-seen time changed (the
// diagnostics re-raise open issues after a restart, import or reset): it adopts the new time instead of a message.
bool is_due(Notified *record, const Fault &fault, int64_t repeat, int64_t now_ms)
{
  if (record == nullptr)
  {
    return true;
  }
  if (repeat == 0)
  {
    if (record->first_seen_ms == fault.first_seen_ms)
    {
      return false;
    }
    if (record->recovered_ms != 0)
    {
      return true;
    }
    record->first_seen_ms = fault.first_seen_ms;
    return false;
  }
  return now_ms - record->sent_ms >= repeat;
}

// Why the faults (or recoveries) of a severity wait, or nothing when their message may go now; `gather_start` = start
// of their open gather window. A missing recipient holds them only where the product requires one.
std::optional<std::pair<Reason, std::optional<int64_t>>> wait_reason(Severity severity, int64_t gather_start,
                                                                     const State &state, const Settings &settings,
                                                                     const Context &context, int64_t now_ms,
                                                                     bool ready)
{
  const SeveritySettings &config = settings.severities[rank(severity)];
  const int64_t gather_end = gather_start + config.gather_s * kSecondMs;
  if (context.recipient_required && settings.recipient.empty())
  {
    return std::make_pair(Reason::Recipient, std::nullopt);
  }
  if (now_ms < gather_end)
  {
    return std::make_pair(Reason::Gather, std::optional<int64_t>(gather_end));
  }
  const std::span<const Window> windows = windows_of(config, context);
  if (!in_any(windows, local_parts(now_ms, settings.zone).minutes))
  {
    return std::make_pair(Reason::Hours, next_any_start(windows, now_ms, settings.zone));
  }
  if (state.counts[rank(severity)] >= config.daily_cap || state.total >= settings.daily_cap)
  {
    return std::make_pair(Reason::Cap, std::nullopt);
  }
  if (!ready)
  {
    return std::make_pair(Reason::Path, std::nullopt);
  }
  return std::nullopt;
}

// Faults of a message: its own plus the lower ones whose hours are open (piggyback; one recipient for all), ordered
// by severity, then first seen, then key.
std::vector<Pending> message_faults(Severity severity, const std::vector<Pending> &own,
                                    const std::vector<Pending> &waiting, const Settings &settings,
                                    const Context &context, int64_t now_ms)
{
  const int minutes = local_parts(now_ms, settings.zone).minutes;
  std::vector<Pending> faults = own;
  for (const Pending &item : waiting)
  {
    const SeveritySettings &config = settings.severities[rank(item.severity)];
    if (rank(item.severity) > rank(severity) && in_any(windows_of(config, context), minutes))
    {
      faults.push_back(item);
    }
  }
  std::sort(faults.begin(), faults.end(), [](const Pending &a, const Pending &b) {
    if (a.severity != b.severity)
    {
      return rank(a.severity) < rank(b.severity);
    }
    if (a.first_seen_ms != b.first_seen_ms)
    {
      return a.first_seen_ms < b.first_seen_ms;
    }
    return fault_key(a.code, a.source) < fault_key(b.code, b.source);
  });
  return faults;
}

// Builds one message and records it: counters (its severity's cap and the global one), and for an alert the last
// message per fault (a new announcement owes a recovery where the product sends them; the replaced record goes into
// the item's `previous`) and the waiting list, for a recovery message the time its recovery went. A recovery item's
// since_ms is the time the fault was seen gone, shown in the text.
Message send_message(Severity severity, const std::vector<Pending> &faults, bool recovery, State &state,
                     const Settings &settings, const Context &context, int64_t now_ms)
{
  const SeveritySettings &config = settings.severities[rank(severity)];
  Message message;
  message.severity = severity;
  message.recovery = recovery;
  message.recipient = settings.recipient;
  message.cap_reached =
      state.counts[rank(severity)] + 1 >= config.daily_cap || state.total + 1 >= settings.daily_cap;
  std::vector<TextItem> items;
  for (const Pending &item : faults)
  {
    const char *text = find(context.catalogue, item.code)->text;
    const int64_t at_ms = recovery ? item.since_ms : item.first_seen_ms;
    items.push_back({ local_parts(at_ms, settings.zone).hhmm, text, item.source });
    const auto replaced = state.notified.find(fault_key(item.code, item.source));
    std::optional<Notified> previous;
    if (!recovery && replaced != state.notified.end())
    {
      previous = replaced->second;
    }
    message.faults.push_back({ item.code, item.source, item.severity, item.first_seen_ms,
                               recovery ? item.since_ms : item.first_seen_ms, text, previous });
  }
  message.text = compose_alert(settings.name, severity, items, settings.segments, message.cap_reached, recovery,
                               *context.texts);
  state.counts[rank(severity)] += 1;
  state.total += 1;
  for (const Pending &item : faults)
  {
    const std::string key = fault_key(item.code, item.source);
    if (recovery)
    {
      state.notified[key].recovered_ms = now_ms;
    }
    else
    {
      state.notified[key] = { now_ms, item.first_seen_ms, std::nullopt, context.recovery ? 0 : now_ms };
      state.pending.erase(key);
    }
  }
  message.sent_ms = now_ms;
  message.day = state.day;
  return message;
}

// Whether a waiting fault is held now.
bool is_held(const ActiveMap &active, const std::string &key)
{
  const auto found = active.find(key);
  return found != active.end() && found->second.fault.held;
}

// Writes member `key` of `out`: the value, or null.
void write_optional(JsonObject out, const char *key, const std::optional<int64_t> &value)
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

// Writes a last-message record as the state file holds it: {sentMs, firstSeenMs, clearedMs, recoveredMs}.
void notified_to_json(const Notified &record, JsonObject out)
{
  out["sentMs"] = record.sent_ms;
  out["firstSeenMs"] = record.first_seen_ms;
  write_optional(out, "clearedMs", record.cleared_ms);
  out["recoveredMs"] = record.recovered_ms;
}

// A last-message record from that JSON; none without a numeric sentMs. A record without recoveredMs (written before
// recovery messages existed) owes none: no late recovery after an update.
std::optional<Notified> notified_from_json(JsonVariantConst raw)
{
  const JsonVariantConst sent = raw["sentMs"];
  if (!sent.is<double>() || sent.is<bool>())
  {
    return std::nullopt;
  }
  return Notified{ sent.as<int64_t>(), number_or(raw["firstSeenMs"], 0), optional_number(raw["clearedMs"]),
                   number_or(raw["recoveredMs"], sent.as<int64_t>()) };
}

// The warnings of the settings: without the recipient every enabled severity sends nothing (one warning naming them).
std::vector<Severity> missing_recipients(const Settings &settings)
{
  std::vector<Severity> missing;
  if (!settings.enabled || !settings.recipient.empty())
  {
    return missing;
  }
  for (const Severity severity : kSeverities)
  {
    if (settings.severities[rank(severity)].enabled)
    {
      missing.push_back(severity);
    }
  }
  return missing;
}

} // namespace

namespace detail
{

// Moves the counters to a new local day of the zone of `settings`.
void roll_day(State &state, int64_t now_ms, const Settings &settings)
{
  const std::string day = local_parts(now_ms, settings.zone).date;
  if (state.day == day)
  {
    return;
  }
  state.day = day;
  state.counts = {};
  state.total = 0;
}

// The active faults the settings send, by key.
ActiveMap active_faults(const std::vector<Fault> &faults, const Settings &settings, const Context &context)
{
  ActiveMap active;
  for (const Fault &fault : faults)
  {
    const Severity severity = effective_severity(context.catalogue, fault.code, settings);
    if (severity != Severity::Never)
    {
      active[fault_key(fault.code, fault.source)] = { fault, severity };
    }
  }
  return active;
}

// Follows the recovery each announced fault owes: a fault active again (also held) is not repaired,
// one seen gone for the first time gets its clear time; an owed recovery is dropped when the code or its severity is
// switched off, the master switch is off or the fault is silenced. While the diagnostics are not settled a
// missing fault is held: not confirmed gone, so no clear time.
void track_recoveries(State &state, const ActiveMap &active, const Settings &settings, const Context &context,
                      int64_t now_ms, bool settled)
{
  for (auto &[key, record] : state.notified)
  {
    const auto found = active.find(key);
    if (record.recovered_ms != 0 || (found == active.end() && !settled))
    {
      continue;
    }
    if (found != active.end())
    {
      record.recovered_ms = found->second.fault.silenced ? now_ms : 0;
      record.cleared_ms.reset();
    }
    else if (!settings.enabled || effective_severity(context.catalogue, key_code(key), settings) == Severity::Never)
    {
      record.recovered_ms = now_ms;
    }
    else if (!record.cleared_ms.has_value())
    {
      record.cleared_ms = now_ms;
    }
  }
}

// Drops the last-message records the repeat interval no longer needs: a fault that is gone is kept until its interval
// has passed (flapping), with "never" only while it is active; a record whose recovery is owed stays until it went;
// every record stays while the diagnostics are not settled.
void prune_notified(State &state, const ActiveMap &active, const Settings &settings, const Context &context,
                    int64_t now_ms, bool settled)
{
  if (!settled)
  {
    return;
  }
  for (auto it = state.notified.begin(); it != state.notified.end();)
  {
    const Severity severity = effective_severity(context.catalogue, key_code(it->first), settings);
    const int64_t repeat = severity != Severity::Never ? repeat_ms(settings, severity) : 0;
    const bool drop = active.count(it->first) == 0 && it->second.recovered_ms != 0 &&
                      (repeat == 0 || now_ms - it->second.sent_ms >= repeat);
    it = drop ? state.notified.erase(it) : std::next(it);
  }
}

// Updates the waiting list from the active faults; returns the faults waiting for their repeat interval.
std::vector<QueueEntry> refresh_pending(State &state, const ActiveMap &active, const Settings &settings,
                                        int64_t now_ms)
{
  for (auto it = state.pending.begin(); it != state.pending.end();)
  {
    // A fault gone, switched off or silenced before its message went out is dropped; a held one keeps waiting.
    const auto found = active.find(it->first);
    it = found == active.end() || found->second.fault.silenced ? state.pending.erase(it) : std::next(it);
  }
  std::vector<QueueEntry> repeats;
  for (const auto &[key, item] : active)
  {
    if (item.fault.held || item.fault.silenced)
    {
      continue;
    }
    const int64_t repeat = repeat_ms(settings, item.severity);
    const auto found = state.notified.find(key);
    Notified *record = found != state.notified.end() ? &found->second : nullptr;
    if (is_due(record, item.fault, repeat, now_ms))
    {
      const auto waiting = state.pending.find(key);
      const int64_t since = waiting != state.pending.end() ? waiting->second.since_ms : now_ms;
      state.pending[key] = { item.fault.code, item.fault.source, item.severity, item.fault.first_seen_ms, since };
    }
    else if (record != nullptr && repeat > 0)
    {
      repeats.push_back(
          { item.fault.code, item.fault.source, item.severity, Reason::Repeat, record->sent_ms + repeat, false });
    }
  }
  return repeats;
}

// The faults waiting for their message that may be sent now (not held).
std::vector<Pending> waiting_faults(const State &state, const ActiveMap &active)
{
  std::vector<Pending> waiting;
  for (const auto &[key, item] : state.pending)
  {
    if (!is_held(active, key))
    {
      waiting.push_back(item);
    }
  }
  return waiting;
}

// The recoveries owed now: every announced fault seen gone whose recovery has not gone, with since_ms
// the time it was seen gone and the severity of its code now.
std::vector<Pending> owed_recoveries(const State &state, const Settings &settings, const Context &context)
{
  std::vector<Pending> owed;
  for (const auto &[key, record] : state.notified)
  {
    const Severity severity = effective_severity(context.catalogue, key_code(key), settings);
    if (record.recovered_ms == 0 && record.cleared_ms.has_value() && severity != Severity::Never)
    {
      owed.push_back({ std::string(key_code(key)), std::string(key_source(key)), severity, record.first_seen_ms,
                       *record.cleared_ms });
    }
  }
  return owed;
}

// One kind of message of one severity in a step: opens or closes its gather window, queues its items or sends
// their message with the lower ones of the same kind piggybacked.
void step_kind(Severity severity, bool recovery, const std::vector<Pending> &waiting, const Settings &settings,
               const Context &context, int64_t now_ms, bool ready, StepResult &result)
{
  State &state = result.state;
  std::optional<int64_t> &gather = (recovery ? state.recovery_gather : state.gather)[rank(severity)];
  std::vector<Pending> own;
  std::copy_if(waiting.begin(), waiting.end(), std::back_inserter(own),
               [severity](const Pending &item) { return item.severity == severity; });
  if (own.empty())
  {
    gather.reset();
    return;
  }
  if (!gather.has_value())
  {
    gather = now_ms;
  }
  if (const auto wait = wait_reason(severity, *gather, state, settings, context, now_ms, ready); wait.has_value())
  {
    for (const Pending &item : own)
    {
      result.queue.push_back({ item.code, item.source, severity, wait->first, wait->second, recovery });
    }
    return;
  }
  result.messages.push_back(send_message(severity, message_faults(severity, own, waiting, settings, context, now_ms),
                                         recovery, state, settings, context, now_ms));
  gather.reset();
}

// See notify_policy.h.
void switched_off(State &state)
{
  state.pending.clear();
  state.gather = {};
  state.recovery_gather = {};
}

// See notify_policy.h.
void finish(StepResult &result, const ActiveMap &active, const Settings &settings, const Context &context)
{
  if (settings.enabled)
  {
    for (const auto &[key, item] : result.state.pending)
    {
      if (is_held(active, key))
      {
        result.queue.push_back({ item.code, item.source, item.severity, Reason::Held, std::nullopt, false });
      }
    }
  }
  std::stable_sort(result.queue.begin(), result.queue.end(), [](const QueueEntry &a, const QueueEntry &b) {
    if (a.severity != b.severity)
    {
      return rank(a.severity) < rank(b.severity);
    }
    return fault_key(a.code, a.source) < fault_key(b.code, b.source);
  });
  if (context.recipient_required)
  {
    result.missing_recipient = missing_recipients(settings);
  }
}

// See notify_policy.h.
TestResult test_message(const Settings &settings, State state, int64_t now_ms, const Context &context)
{
  TestResult result;
  result.state = std::move(state);
  roll_day(result.state, now_ms, settings);
  const std::string to = recipient_form(settings.recipient);
  if ((context.recipient_required || !to.empty()) && !is_recipient(to))
  {
    result.refusal = TestRefusal::Recipient;
    return result;
  }
  if (result.state.total >= settings.daily_cap)
  {
    result.refusal = TestRefusal::Cap;
    return result;
  }
  result.state.total += 1;
  Message message;
  message.test = true;
  message.recipient = to;
  message.text = compose_test(settings.name, local_parts(now_ms, settings.zone).hhmm, *context.texts);
  message.sent_ms = now_ms;
  message.day = result.state.day;
  result.message = std::move(message);
  return result;
}

} // namespace detail

// See notify_policy.h.
std::string fault_key(std::string_view code, std::string_view source)
{
  std::string key(code);
  key += '|';
  key += source;
  return key;
}

// See notify_policy.h.
Severity effective_severity(std::span<const CatalogEntry> catalogue, std::string_view code, const Settings &settings)
{
  const CatalogEntry *entry = find(catalogue, code);
  if (entry == nullptr || entry->severity == Severity::Never)
  {
    return Severity::Never;
  }
  Severity severity = entry->severity;
  if (const auto change = settings.codes.find(std::string(code)); change != settings.codes.end())
  {
    if (!change->second.enabled)
    {
      return Severity::Never;
    }
    severity = change->second.severity;
  }
  else if (!entry->default_enabled)
  {
    return Severity::Never;
  }
  return settings.severities[rank(severity)].enabled ? severity : Severity::Never;
}

// See notify_policy.h.
State refund(State state, const Message &message)
{
  if (state.day == message.day)
  {
    if (!message.test)
    {
      state.counts[rank(message.severity)] = std::max<int64_t>(0, state.counts[rank(message.severity)] - 1);
    }
    state.total = std::max<int64_t>(0, state.total - 1);
  }
  for (const MsgFault &item : message.faults)
  {
    const auto found = state.notified.find(fault_key(item.code, item.source));
    if (found == state.notified.end())
    {
      continue;
    }
    if (message.recovery && found->second.recovered_ms == message.sent_ms)
    {
      found->second.recovered_ms = 0;
    }
    else if (!message.recovery && found->second.sent_ms == message.sent_ms)
    {
      // a repeat gets back the record of the delivered message before it (its recovery stays owed).
      if (item.previous.has_value())
      {
        found->second = *item.previous;
      }
      else
      {
        state.notified.erase(found);
      }
    }
  }
  return state;
}

// See notify_policy.h.
State state_from_json(JsonVariantConst raw)
{
  State state;
  const JsonObjectConst source = raw.as<JsonObjectConst>();
  if (source["day"].is<const char *>())
  {
    state.day = source["day"].as<const char *>();
  }
  const JsonVariantConst counts = source["counts"];
  for (const Severity severity : kSeverities)
  {
    state.counts[rank(severity)] = number_or(counts[severity_name(severity)], 0);
    state.gather[rank(severity)] = optional_number(source["gather"][severity_name(severity)]);
    state.recovery_gather[rank(severity)] = optional_number(source["recoveryGather"][severity_name(severity)]);
  }
  state.total = number_or(counts["total"], 0);
  for (JsonPairConst pair : source["notified"].as<JsonObjectConst>())
  {
    const std::optional<Notified> record = notified_from_json(pair.value());
    if (std::string_view(pair.key().c_str()).find('|') != std::string_view::npos && record.has_value())
    {
      state.notified[pair.key().c_str()] = *record;
    }
  }
  for (JsonPairConst pair : source["pending"].as<JsonObjectConst>())
  {
    const JsonVariantConst item = pair.value();
    Severity severity = Severity::Never;
    if (item["code"].is<const char *>() && item["source"].is<const char *>() && item["severity"].is<const char *>() &&
        parse_severity(item["severity"].as<const char *>(), severity) &&
        fault_key(item["code"].as<const char *>(), item["source"].as<const char *>()) == pair.key().c_str())
    {
      state.pending[pair.key().c_str()] = { item["code"].as<const char *>(), item["source"].as<const char *>(),
                                            severity, number_or(item["firstSeenMs"], 0),
                                            number_or(item["sinceMs"], 0) };
    }
  }
  return state;
}

// See notify_policy.h.
void state_to_json(const State &state, JsonObject out)
{
  out["day"] = state.day;
  JsonObject counts = out["counts"].to<JsonObject>();
  for (const Severity severity : kSeverities)
  {
    counts[severity_name(severity)] = state.counts[rank(severity)];
  }
  counts["total"] = state.total;
  JsonObject notified = out["notified"].to<JsonObject>();
  for (const auto &[key, record] : state.notified)
  {
    notified_to_json(record, notified[key].to<JsonObject>());
  }
  JsonObject pending = out["pending"].to<JsonObject>();
  for (const auto &[key, record] : state.pending)
  {
    JsonObject item = pending[key].to<JsonObject>();
    item["code"] = record.code;
    item["source"] = record.source;
    item["severity"] = severity_name(record.severity);
    item["firstSeenMs"] = record.first_seen_ms;
    item["sinceMs"] = record.since_ms;
  }
  JsonObject gather = out["gather"].to<JsonObject>();
  JsonObject recovery_gather = out["recoveryGather"].to<JsonObject>();
  for (const Severity severity : kSeverities)
  {
    write_optional(gather, severity_name(severity), state.gather[rank(severity)]);
    write_optional(recovery_gather, severity_name(severity), state.recovery_gather[rank(severity)]);
  }
}

// See notify_policy.h.
void faults_to_json(const std::vector<MsgFault> &faults, JsonArray out, bool with_previous)
{
  for (const MsgFault &fault : faults)
  {
    JsonObject item = out.add<JsonObject>();
    item["code"] = fault.code;
    item["source"] = fault.source;
    item["severity"] = severity_name(fault.severity);
    item["firstSeenMs"] = fault.first_seen_ms;
    item["sinceMs"] = fault.since_ms;
    item["text"] = fault.text;
    if (with_previous && fault.previous.has_value())
    {
      notified_to_json(*fault.previous, item["previous"].to<JsonObject>());
    }
    else if (with_previous)
    {
      item["previous"] = nullptr;
    }
  }
}

// See notify_policy.h.
std::vector<MsgFault> faults_from_json(JsonArrayConst json)
{
  std::vector<MsgFault> faults;
  for (JsonVariantConst item : json)
  {
    Severity severity = Severity::Never;
    if (item["code"].is<const char *>() && item["source"].is<const char *>() && item["text"].is<const char *>() &&
        item["severity"].is<const char *>() && parse_severity(item["severity"].as<const char *>(), severity))
    {
      const int64_t first_seen = number_or(item["firstSeenMs"], 0);
      faults.push_back({ item["code"].as<const char *>(), item["source"].as<const char *>(), severity, first_seen,
                         number_or(item["sinceMs"], first_seen), item["text"].as<const char *>(),
                         notified_from_json(item["previous"]) });
    }
  }
  return faults;
}

// See notify_policy.h.
void message_to_json(const Message &message, JsonObject out)
{
  out["severity"] = message_severity_name(message);
  out["recovery"] = message.recovery;
  out["recipient"] = message.recipient;
  out["text"] = message.text;
  faults_to_json(message.faults, out["faults"].to<JsonArray>(), !message.test && !message.recovery);
  out["capReached"] = message.cap_reached;
  out["sentMs"] = message.sent_ms;
  out["day"] = message.day;
}

// See notify_policy.h.
bool message_from_json(JsonVariantConst json, Message &out)
{
  if (!json["severity"].is<const char *>() || !json["recipient"].is<const char *>() ||
      !json["text"].is<const char *>() || !json["day"].is<const char *>() || !json["faults"].is<JsonArrayConst>())
  {
    return false;
  }
  Message message;
  const std::string severity = json["severity"].as<const char *>();
  message.test = severity == "test";
  if (!message.test && !parse_severity(severity, message.severity))
  {
    return false;
  }
  message.recovery = json["recovery"].is<bool>() && json["recovery"].as<bool>();
  message.recipient = json["recipient"].as<const char *>();
  message.text = json["text"].as<const char *>();
  message.faults = faults_from_json(json["faults"].as<JsonArrayConst>());
  message.cap_reached = json["capReached"].is<bool>() && json["capReached"].as<bool>();
  message.sent_ms = number_or(json["sentMs"], 0);
  message.day = json["day"].as<const char *>();
  out = std::move(message);
  return true;
}

// See notify_policy.h.
const char *message_severity_name(const Message &message)
{
  return message.test ? "test" : severity_name(message.severity);
}

// See notify_policy.h.
const char *reason_name(Reason reason)
{
  switch (reason)
  {
    case Reason::Gather:
      return "gather";
    case Reason::Hours:
      return "hours";
    case Reason::Repeat:
      return "repeat";
    case Reason::Cap:
      return "cap";
    case Reason::Recipient:
      return "recipient";
    case Reason::Path:
      return "path";
    case Reason::Held:
      break;
  }
  return "held";
}

// See notify_policy.h.
void queue_to_json(const std::vector<QueueEntry> &queue, JsonArray out)
{
  for (const QueueEntry &entry : queue)
  {
    JsonObject item = out.add<JsonObject>();
    item["code"] = entry.code;
    item["source"] = entry.source;
    item["severity"] = severity_name(entry.severity);
    item["reason"] = reason_name(entry.reason);
    write_optional(item, "dueMs", entry.due_ms);
    item["recovery"] = entry.recovery;
  }
}

} // namespace notify
