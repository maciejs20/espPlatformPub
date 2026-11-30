// Settings JSON of the fault notifier (notify_api.h): writing, validation, stored load and patch. Every refusal names
// its top-level key and the checks run in the order of the source schema, so the same input is refused under the same
// key. Key names come from the product's Keys.

#include <algorithm>
#include <array>
#include <cmath>

#include "notify_api.h"
#include "text_blank.h"
#include "utf8.h"

namespace notify
{

namespace
{

// Fields of the settings of one severity, in API order; `windows` is a field only when the product has more than one
// window.
constexpr std::array<const char *, 5> kSeverityFields = { "enabled", "window", "gatherS", "repeatS", "dailyCap" };
constexpr const char *kWindowsField = "windows";

// Whether a JSON value is a plain object (not an array, not null).
bool is_object(JsonVariantConst value)
{
  return value.is<JsonObjectConst>();
}

// Boolean with a default: false when the value is present but no boolean.
bool boolean_or(JsonVariantConst value, bool fallback, bool &out)
{
  if (value.isUnbound())
  {
    out = fallback;
    return true;
  }
  if (!value.is<bool>())
  {
    return false;
  }
  out = value.as<bool>();
  return true;
}

// Whole number in a range with a default: false when present but no number, not whole or out of range.
bool integer_in(JsonVariantConst value, long fallback, long min, long max, long &out)
{
  if (value.isUnbound())
  {
    out = fallback;
    return true;
  }
  if (!value.is<double>() || value.is<bool>())
  {
    return false;
  }
  const double number = value.as<double>();
  if (std::floor(number) != number || number < static_cast<double>(min) || number > static_cast<double>(max))
  {
    return false;
  }
  out = static_cast<long>(number);
  return true;
}

// One window text into slot 0; false when no string or refused.
bool one_window(JsonVariantConst value, SeveritySettings &out)
{
  if (!value.is<const char *>() || !parse_window(value.as<const char *>(), out.windows[0]))
  {
    return false;
  }
  out.window_count = 1;
  return true;
}

// The window of a one-window product: `window`, or the first element of a stored list `windows`, or the default
// already in `out`; false when refused.
bool single_window(JsonVariantConst severity, SeveritySettings &out)
{
  JsonVariantConst value = severity["window"];
  const bool listed = severity[kWindowsField].is<JsonArrayConst>();
  if (value.isUnbound() && listed)
  {
    value = severity[kWindowsField][0];
  }
  if (value.isUnbound() && !listed)
  {
    return true;
  }
  return one_window(value, out);
}

// The windows of a product with `max` > 1 windows: the list `windows` of 1..max texts, or a single `window` text read
// as one, or the defaults already in `out`; false when refused.
bool window_list(JsonVariantConst severity, uint8_t max, SeveritySettings &out)
{
  const JsonVariantConst list = severity[kWindowsField];
  if (list.isUnbound())
  {
    return severity["window"].isUnbound() || one_window(severity["window"], out);
  }
  if (!list.is<JsonArrayConst>())
  {
    return false;
  }
  const JsonArrayConst items = list.as<JsonArrayConst>();
  if (items.size() == 0 || items.size() > max)
  {
    return false;
  }
  SeveritySettings parsed = out;
  uint8_t count = 0;
  for (JsonVariantConst item : items)
  {
    if (!item.is<const char *>() || !parse_window(item.as<const char *>(), parsed.windows[count]))
    {
      return false;
    }
    ++count;
  }
  parsed.window_count = count;
  out = parsed;
  return true;
}

// The numbers of a severity (gather, repeat, cap) over `out`; false when one is refused.
bool severity_numbers(JsonVariantConst value, SeveritySettings &out)
{
  long repeat = 0;
  long gather = 0;
  long cap = 0;
  if (!integer_in(value["repeatS"], out.repeat_s, 0, kRepeatMaxS, repeat) || (repeat != 0 && repeat < kRepeatMinS) ||
      !integer_in(value["gatherS"], out.gather_s, 0, kGatherMaxS, gather) ||
      !integer_in(value["dailyCap"], out.daily_cap, 0, kSeverityCapMax, cap))
  {
    return false;
  }
  out.repeat_s = static_cast<uint32_t>(repeat);
  out.gather_s = static_cast<uint32_t>(gather);
  out.daily_cap = static_cast<uint16_t>(cap);
  return true;
}

// Settings of one severity over `base`; false when refused.
bool severity_settings(JsonVariantConst value, const SeveritySettings &base, uint8_t windows, SeveritySettings &out)
{
  if (!value.isUnbound() && !is_object(value))
  {
    return false;
  }
  SeveritySettings result = base;
  const bool windows_ok = windows == 1 ? single_window(value, result) : window_list(value, windows, result);
  if (!windows_ok || !severity_numbers(value, result) || !boolean_or(value["enabled"], base.enabled, result.enabled))
  {
    return false;
  }
  out = result;
  return true;
}

// Settings of every severity; false when refused (also a key that names no sent severity).
bool severities_settings(JsonVariantConst value, const Config &config, std::array<SeveritySettings, 3> &out)
{
  if (!value.isUnbound() && !is_object(value))
  {
    return false;
  }
  for (JsonPairConst pair : value.as<JsonObjectConst>())
  {
    Severity severity = Severity::Never;
    if (!parse_severity(pair.key().c_str(), severity))
    {
      return false;
    }
  }
  const Settings base = defaults(config);
  std::array<SeveritySettings, 3> result;
  for (const Severity severity : kSeverities)
  {
    if (!severity_settings(value[severity_name(severity)], base.severities[rank(severity)], config.windows,
                           result[rank(severity)]))
    {
      return false;
    }
  }
  out = result;
  return true;
}

// One per-code change; false when refused. `entry` is the code's catalogue entry.
bool code_change(JsonVariantConst value, const CatalogEntry &entry, CodeChange &out)
{
  if (!is_object(value) || !boolean_or(value["enabled"], entry.default_enabled, out.enabled))
  {
    return false;
  }
  const JsonVariantConst severity = value["severity"];
  out.severity = entry.severity;
  return severity.isUnbound() || (severity.is<const char *>() && parse_severity(severity.as<const char *>(),
                                                                                 out.severity));
}

// Per-code changes: entries equal to the catalogue default dropped; only codes the admin can choose are allowed.
bool codes_settings(JsonVariantConst value, std::span<const CatalogEntry> catalogue,
                    std::map<std::string, CodeChange> &out)
{
  if (!value.isUnbound() && !is_object(value))
  {
    return false;
  }
  std::map<std::string, CodeChange> result;
  for (JsonPairConst pair : value.as<JsonObjectConst>())
  {
    const CatalogEntry *entry = find(catalogue, pair.key().c_str());
    CodeChange change;
    if (entry == nullptr || !is_selectable(catalogue, entry->code) || !code_change(pair.value(), *entry, change))
    {
      return false;
    }
    if (change.enabled != entry->default_enabled || change.severity != entry->severity)
    {
      result[pair.key().c_str()] = change;
    }
  }
  out = result;
  return true;
}

// Whether a name has a control character (C0, DEL, C1) or an invalid UTF-8 sequence.
bool has_control(std::string_view name)
{
  for (std::size_t pos = 0; pos < name.size();)
  {
    std::uint32_t c = 0;
    if (!core_text::utf8_next(name, pos, c))
    {
      return true;
    }
    if (c < 0x20 || (c >= 0x7f && c <= 0x9f))
    {
      return true;
    }
  }
  return false;
}

// Whether a prefix uses only A-Z a-z 0-9 / _ - and is 1-47 long.
bool prefix_ok(std::string_view prefix)
{
  return !prefix.empty() && prefix.size() <= kPrefixMax && std::all_of(prefix.begin(), prefix.end(), [](char c) {
           return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '/' ||
                  c == '_' || c == '-';
         });
}

// The name: trimmed, 1-20 UTF-16 units, no control character; absent = the product default. False when refused.
bool name_of(JsonVariantConst name, std::string_view fallback, std::string &out)
{
  std::string_view text = fallback;
  if (!name.isUnbound())
  {
    if (!name.is<const char *>())
    {
      return false;
    }
    text = name.as<const char *>();
  }
  const std::string_view trimmed = core_text::trim_js_view(text);
  if (trimmed.empty() || core_text::utf16_length(trimmed) > kNameMax || has_control(text))
  {
    return false;
  }
  out = std::string(trimmed);
  return true;
}

// The prefix: absent or "" = the product default. False when refused.
bool prefix_of(JsonVariantConst prefix, std::string_view fallback, std::string &out)
{
  std::string_view topic = fallback;
  if (!prefix.isUnbound() && !(prefix.is<const char *>() && std::string_view(prefix.as<const char *>()).empty()))
  {
    if (!prefix.is<const char *>() || !prefix_ok(prefix.as<const char *>()))
    {
      return false;
    }
    topic = prefix.as<const char *>();
  }
  out = std::string(topic);
  return true;
}

// The global numbers and switches of normalize(), in the source order; returns the refused field kind.
Field globals(JsonObjectConst raw, const Keys &keys, Settings &out)
{
  long cap = 0;
  long segments = 0;
  if (!boolean_or(raw[keys.enabled], true, out.enabled))
  {
    return Field::Enabled;
  }
  if (!integer_in(raw[keys.daily_cap], 15, 0, kGlobalCapMax, cap))
  {
    return Field::DailyCap;
  }
  if (!integer_in(raw[keys.segments], 1, 1, kSegmentsMax, segments))
  {
    return Field::Segments;
  }
  out.daily_cap = static_cast<uint16_t>(cap);
  out.segments = static_cast<uint8_t>(segments);
  return detail::recipient_setting(raw, keys, out.recipient) ? Field::None : Field::Recipient;
}

// The keys of Keys in load order; the format key only with the zteBridge format `zte`, else nullptr in its place.
std::array<const char *, 10> key_list(const Keys &keys, const ZteFormat *zte)
{
  return { keys.enabled,    keys.prefix,     keys.name,  keys.daily_cap,    keys.segments,     keys.recipient,
           keys.severities, keys.codes, keys.await_answer, zte != nullptr ? keys.mqtt_format : nullptr };
}

// Whether `key` is one of the settings keys of a configuration with the format `zte` (Config::zte).
bool listed(const Keys &keys, const ZteFormat *zte, std::string_view key)
{
  const std::array<const char *, 10> list = key_list(keys, zte);
  return std::any_of(list.begin(), list.end(), [key](const char *item) { return item != nullptr && key == item; });
}

// Whether a field name belongs to a severity object of a product with `windows` windows.
bool severity_field(std::string_view field, uint8_t windows)
{
  return std::any_of(kSeverityFields.begin(), kSeverityFields.end(),
                     [field](const char *name) { return field == name; }) ||
         (windows > 1 && field == kWindowsField);
}

// Whether a requested severities object names a field a severity does not have.
bool unknown_severity_field(JsonVariantConst severities, uint8_t windows)
{
  if (!is_object(severities))
  {
    return false;
  }
  for (JsonPairConst severity : severities.as<JsonObjectConst>())
  {
    if (!is_object(severity.value()))
    {
      continue;
    }
    for (JsonPairConst field : severity.value().as<JsonObjectConst>())
    {
      if (!severity_field(field.key().c_str(), windows))
      {
        return true;
      }
    }
  }
  return false;
}

// Merges one requested severities object over the current ones: a known severity object field by field (a window
// form replaces the other form), anything else as it is (normalize refuses it).
void merge_severities(JsonObjectConst requested, JsonObject severities)
{
  for (JsonPairConst severity : requested)
  {
    Severity known = Severity::Never;
    if (!parse_severity(severity.key().c_str(), known) || !is_object(severity.value()))
    {
      severities[severity.key()] = severity.value();
      continue;
    }
    JsonObject slot = severities[severity.key()];
    for (JsonPairConst field : severity.value().as<JsonObjectConst>())
    {
      if (field.key() == "window")
      {
        slot.remove(kWindowsField);
      }
      else if (field.key() == kWindowsField)
      {
        slot.remove("window");
      }
      slot[field.key()] = field.value();
    }
  }
}

} // namespace

namespace detail
{

// See notify_api.h.
void settings_to_json(const Settings &settings, const Keys &keys, uint8_t windows, const ZteFormat *zte,
                      JsonObject out)
{
  out[keys.enabled] = settings.enabled;
  out[keys.prefix] = settings.prefix;
  out[keys.name] = settings.name;
  out[keys.daily_cap] = settings.daily_cap;
  out[keys.segments] = settings.segments;
  out[keys.recipient] = settings.recipient;
  JsonObject severities = out[keys.severities].to<JsonObject>();
  for (const Severity severity : kSeverities)
  {
    const SeveritySettings &config = settings.severities[rank(severity)];
    JsonObject item = severities[severity_name(severity)].to<JsonObject>();
    item["enabled"] = config.enabled;
    if (windows == 1)
    {
      item["window"] = window_text(config.windows[0]);
    }
    else
    {
      JsonArray list = item[kWindowsField].to<JsonArray>();
      for (uint8_t i = 0; i < config.window_count; ++i)
      {
        list.add(window_text(config.windows[i]));
      }
    }
    item["gatherS"] = config.gather_s;
    item["repeatS"] = config.repeat_s;
    item["dailyCap"] = config.daily_cap;
  }
  JsonObject codes = out[keys.codes].to<JsonObject>();
  for (const auto &[code, change] : settings.codes)
  {
    JsonObject item = codes[code].to<JsonObject>();
    item["enabled"] = change.enabled;
    item["severity"] = severity_name(change.severity);
  }
  out[keys.await_answer] = settings.await_answer;
  if (zte != nullptr)
  {
    out[keys.mqtt_format] = detail::contract_name(settings.contract, *zte);
  }
}

// See notify_api.h.
Field normalize_settings(JsonObjectConst raw, const Keys &keys, const Config &config, Settings &out)
{
  Settings result = defaults(config);
  result.zone = out.zone;
  if (!name_of(raw[keys.name], config.default_name, result.name))
  {
    return Field::Name;
  }
  if (!prefix_of(raw[keys.prefix], config.default_prefix, result.prefix))
  {
    return Field::Prefix;
  }
  if (const Field refused = globals(raw, keys, result); refused != Field::None)
  {
    return refused;
  }
  if (!severities_settings(raw[keys.severities], config, result.severities))
  {
    return Field::Severities;
  }
  if (!codes_settings(raw[keys.codes], config.catalogue, result.codes))
  {
    return Field::Codes;
  }
  if (!boolean_or(raw[keys.await_answer], false, result.await_answer))
  {
    return Field::AwaitAnswer;
  }
  if (config.zte != nullptr &&
      !detail::contract_of(raw[keys.mqtt_format], config.contract, *config.zte, result.contract))
  {
    return Field::MqttFormat;
  }
  out = result;
  return Field::None;
}

// See notify_api.h.
std::size_t load_settings(JsonObjectConst stored, const Keys &keys, const Config &config, Settings &out,
                          void (*refused)(const char *key))
{
  Settings result = defaults(config);
  result.zone = out.zone;
  JsonDocument full;
  settings_to_json(result, keys, config.windows, config.zte, full.to<JsonObject>());
  std::size_t count = 0;
  if (config.zte == nullptr && !stored[keys.mqtt_format].isUnbound())
  {
    // A format value a private build stored: not read here, the generic contract stays (Z-983).
    ++count;
    if (refused != nullptr)
    {
      refused(keys.mqtt_format);
    }
  }
  for (const char *key : key_list(keys, config.zte))
  {
    if (key == nullptr || stored[key].isUnbound())
    {
      continue;
    }
    JsonDocument one;
    one[key] = stored[key];
    Settings candidate;
    if (normalize_settings(one.as<JsonObjectConst>(), keys, config, candidate) != Field::None)
    {
      ++count;
      if (refused != nullptr)
      {
        refused(key);
      }
      continue;
    }
    JsonDocument part;
    settings_to_json(candidate, keys, config.windows, config.zte, part.to<JsonObject>());
    full[key] = part[key];
  }
  if (stored[keys.recipient].isUnbound())
  {
    full[keys.recipient] = migrated_recipient(stored, keys);
  }
  normalize_settings(full.as<JsonObjectConst>(), keys, config, result);
  out = result;
  return count;
}

// See notify_api.h.
PatchResult patch_settings(JsonObjectConst request, const Settings &current, const Keys &keys, const Config &config,
                           Settings &out, KnownKey extra_known)
{
  const auto extra = [extra_known](const char *key) { return extra_known != nullptr && extra_known(key); };
  for (JsonPairConst pair : request)
  {
    if (!listed(keys, config.zte, pair.key().c_str()) && !extra(pair.key().c_str()))
    {
      return { false, pair.key().c_str(), Field::Unknown };
    }
  }
  if (unknown_severity_field(request[keys.severities], config.windows))
  {
    return { false, keys.severities, Field::Unknown };
  }
  JsonDocument merged;
  settings_to_json(current, keys, config.windows, config.zte, merged.to<JsonObject>());
  for (JsonPairConst pair : request)
  {
    if (extra(pair.key().c_str()))
    {
      continue;
    }
    if (pair.key() == keys.severities && is_object(pair.value()))
    {
      merge_severities(pair.value().as<JsonObjectConst>(), merged[keys.severities].as<JsonObject>());
      continue;
    }
    merged[pair.key()] = pair.value();
  }
  Settings result;
  result.zone = current.zone;
  if (const Field refused = normalize_settings(merged.as<JsonObjectConst>(), keys, config, result);
      refused != Field::None)
  {
    return { false, key_of(refused, keys), refused };
  }
  out = result;
  return {};
}

// See notify_api.h.
PatchResult replace_settings(JsonObjectConst full, const Settings &current, const Keys &keys, const Config &config,
                             Settings &out, KnownKey extra_known)
{
  Settings base = defaults(config);
  base.zone = current.zone;
  JsonDocument current_form;
  current_form.set(full);
  migrate_recipient(current_form.as<JsonObject>(), keys);
  if (config.zte == nullptr)
  {
    current_form.remove(keys.mqtt_format); // a private build's backup: the format is not read (Z-983)
  }
  return patch_settings(current_form.as<JsonObjectConst>(), base, keys, config, out, extra_known);
}

} // namespace detail

} // namespace notify
