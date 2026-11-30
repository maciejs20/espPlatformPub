// Channel settings of the HTTPS notification channels (https_settings.h). Every refusal names its key and the checks
// run in the order of the Node schema, so the same key is refused for the same input. No value of a secret or of the
// number is ever part of a refusal.

#include "https_settings.h"

#include <algorithm>
#include <cmath>

#include "https_number.h"

namespace notify::https
{

namespace
{

// Key of the channel in a check body (CHECK_FIELDS of the Node API).
constexpr const char *kCheckChannelKey = "channel";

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

// The whole text of a JSON string, embedded NUL characters included (a JavaScript string keeps them, so a rule sees
// them and refuses them like Node's patterns do); empty for a value that is no string.
std::string_view json_text(JsonVariantConst value)
{
  const JsonString text = value.as<JsonString>();
  return text.isNull() ? std::string_view() : std::string_view(text.c_str(), text.size());
}

// String setting with a rule; absent = "", the empty string means "not set" and passes (patternOrEmpty of the Node
// schema). False when present but no string, or non-empty and refused by `valid` (which sees an embedded NUL).
bool text_or_empty(JsonVariantConst value, bool (*valid)(std::string_view), std::string &out)
{
  if (value.isUnbound())
  {
    out.clear();
    return true;
  }
  if (!value.is<const char *>())
  {
    return false;
  }
  const std::string_view text = json_text(value);
  if (!text.empty() && !valid(text))
  {
    return false;
  }
  out = std::string(text);
  return true;
}

// Whether a szybkisms.pl token is 1-256 printable ASCII characters without spaces (0x21-0x7E).
bool szybkisms_token_ok(std::string_view text)
{
  return !text.empty() && text.size() <= kSzybkismsTokenMax &&
         std::all_of(text.begin(), text.end(), [](char c) { return c >= 0x21 && c <= 0x7e; });
}

// Whether a sender name is at most 11 characters of A-Z a-z 0-9 space . - (SZYBKISMS_SENDER_PATTERN).
bool sender_ok(std::string_view text)
{
  return text.size() <= kSzybkismsSenderMax && std::all_of(text.begin(), text.end(), [](char c) {
           return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' ||
                  c == '.' || c == '-';
         });
}

// Whether a Pushover token or user key is exactly 30 letters and digits (PUSHOVER_KEY_PATTERN).
bool pushover_key_ok(std::string_view text)
{
  return text.size() == kPushoverKeyLength && std::all_of(text.begin(), text.end(), [](char c) {
           return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
         });
}

// The recipient number in canonical form: absent or "" = not set; false when not a string or refused by the number
// policy.
bool number_or_empty(JsonVariantConst value, std::string &out)
{
  if (value.isUnbound() || (value.is<const char *>() && json_text(value).empty()))
  {
    out.clear();
    return true;
  }
  if (!value.is<const char *>())
  {
    return false;
  }
  const NumberCheck checked = check_number(json_text(value));
  if (!checked.allowed)
  {
    return false;
  }
  out = checked.number;
  return true;
}

// The channel (absent = mqtt); false when not one of the names.
bool channel_or(JsonVariantConst value, const char *old_mqtt_name, Channel &out)
{
  if (value.isUnbound())
  {
    out = Channel::Mqtt;
    return true;
  }
  return value.is<const char *>() && parse_channel(json_text(value), out, old_mqtt_name);
}

// The message type of szybkisms.pl (absent = 1); false when not a whole number of kSzybkismsTypes.
bool type_or(JsonVariantConst value, uint8_t &out)
{
  if (value.isUnbound())
  {
    out = kSzybkismsTypes[0];
    return true;
  }
  if (!value.is<double>() || value.is<bool>())
  {
    return false;
  }
  const double number = value.as<double>();
  const auto *found = std::find_if(kSzybkismsTypes.begin(), kSzybkismsTypes.end(),
                                   [number](uint8_t type) { return static_cast<double>(type) == number; });
  if (found == kSzybkismsTypes.end())
  {
    return false;
  }
  out = *found;
  return true;
}

// The secret keys of `keys`.
std::array<const char *, 3> secret_keys(const ChannelKeys &keys)
{
  return { keys.szybkisms_token, keys.pushover_token, keys.pushover_user };
}

// `<key><clear_suffix>` of each secret.
std::array<std::string, 3> clear_keys(const ChannelKeys &keys)
{
  const std::array<const char *, 3> secrets = secret_keys(keys);
  std::array<std::string, 3> out;
  for (std::size_t index = 0; index < secrets.size(); ++index)
  {
    out[index] = std::string(secrets[index]) + keys.clear_suffix;
  }
  return out;
}

// The eight channel keys in API order.
std::array<const char *, 8> all_keys(const ChannelKeys &keys)
{
  return { keys.channel,           keys.szybkisms_token,   keys.szybkisms_number, keys.szybkisms_type,
           keys.szybkisms_sender,  keys.szybkisms_sandbox, keys.pushover_token,   keys.pushover_user };
}

// Whether a request value leaves the current value in place: a secret sent empty, or a `<key>Clear` flag, which is
// consumed and never reaches the schema.
bool kept_by_request(std::string_view key, JsonVariantConst value, const ChannelKeys &keys)
{
  const std::array<std::string, 3> clears = clear_keys(keys);
  if (std::find(clears.begin(), clears.end(), key) != clears.end())
  {
    return true;
  }
  const std::array<const char *, 3> secrets = secret_keys(keys);
  const bool secret = std::any_of(secrets.begin(), secrets.end(), [key](const char *item) { return key == item; });
  return secret && value.is<const char *>() && json_text(value).empty();
}

// A secret of a check body: absent or empty takes `stored`; false when present but no string, or non-empty and
// refused by `valid`.
bool check_secret(JsonVariantConst value, bool (*valid)(std::string_view), const std::string &stored, std::string &out)
{
  if (!text_or_empty(value, valid, out))
  {
    return false;
  }
  if (out.empty())
  {
    out = stored;
  }
  return true;
}

// The credentials of szybkisms.pl in a check body, in Node's order; `out.field` names the refused one.
void szybkisms_check(JsonObjectConst request, const ChannelSettings &stored, const ChannelKeys &keys, CheckBody &out)
{
  if (!check_secret(request[keys.szybkisms_token], szybkisms_token_ok, stored.szybkisms_token, out.szybkisms_token))
  {
    out.field = keys.szybkisms_token;
  }
  else if (!boolean_or(request[keys.szybkisms_sandbox], stored.szybkisms_sandbox, out.szybkisms_sandbox))
  {
    out.field = keys.szybkisms_sandbox;
  }
}

// The credentials of Pushover in a check body, in Node's order; `out.field` names the refused one.
void pushover_check(JsonObjectConst request, const ChannelSettings &stored, const ChannelKeys &keys, CheckBody &out)
{
  if (!check_secret(request[keys.pushover_token], pushover_key_ok, stored.pushover_token, out.pushover_token))
  {
    out.field = keys.pushover_token;
  }
  else if (!check_secret(request[keys.pushover_user], pushover_key_ok, stored.pushover_user, out.pushover_user))
  {
    out.field = keys.pushover_user;
  }
}

// Whether `key` is a key of a check body.
bool check_key(std::string_view key, const ChannelKeys &keys)
{
  return key == kCheckChannelKey || key == keys.szybkisms_token || key == keys.szybkisms_sandbox ||
         key == keys.pushover_token || key == keys.pushover_user;
}

// The secret part of normalize(): the szybkisms token and number, the sender and sandbox, the Pushover keys.
const char *credentials(JsonObjectConst raw, const ChannelKeys &keys, ChannelSettings &out)
{
  if (!text_or_empty(raw[keys.szybkisms_token], szybkisms_token_ok, out.szybkisms_token))
  {
    return keys.szybkisms_token;
  }
  if (!number_or_empty(raw[keys.szybkisms_number], out.szybkisms_number))
  {
    return keys.szybkisms_number;
  }
  if (!text_or_empty(raw[keys.szybkisms_sender], sender_ok, out.szybkisms_sender))
  {
    return keys.szybkisms_sender;
  }
  if (!boolean_or(raw[keys.szybkisms_sandbox], false, out.szybkisms_sandbox))
  {
    return keys.szybkisms_sandbox;
  }
  if (!text_or_empty(raw[keys.pushover_token], pushover_key_ok, out.pushover_token))
  {
    return keys.pushover_token;
  }
  if (!text_or_empty(raw[keys.pushover_user], pushover_key_ok, out.pushover_user))
  {
    return keys.pushover_user;
  }
  return nullptr;
}

} // namespace

// See https_settings.h.
std::array<const char *, kProtectedCount> protected_keys(const ChannelKeys &keys)
{
  return { keys.szybkisms_token, keys.szybkisms_number, keys.pushover_token, keys.pushover_user };
}

// See https_settings.h.
bool is_key(const ChannelKeys &keys, std::string_view key)
{
  const std::array<const char *, 8> all = all_keys(keys);
  const std::array<std::string, 3> clears = clear_keys(keys);
  return std::any_of(all.begin(), all.end(), [key](const char *item) { return key == item; }) ||
         std::find(clears.begin(), clears.end(), key) != clears.end();
}

// See https_settings.h.
const char *normalize(JsonObjectConst raw, const ChannelKeys &keys, ChannelSettings &out)
{
  ChannelSettings result;
  if (!channel_or(raw[keys.channel], keys.old_mqtt_name, result.channel))
  {
    return keys.channel;
  }
  if (!type_or(raw[keys.szybkisms_type], result.szybkisms_type))
  {
    return keys.szybkisms_type;
  }
  if (const char *refused = credentials(raw, keys, result); refused != nullptr)
  {
    return refused;
  }
  out = result;
  return nullptr;
}

// See https_settings.h.
std::size_t load_stored(JsonObjectConst stored, const ChannelKeys &keys, ChannelSettings &out,
                        void (*refused)(const char *key))
{
  JsonDocument full;
  to_json(ChannelSettings{}, keys, full.to<JsonObject>());
  std::size_t count = 0;
  for (const char *key : all_keys(keys))
  {
    if (stored[key].isUnbound())
    {
      continue;
    }
    JsonDocument one;
    one[key] = stored[key];
    ChannelSettings candidate;
    if (normalize(one.as<JsonObjectConst>(), keys, candidate) != nullptr)
    {
      ++count;
      if (refused != nullptr)
      {
        refused(key);
      }
      continue;
    }
    JsonDocument part;
    to_json(candidate, keys, part.to<JsonObject>());
    full[key] = part[key];
  }
  normalize(full.as<JsonObjectConst>(), keys, out);
  return count;
}

// See https_settings.h.
PatchResult patch(JsonObjectConst request, const ChannelSettings &current, const ChannelKeys &keys,
                  ChannelSettings &out)
{
  const std::array<std::string, 3> clears = clear_keys(keys);
  for (const std::string &flag : clears)
  {
    if (!request[flag].isUnbound() && !request[flag].is<bool>())
    {
      return { false, flag };
    }
  }
  JsonDocument merged;
  to_json(current, keys, merged.to<JsonObject>());
  for (const char *key : all_keys(keys))
  {
    const JsonVariantConst value = request[key];
    if (!value.isUnbound() && !kept_by_request(key, value, keys))
    {
      merged[key] = value;
    }
  }
  const std::array<const char *, 3> secrets = secret_keys(keys);
  for (std::size_t index = 0; index < secrets.size(); ++index)
  {
    if (request[clears[index]].as<bool>())
    {
      merged[secrets[index]] = "";
    }
  }
  ChannelSettings result;
  if (const char *refused = normalize(merged.as<JsonObjectConst>(), keys, result); refused != nullptr)
  {
    return { false, refused };
  }
  out = result;
  return {};
}

// See https_settings.h. An empty object always normalizes (every key absent = its default).
PatchResult replace(JsonObjectConst full, const ChannelKeys &keys, ChannelSettings &out)
{
  JsonDocument empty;
  ChannelSettings defaults;
  normalize(empty.to<JsonObject>(), keys, defaults);
  return patch(full, defaults, keys, out);
}

// See https_settings.h.
void to_json(const ChannelSettings &settings, const ChannelKeys &keys, JsonObject out)
{
  out[keys.channel] = channel_name(settings.channel);
  out[keys.szybkisms_token] = settings.szybkisms_token;
  out[keys.szybkisms_number] = settings.szybkisms_number;
  out[keys.szybkisms_type] = settings.szybkisms_type;
  out[keys.szybkisms_sender] = settings.szybkisms_sender;
  out[keys.szybkisms_sandbox] = settings.szybkisms_sandbox;
  out[keys.pushover_token] = settings.pushover_token;
  out[keys.pushover_user] = settings.pushover_user;
}

// See https_settings.h.
void file_json(const ChannelSettings &settings, const ChannelKeys &keys, JsonObject out)
{
  to_json(settings, keys, out);
  for (const char *key : protected_keys(keys))
  {
    out.remove(key);
  }
}

// See https_settings.h.
void public_json(const ChannelSettings &settings, const ChannelKeys &keys, JsonObject out)
{
  to_json(settings, keys, out);
  for (const char *key : protected_keys(keys))
  {
    const bool stored = !std::string_view(out[key].as<const char *>()).empty();
    out.remove(key);
    out[std::string(key) + keys.set_suffix] = stored;
  }
}

// See https_settings.h.
ProtectedValues protected_values(const ChannelSettings &settings)
{
  return { settings.szybkisms_token, settings.szybkisms_number, settings.pushover_token, settings.pushover_user };
}

// See https_settings.h.
ProtectedValues changed_protected(const ProtectedValues &stored, const ProtectedValues &values)
{
  ProtectedValues changed;
  for (std::size_t index = 0; index < values.size(); ++index)
  {
    const std::string_view before = stored[index].has_value() ? std::string_view(*stored[index]) : std::string_view();
    const std::string_view value = values[index].has_value() ? std::string_view(*values[index]) : std::string_view();
    if (value != before || value.empty())
    {
      changed[index] = std::string(value);
    }
  }
  return changed;
}

// See https_settings.h.
bool holds_protected(JsonObjectConst stored, const ChannelKeys &keys)
{
  const std::array<const char *, kProtectedCount> list = protected_keys(keys);
  return std::any_of(list.begin(), list.end(), [&](const char *key) { return !stored[key].isUnbound(); });
}

// See https_settings.h.
void merge_protected(JsonObject stored, const ProtectedValues &kept, const ChannelKeys &keys)
{
  const std::array<const char *, kProtectedCount> list = protected_keys(keys);
  for (std::size_t index = 0; index < list.size(); ++index)
  {
    if (kept[index].has_value())
    {
      stored[list[index]] = *kept[index];
    }
  }
}

// See https_settings.h.
CheckBody check_body(JsonObjectConst request, const ChannelSettings &stored, const ChannelKeys &keys)
{
  CheckBody out;
  for (JsonPairConst pair : request)
  {
    if (!check_key(pair.key().c_str(), keys))
    {
      out.field = pair.key().c_str();
      out.unknown = true;
      return out;
    }
  }
  const JsonVariantConst channel = request[kCheckChannelKey];
  if (!channel.is<const char *>() || !parse_channel(json_text(channel), out.channel, keys.old_mqtt_name) ||
      out.channel == Channel::Mqtt)
  {
    out.field = kCheckChannelKey;
    return out;
  }
  if (out.channel == Channel::Szybkisms)
  {
    szybkisms_check(request, stored, keys, out);
  }
  else
  {
    pushover_check(request, stored, keys, out);
  }
  return out;
}

// See https_settings.h.
const char *channel_name(Channel channel)
{
  return kChannelNames[static_cast<std::size_t>(channel)];
}

// See https_settings.h.
bool parse_channel(std::string_view text, Channel &out, const char *old_mqtt_name)
{
  if (old_mqtt_name != nullptr && text == old_mqtt_name)
  {
    out = Channel::Mqtt;
    return true;
  }
  for (std::size_t index = 0; index < kChannelNames.size(); ++index)
  {
    if (text == kChannelNames[index])
    {
      out = static_cast<Channel>(index);
      return true;
    }
  }
  return false;
}

} // namespace notify::https
