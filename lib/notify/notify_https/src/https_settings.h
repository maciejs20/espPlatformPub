#pragma once

// Channel settings of the HTTPS notification channels (sms-alerts.md §Transport: a direct channel is one more
// transport under the same policy), port of the channel part of the Node settings schema: the chosen channel (the
// MQTT notification, szybkisms.pl or Pushover), the szybkisms.pl token, number, message type, sender and sandbox
// switch and the Pushover token and user key. Key names are product data (ChannelKeys); this file holds none. The
// three secrets and the number are protected values: never logged, kept out of the settings file (the product stores
// them in NVS), in the API only as `<key>Set` flags (core §7; the number too, op. 2026-11-25). A secret left out of a
// save or sent empty keeps its value, `<key>Clear: true` drops it. Pure: any task.

#include <ArduinoJson.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace notify::https
{

// szybkisms.pl API token: printable ASCII without spaces (0x21-0x7E), at most 256 (SZYBKISMS_TOKEN_PATTERN).
inline constexpr std::size_t kSzybkismsTokenMax = 256;
// Message types of szybkisms.pl as zteBridge `szybkisms.type`: 1 SMS PRO (the default), 3 SMS ECO, 4 SMS 2WAY.
inline constexpr std::array<uint8_t, 3> kSzybkismsTypes = { 1, 3, 4 };
// Sender name registered in the szybkisms.pl panel: the longest alphanumeric sender of GSM, `A-Z a-z 0-9 space . -`.
inline constexpr std::size_t kSzybkismsSenderMax = 11;
// Pushover application token and user or group key: exactly 30 letters and digits (https://pushover.net/api).
inline constexpr std::size_t kPushoverKeyLength = 30;

// The one channel a notification leaves through (the first is the default).
enum class Channel : uint8_t
{
  Mqtt,
  Szybkisms,
  Pushover,
};
// Names of the channels by enum value, as stored and in the API.
inline constexpr std::array<const char *, 3> kChannelNames = { "mqtt", "szybkisms", "pushover" };

// The JSON keys of the channel settings; the product supplies them (docs/contract.md §31).
struct ChannelKeys
{
  const char *channel;
  const char *szybkisms_token;
  const char *szybkisms_number;
  const char *szybkisms_type;
  const char *szybkisms_sender;
  const char *szybkisms_sandbox;
  const char *pushover_token;
  const char *pushover_user;
  const char *clear_suffix;  // request flag that drops a protected value: `<key><clear_suffix>: true`
  const char *set_suffix;    // public flag of a protected value: `<key><set_suffix>`
  const char *old_mqtt_name; // an older stored name of the MQTT channel read as mqtt, nullptr when none
};

// Number of protected values (the three secrets and the number).
inline constexpr std::size_t kProtectedCount = 4;
// Values of the protected keys by index (szybkisms token, number, Pushover token, user); an empty element is a value
// the store does not hold.
using ProtectedValues = std::array<std::optional<std::string>, kProtectedCount>;

// The channel settings.
struct ChannelSettings
{
  Channel channel = Channel::Mqtt;
  std::string szybkisms_token;  // secret, "" = not set; never logged
  std::string szybkisms_number; // canonical `+48` + 9 digits, "" = not set; never logged
  uint8_t szybkisms_type = 1;   // one of kSzybkismsTypes
  std::string szybkisms_sender; // "" = the account default
  bool szybkisms_sandbox = false;
  std::string pushover_token; // secret, "" = not set; never logged
  std::string pushover_user;  // secret, "" = not set; never logged
};

// The protected keys of `keys` by ProtectedValues index.
std::array<const char *, kProtectedCount> protected_keys(const ChannelKeys &keys);
// Whether `key` is a channel key or a `<secret><clear_suffix>` flag (the notify_api patch passes them).
bool is_key(const ChannelKeys &keys, std::string_view key);
// Validates every channel key of `raw` (absent = default) in the order of the Node schema: channel, type, the
// szybkisms token, number, sender, sandbox, the Pushover token and user. Returns the refused key and leaves `out`
// unchanged, or nullptr with `out` filled. A channel chosen without its credentials is valid.
const char *normalize(JsonObjectConst raw, const ChannelKeys &keys, ChannelSettings &out);
// The stored settings at the start: each key normalized alone, a refused one keeps its default and is reported to
// `refused` (may be nullptr). Returns the count refused.
std::size_t load_stored(JsonObjectConst stored, const ChannelKeys &keys, ChannelSettings &out,
                        void (*refused)(const char *key));
// Result of patch().
struct PatchResult
{
  bool ok = true;
  std::string field; // the refused key or flag, "" when ok
};
// The channel keys of a settings request over `current` (other keys are ignored: notify_api checks them): a secret
// left out or sent empty keeps its value, `<key>Clear: true` drops it (also over a typed value), a flag that is not a
// boolean is refused naming the flag; the number is no secret here (sent empty it is removed, as the source); the
// result normalized. `out` is filled only when ok.
PatchResult patch(JsonObjectConst request, const ChannelSettings &current, const ChannelKeys &keys,
                  ChannelSettings &out);
// A whole channel object (a product backup) over the defaults: patch() over the settings of an empty object, so a
// missing key, a missing secret among them, takes its default; the same checks and refusals.
PatchResult replace(JsonObjectConst full, const ChannelKeys &keys, ChannelSettings &out);
// All channel keys in stored form, the secrets and the number in clear (the merge of a save).
void to_json(const ChannelSettings &settings, const ChannelKeys &keys, JsonObject out);
// The settings file form: every key of to_json() except the protected ones.
void file_json(const ChannelSettings &settings, const ChannelKeys &keys, JsonObject out);
// The settings as the API returns them, whoever asks: every protected value replaced by its `<key>Set` flag.
void public_json(const ChannelSettings &settings, const ChannelKeys &keys, JsonObject out);
// The protected values of `settings` by index, each one present ('' = not set: the store drops the key).
ProtectedValues protected_values(const ChannelSettings &settings);
// The values of `values` (each one present) that differ from `stored` (an empty element a key the store lacks, so
// ''), and every '' (a removal, harmless when the key is absent and right when a read error hid it); the others empty.
// A save writes only these.
ProtectedValues changed_protected(const ProtectedValues &stored, const ProtectedValues &values);
// Whether a stored settings file holds any protected key: one written before the values moved to NVS, which the start
// moves there and writes again without them.
bool holds_protected(JsonObjectConst stored, const ChannelKeys &keys);
// The stored settings object of the start: each value the protected store holds (`kept` by index) replaces the file's
// key; a key the store lacks keeps the file's value or stays absent, so it loads as ''.
void merge_protected(JsonObject stored, const ProtectedValues &kept, const ChannelKeys &keys);

// Result of check_body(): the channel and the credentials to check, or the refused key.
struct CheckBody
{
  std::string field;    // refused key, "" when ok: `channel`, a credential key or an unknown request key
  bool unknown = false; // `field` is not a key of the check body
  Channel channel = Channel::Szybkisms;
  std::string szybkisms_token; // the typed token, else the stored one; never logged
  bool szybkisms_sandbox = false;
  std::string pushover_token; // the typed key, else the stored one; never logged
  std::string pushover_user;  // the typed key, else the stored one; never logged
};
// A connection check body over the `stored` settings: the first key that is neither `channel` nor a check key (the
// szybkisms token and sandbox, the Pushover token and user) is refused as unknown; `channel` must be `szybkisms` or
// `pushover`; each credential of that channel that is present must have the format of a save, and a secret absent or
// empty, or a sandbox flag absent, takes the stored value. The credentials of the other channel are allowed and
// ignored.
CheckBody check_body(JsonObjectConst request, const ChannelSettings &stored, const ChannelKeys &keys);

// Name of a channel.
const char *channel_name(Channel channel);
// Parses a channel name (exactly one of kChannelNames, or `old_mqtt_name` read as Channel::Mqtt when not nullptr);
// false and `out` unchanged otherwise.
bool parse_channel(std::string_view text, Channel &out, const char *old_mqtt_name = nullptr);

} // namespace notify::https
