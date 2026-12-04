#pragma once

// Web API of the fault notifier (sms-alerts.md §GUI, §Policy), pure part: the settings JSON and its patch, the stored
// file state, the catalogue JSON, the status body composition and the request decisions of the four routes (answer
// status, Polish text, field) with their access levels. Key names and route paths are product data (Keys, Routes);
// this library holds no product name. The routes and files themselves live in src/notify/. Pure: any task.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "notify_config.h"
#include "notify_policy.h"
#include "notify_settings.h"
#include "notify_transport.h"
#include "web_session.h"

namespace notify
{

// Longest product name in a message (source settings rule: 1-20 UTF-16 units after trimming).
inline constexpr std::size_t kNameMax = 20;
// Longest MQTT topic prefix (source settings rule: 1-47 of A-Z a-z 0-9 / _ -).
inline constexpr std::size_t kPrefixMax = 47;

// Largest body of the settings POST other than the `codes` member: the generic JSON body limit
// (cfg::kHttpMaxJsonBody, 4096 B) that held every global, severity and channel field before 0.47.1; only the
// per-code member outgrew it (413 seen on product 1.26.0 with ~200 selectable codes, 2026-11-26).
inline constexpr std::size_t kSettingsOtherMax = 4096;
// Largest JSON value of one per-code entry the page sends: `{"enabled":false,"severity":"critical"}` (40 B,
// "critical" is the longest sent severity name) plus the `:` after the key and the `,` before the next entry.
inline constexpr std::size_t kCodeValueMax = 42;

// JSON length of a code as a quoted key: `"` + escaped text + `"` (a quote or backslash takes 2 bytes, a control
// character 6 as \uXXXX).
consteval std::size_t code_key_bytes(std::string_view code)
{
  std::size_t bytes = 2;
  for (const char c : code)
  {
    bytes += (c == '"' || c == '\\') ? 2 : (static_cast<unsigned char>(c) < 0x20 ? 6 : 1);
  }
  return bytes;
}

// Largest settings POST body for a catalogue: every selectable code changed (the page sends only changed rows) plus
// kSettingsOtherMax for every other member and the `{"codes":{}}` frame. The route reads with this limit.
consteval std::size_t settings_body_max(std::span<const CatalogEntry> catalogue)
{
  std::size_t bytes = kSettingsOtherMax + 16;
  for (const CatalogEntry &entry : catalogue)
  {
    if (entry.selectable && entry.severity != Severity::Never)
    {
      bytes += code_key_bytes(entry.code) + kCodeValueMax;
    }
  }
  return bytes;
}

// The top-level JSON keys of the settings; the product supplies them (docs/contract.md §31).
struct Keys
{
  const char *enabled;
  const char *prefix;
  const char *name;
  const char *daily_cap;
  const char *segments;
  const char *severities;
  const char *codes;
  const char *await_answer;
  const char *recipient;   // since 0.47.0: the one recipient of every message
  const char *mqtt_format; // since 0.49.0: the MQTT contract, `generic` or `zte`; read only with Config::zte
};

// Whether every key is set, not empty and distinct; products check it with static_assert(notify::keys_valid(kKeys)).
consteval bool keys_valid(const Keys &keys)
{
  const char *const list[] = { keys.enabled,  keys.prefix, keys.name,         keys.daily_cap, keys.segments,
                               keys.severities, keys.codes, keys.await_answer, keys.recipient,
                               keys.mqtt_format };
  for (const char *key : list)
  {
    if (key == nullptr || key[0] == '\0')
    {
      return false;
    }
  }
  for (std::size_t i = 0; i < std::size(list); ++i)
  {
    for (std::size_t j = i + 1; j < std::size(list); ++j)
    {
      if (std::string_view(list[i]) == std::string_view(list[j]))
      {
        return false;
      }
    }
  }
  return true;
}

// The full paths of the routes (four, five with the HTTPS channels); the product supplies them.
struct Routes
{
  const char *status;  // GET: settings and state body
  const char *catalog; // GET: the catalogue
  const char *settings; // POST: settings patch
  const char *test;    // POST: test message
  const char *check = nullptr; // POST: connection check of the HTTPS channels (kHttpsChannels true only)
};

// The product facts the shared page needs (docs/contract.md §31, page since 0.44.0): taken from the product's Config,
// Keys, Routes and kHttpsChannels; the pointers refer to the product's constants.
struct PageFacts
{
  uint8_t windows;          // allowed-hours windows per severity
  bool budget_visible;      // the page shows the length budget
  bool recipient_required;  // without the recipient nothing is sent
  uint16_t log_entries;     // entries of the notification log
  bool channels;            // the HTTPS channels are compiled in
  const Keys *keys;
  const Routes *routes;
  const ZteFormat *zte;     // Config::zte: the format setting and its options exist only with it (since 0.51.0)
};

// The page facts of one product.
constexpr PageFacts page_facts(const Config &config, const Keys &keys, const Routes &routes, bool channels)
{
  return { config.windows, config.budget_visible, config.recipient_required, config.log_entries, channels, &keys,
           &routes, config.zte };
}

// Whether a request key belongs to another part of the settings (the HTTPS channel keys): patch() then neither refuses
// it as unknown nor reads it. Captureless, any task.
using KnownKey = bool (*)(std::string_view key);

// Which setting a refusal names.
enum class Field : uint8_t
{
  None,
  Enabled,
  Prefix,
  Name,
  DailyCap,
  Segments,
  Recipient,
  Severities,
  Codes,
  AwaitAnswer,
  MqttFormat,
  Unknown, // a key the schema does not have
};

// Result of patch(): `ok`, or the refused `field` (a key of Keys, or the unknown request key while the request lives)
// with its kind.
struct PatchResult
{
  bool ok = true;
  const char *field = nullptr;
  Field kind = Field::None;
};

// What a read of a stored file found.
enum class FileState : uint8_t
{
  Loaded,  // read and a JSON object: used
  Missing, // no file: defaults
  Damaged, // read but no JSON object (or refused by its loader): renamed to `<path>.bad`, defaults
  Unread,  // exists but could not be read: defaults, every save refused until restart
};

// Routes of the notifier.
enum class RouteKind : uint8_t
{
  Status,
  Catalog,
  Settings,
  Test,
};

// Answer of a test request handed to the owner task.
enum class TestReply : uint8_t
{
  Queued,
  RefusedRecipient,
  RefusedCap,
  NotConfigured, // empty prefix: the channel is not configured
  NoClock,       // the wall clock is not set yet: no message before the time is known
  Unavailable,   // the owner task did not take the request in time, or another one runs
};

// Result of a settings save.
struct SaveOutcome
{
  bool saved = false;
  bool pending = false; // saved, but a lock stayed busy: the stored values take effect at the next start
  bool unread = false;  // the stored file was not read at the start: a save would replace it
  bool busy = false;    // the settings lock stayed busy: nothing changed
  PatchResult patch;    // the refusal of the request, when not ok
  const char *refusal = nullptr; // the refusal text of a key of another settings part (a channel key), else nullptr
};

// An HTTP answer: `status` 200 = the success body of the route, built by the caller; otherwise the error `text` with
// `field` (nullptr: none).
struct RequestReply
{
  uint16_t status;
  const char *text;
  const char *field;
};

// Answer of a saved settings request.
inline constexpr const char *kSavedText = "Zapisano ustawienia powiadomień.";
// Answer of a saved settings request whose values could not be taken now (a lock stayed busy).
inline constexpr const char *kSavedPendingText =
    "Zapisano ustawienia powiadomień; zaczną działać po ponownym uruchomieniu urządzenia.";
// Answer of a settings read or save while the lock stays busy.
inline constexpr const char *kBusyText = "ustawienia są zajęte, spróbuj ponownie";
// Answer of a save refused because the stored file was not read at the start.
inline constexpr const char *kStoredNotReadText =
    "zapisane ustawienia nie zostały odczytane, więc zapis by je skasował; uruchom urządzenie ponownie po 30 minutach "
    "pracy";
// Answer of a save whose file write failed.
inline constexpr const char *kNotStoredText = "ustawień powiadomień nie zapisano";
// Answer of the status route before the owner task published its first body.
inline constexpr const char *kNotReadyText = "powiadomienia jeszcze się uruchamiają, spróbuj ponownie";
// Refusals of the test request.
inline constexpr const char *kTestRefusedRecipient =
    "Podaj poprawny identyfikator odbiorcy (a–z, 0–9, _ -, do 32 znaków).";
inline constexpr const char *kTestRefusedCap = "Osiągnięto dzienny limit powiadomień.";
// notify.notConfigured of sms-alerts.md §Message texts.
inline constexpr const char *kNotConfiguredText = "Powiadomienia nie skonfigurowane";
inline constexpr const char *kNoClockText = "zegar urządzenia nie jest jeszcze ustawiony, powiadomienie nie może wyjść";
inline constexpr const char *kTestBusyText = "usługa powiadomień nie odpowiedziała, spróbuj ponownie";

namespace detail
{

// See Api::to_json; `zte` = Config::zte (the format member only with it).
void settings_to_json(const Settings &settings, const Keys &keys, uint8_t windows, const ZteFormat *zte,
                      JsonObject out);
// See Api::normalize; returns the refused field kind (None when valid).
Field normalize_settings(JsonObjectConst raw, const Keys &keys, const Config &config, Settings &out);
// See Api::load_stored.
std::size_t load_settings(JsonObjectConst stored, const Keys &keys, const Config &config, Settings &out,
                          void (*refused)(const char *key));
// See Api::patch.
PatchResult patch_settings(JsonObjectConst request, const Settings &current, const Keys &keys, const Config &config,
                           Settings &out, KnownKey extra_known);
// See Api::replace.
PatchResult replace_settings(JsonObjectConst full, const Settings &current, const Keys &keys, const Config &config,
                             Settings &out, KnownKey extra_known);
// The recipient of a settings object: `keys.recipient` trimmed and lower case ("" or an id), or migrated_recipient
// when the member is absent; false (`out` unchanged) when present but refused.
bool recipient_setting(JsonObjectConst raw, const Keys &keys, std::string &out);
// Brings a whole settings object written before 0.47.0 to the current form in place: adds `keys.recipient`
// (migrated_recipient) when absent and removes every `recipient` member of the severity objects.
void migrate_recipient(JsonObject full, const Keys &keys);
// The JSON name of a contract: zte.name (`zte`) for the zteBridge order, else `generic`.
const char *contract_name(Contract contract, const ZteFormat &zte);
// The contract of a settings value: missing gives `fallback`; `generic` or zte.name the contract; anything else false
// (`out` unchanged).
bool contract_of(JsonVariantConst value, Contract fallback, const ZteFormat &zte, Contract &out);

} // namespace detail

// The key of a field kind; nullptr for None and Unknown.
const char *key_of(Field field, const Keys &keys);
// The Polish refusal of a field kind; `windows` = the product's windows per severity (1..kWindowsMax), named in the
// severity text. MqttFormat has its text in ZteFormat::refusal (save_reply), here the unknown-field text.
const char *refusal_text(Field field, uint8_t windows);
// The catalogue as the page lists it: per entry {code, text, source, severity (default), chosen (the severity under
// the settings' per-code change), enabled, defaultEnabled (the catalogue default, since 0.47.1), selectable}.
void catalog_json(std::span<const CatalogEntry> catalogue, const Settings &settings, JsonArray out);
// The state of a stored file from what its read found.
FileState file_state(bool exists, bool read_ok, bool json_object);
// Whether the stored file may be replaced (every state but Unread).
bool save_allowed(FileState state);
// The test reply of a refusal of the service (None = queued).
TestReply test_reply_of(TestRefusal refusal);
// The answer of a test request: 200 queued, 400 a refused recipient or the daily cap (field `recipient`), 400 not
// configured (field: the prefix key), 409 no clock, 503 busy.
RequestReply test_reply(TestReply reply, const Keys &keys);
// The success message of a queued test: "Wysłano powiadomienie: <text>".
std::string test_queued_text(std::string_view text);
// The answer of a settings save: 200 saved (kSavedPendingText when SaveOutcome::pending), 503 unread file or lock
// busy, 400 with the refused field and its text (SaveOutcome::refusal when set; a refused format value zte->refusal),
// 500 when the write failed. `windows` and `zte` are the product's Config::windows and Config::zte.
RequestReply save_reply(const SaveOutcome &outcome, uint8_t windows, const ZteFormat *zte);
// The recipient of stored settings written before 0.47.0 (no `keys.recipient` member): the first of critical,
// error, warning whose `severities.<name>.recipient` is a string that is a non-empty id after recipient_form; "" when
// none is.
std::string migrated_recipient(JsonObjectConst stored, const Keys &keys);
// The access level of a route: OpenRead for both GETs, Session for both POSTs.
web_session::Access route_access(RouteKind kind);
// Writes the page member {windows, budget, recipientRequired, logEntries, channels, keys{...}, routes{status, catalog,
// settings, test, check (only with channels)}} into `out`; with facts.zte also keys.mqttFormat and mqttFormats
// [[value, option text], [value, option text, fixed order topic]] (generic, then zte), without it neither.
void page_json(const PageFacts &facts, JsonObject out);
// The head text `{"page":<page>,"settings":<settings>,` of two built objects.
std::string head_text(JsonObjectConst page, JsonObjectConst settings);
// The head of the status body: `{"page":<page JSON>,"settings":<settings JSON>,`.
std::string status_head(const Settings &settings, const PageFacts &facts);
// Bytes of the status body of `head` and the published state object text; 0 when the state is empty.
std::size_t status_length(std::string_view head, std::string_view state);
// Writes the status body (head, then the members of the state object) into `out`; returns its length, 0 when the
// state is no object text or `capacity` is too small.
std::size_t compose_status(std::string_view head, std::string_view state, char *out, std::size_t capacity);

// The settings JSON of one product configuration.
template <const Config &kConfig> struct Api
{
  // Writes every setting under its key (the recipient top level, the format only with Config::zte); severity
  // objects {enabled, window (one window) or windows (more), gatherS, repeatS, dailyCap}, codes only the changed ones
  // {enabled, severity}.
  static void to_json(const Settings &settings, const Keys &keys, JsonObject out)
  {
    detail::settings_to_json(settings, keys, kConfig.windows, kConfig.zte, out);
  }
  // Reads a stored object key by key: a refused key keeps its default and is reported to `refused` (may be nullptr);
  // returns the number refused. Without the recipient key the recipient is migrated (migrated_recipient). Without
  // Config::zte a stored format key counts as refused (reported once, the generic contract stays).
  static std::size_t load_stored(JsonObjectConst stored, const Keys &keys, Settings &out,
                                 void (*refused)(const char *key))
  {
    return detail::load_settings(stored, keys, kConfig, out, refused);
  }
  // Validates a whole object over the defaults; returns the refused key, nullptr when valid (`out` then written).
  static const char *normalize(JsonObjectConst raw, const Keys &keys, Settings &out)
  {
    return key_of(detail::normalize_settings(raw, keys, kConfig, out), keys);
  }
  // Merges a request over `current` (severity objects field by field, codes replaced) and validates it; a key
  // `extra_known` accepts is left to its owner (not refused, not read). Without Config::zte the format key is unknown.
  static PatchResult patch(JsonObjectConst request, const Settings &current, const Keys &keys, Settings &out,
                           KnownKey extra_known = nullptr)
  {
    return detail::patch_settings(request, current, keys, kConfig, out, extra_known);
  }
  // A whole settings object (a product backup) over the defaults instead of `current`: a missing key takes its
  // default, only the zone of `current` stays; the same checks and refusals as patch(), except that without
  // Config::zte a format key is dropped (a backup of a private build).
  static PatchResult replace(JsonObjectConst full, const Settings &current, const Keys &keys, Settings &out,
                             KnownKey extra_known = nullptr)
  {
    return detail::replace_settings(full, current, keys, kConfig, out, extra_known);
  }
};

} // namespace notify
