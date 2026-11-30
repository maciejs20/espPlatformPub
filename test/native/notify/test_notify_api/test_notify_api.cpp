// Tests of lib/notify/notify_api: settings JSON round trip, stored load, patch ranges and refusals, catalogue JSON,
// stored file state, request replies, route access with web_session::decide() and the status body composition.
// Config A = one window (kConfigA), config B = four windows (kConfigB) of notify_fixture.h, both as in a public build
// (no zteBridge format, so no format key; the private form is in test_notify_mqtt_format).
// Run: pio test -e native -f native/notify/test_notify_api
#include <unity.h>

#include <ArduinoJson.h>

#include <string>
#include <vector>

#include "notify_api.h"
#include "notify_transport_fixture.h"

using namespace fixture;

namespace
{

// Key names of the fixture product.
constexpr Keys kKeys = { "on", "topic", "label", "cap", "parts", "levels", "picks", "answer", "to", "format" };

// Route paths of the fixture product.
constexpr Routes kRoutes = { "/s", "/c", "/p", "/t", "/k" };

// The page member text of a 1-window product without channels (config A).
const std::string kPageA =
    "{\"windows\":1,\"budget\":false,\"recipientRequired\":true,\"logEntries\":100,\"channels\":false,"
    "\"keys\":{\"enabled\":\"on\",\"prefix\":\"topic\",\"name\":\"label\",\"dailyCap\":\"cap\","
    "\"segments\":\"parts\",\"severities\":\"levels\",\"codes\":\"picks\",\"awaitAnswer\":\"answer\","
    "\"recipient\":\"to\"},"
    "\"routes\":{\"status\":\"/s\",\"catalog\":\"/c\",\"settings\":\"/p\",\"test\":\"/t\"}}";

using ApiA = Api<kConfigA>;
using ApiB = Api<kConfigB>;

// The default settings JSON of config A.
const std::string kDefaultsA =
    "{\"on\":true,\"topic\":\"fixture\",\"label\":\"Fixture\",\"cap\":15,\"parts\":1,\"to\":\"\",\"levels\":{"
    "\"critical\":{\"enabled\":true,\"window\":\"00:00-24:00\",\"gatherS\":60,\"repeatS\":7200,"
    "\"dailyCap\":10},"
    "\"error\":{\"enabled\":true,\"window\":\"07:00-22:00\",\"gatherS\":300,\"repeatS\":28800,"
    "\"dailyCap\":5},"
    "\"warning\":{\"enabled\":true,\"window\":\"08:00-20:00\",\"gatherS\":900,\"repeatS\":0,"
    "\"dailyCap\":3}},\"picks\":{},\"answer\":false}";

// Refused keys reported by load_stored.
std::vector<std::string> s_refused;

// Records a refused stored key.
void note_refused(const char *key)
{
  s_refused.emplace_back(key);
}

// The settings JSON text of `settings` under config A or B.
template <typename A> std::string json(const Settings &settings)
{
  return json_of<JsonObject>([&](JsonObject out) { A::to_json(settings, kKeys, out); });
}

// Parses `text` into `doc` as an object.
JsonObjectConst parse(JsonDocument &doc, const std::string &text)
{
  deserializeJson(doc, text);
  return doc.as<JsonObjectConst>();
}

// Patches config A defaults with `request`; `out` gets the result.
template <typename A, const Config &kConfig> PatchResult patch(const std::string &request, Settings &out)
{
  JsonDocument doc;
  return A::patch(parse(doc, request), defaults(kConfig), kKeys, out);
}

// Patch of config A; true when accepted.
bool accepts_a(const std::string &request)
{
  Settings out;
  return patch<ApiA, kConfigA>(request, out).ok;
}

// Patch of config B; true when accepted.
bool accepts_b(const std::string &request)
{
  Settings out;
  return patch<ApiB, kConfigB>(request, out).ok;
}

// The refused key of a config A patch ("" when accepted).
std::string refused_a(const std::string &request)
{
  Settings out;
  const PatchResult result = patch<ApiA, kConfigA>(request, out);
  return result.ok ? "" : result.field;
}

// One severity field request of config A.
std::string level(const char *severity, const std::string &field)
{
  return std::string("{\"levels\":{\"") + severity + "\":{" + field + "}}}";
}

} // namespace

// Clears the refused keys.
void setUp()
{
  s_refused.clear();
}

// Nothing to clean up.
void tearDown()
{
}

// Defaults of config A as JSON exactly, and back through load_stored equal.
void test_round_trip_defaults()
{
  const Settings base = defaults(kConfigA);
  TEST_ASSERT_EQUAL_STRING(kDefaultsA.c_str(), json<ApiA>(base).c_str());
  JsonDocument doc;
  Settings loaded;
  TEST_ASSERT_EQUAL_UINT32(0, ApiA::load_stored(parse(doc, kDefaultsA), kKeys, loaded, note_refused));
  TEST_ASSERT_EQUAL_STRING(kDefaultsA.c_str(), json<ApiA>(loaded).c_str());
}

// Config B writes the list `windows` and reads it back.
void test_round_trip_windows_b()
{
  Settings settings = defaults(kConfigB);
  settings.severities[0].windows[1] = { 22 * 60, 6 * 60 };
  settings.severities[0].window_count = 2;
  const std::string text = json<ApiB>(settings);
  TEST_ASSERT_TRUE(text.find("\"windows\":[\"00:00-24:00\",\"22:00-06:00\"]") != std::string::npos);
  TEST_ASSERT_TRUE(text.find("\"window\":") == std::string::npos);
  JsonDocument doc;
  Settings loaded;
  ApiB::load_stored(parse(doc, text), kKeys, loaded, nullptr);
  TEST_ASSERT_EQUAL_STRING(text.c_str(), json<ApiB>(loaded).c_str());
}

// A stored file with one bad key keeps the others and reports the bad one.
void test_load_one_bad_key()
{
  JsonDocument doc;
  Settings loaded;
  const std::size_t count =
      ApiA::load_stored(parse(doc, "{\"cap\":500,\"parts\":3,\"label\":\"Dom\",\"x\":1}"), kKeys, loaded, note_refused);
  TEST_ASSERT_EQUAL_UINT32(1, count);
  TEST_ASSERT_EQUAL_UINT32(1, s_refused.size());
  TEST_ASSERT_EQUAL_STRING("cap", s_refused[0].c_str());
  TEST_ASSERT_EQUAL_UINT16(15, loaded.daily_cap);
  TEST_ASSERT_EQUAL_UINT8(3, loaded.segments);
  TEST_ASSERT_EQUAL_STRING("Dom", loaded.name.c_str());
}

// A stored list `windows` on config A reads its first element.
void test_load_windows_on_a()
{
  JsonDocument doc;
  Settings loaded;
  ApiA::load_stored(parse(doc, level("error", "\"windows\":[\"06:00-23:00\",\"01:00-02:00\"]")), kKeys, loaded,
                    nullptr);
  TEST_ASSERT_EQUAL_UINT16(6 * 60, loaded.severities[1].windows[0].start);
  TEST_ASSERT_EQUAL_UINT8(1, loaded.severities[1].window_count);
}

// normalize names the refused key or nullptr.
void test_normalize()
{
  JsonDocument doc;
  Settings out;
  TEST_ASSERT_NULL(ApiA::normalize(parse(doc, "{}"), kKeys, out));
  TEST_ASSERT_EQUAL_STRING("answer", ApiA::normalize(parse(doc, "{\"answer\":1}"), kKeys, out));
  TEST_ASSERT_EQUAL_STRING("on", ApiA::normalize(parse(doc, "{\"on\":\"yes\"}"), kKeys, out));
}

// Gather window 0 / 3600 accepted, 3601 refused.
void test_patch_gather_range()
{
  TEST_ASSERT_TRUE(accepts_a(level("critical", "\"gatherS\":0")));
  TEST_ASSERT_TRUE(accepts_a(level("critical", "\"gatherS\":3600")));
  TEST_ASSERT_EQUAL_STRING("levels", refused_a(level("critical", "\"gatherS\":3601")).c_str());
}

// Repeat 0, 900 and 604800 accepted; 899 and 604801 refused.
void test_patch_repeat_range()
{
  TEST_ASSERT_TRUE(accepts_a(level("error", "\"repeatS\":0")));
  TEST_ASSERT_FALSE(accepts_a(level("error", "\"repeatS\":899")));
  TEST_ASSERT_TRUE(accepts_a(level("error", "\"repeatS\":900")));
  TEST_ASSERT_TRUE(accepts_a(level("error", "\"repeatS\":604800")));
  TEST_ASSERT_FALSE(accepts_a(level("error", "\"repeatS\":604801")));
}

// Severity cap 50 / 51, global cap 100 / 101.
void test_patch_caps()
{
  TEST_ASSERT_TRUE(accepts_a(level("warning", "\"dailyCap\":50")));
  TEST_ASSERT_FALSE(accepts_a(level("warning", "\"dailyCap\":51")));
  TEST_ASSERT_TRUE(accepts_a("{\"cap\":100}"));
  TEST_ASSERT_EQUAL_STRING("cap", refused_a("{\"cap\":101}").c_str());
  TEST_ASSERT_EQUAL_STRING("cap", refused_a("{\"cap\":1.5}").c_str());
}

// Segments 0 / 6 refused, 1 / 5 accepted.
void test_patch_segments()
{
  TEST_ASSERT_EQUAL_STRING("parts", refused_a("{\"parts\":0}").c_str());
  TEST_ASSERT_TRUE(accepts_a("{\"parts\":1}"));
  TEST_ASSERT_TRUE(accepts_a("{\"parts\":5}"));
  TEST_ASSERT_EQUAL_STRING("parts", refused_a("{\"parts\":6}").c_str());
}

// Name of 20 characters (Polish letters count once) accepted and trimmed, 21 refused, blank or control refused.
void test_patch_name()
{
  Settings out;
  TEST_ASSERT_TRUE((patch<ApiA, kConfigA>("{\"label\":\"  ąąąąąąąąąąąąąąąąąąąą \"}", out).ok));
  TEST_ASSERT_EQUAL_STRING("ąąąąąąąąąąąąąąąąąąąą", out.name.c_str());
  TEST_ASSERT_EQUAL_STRING("label", refused_a("{\"label\":\"aaaaaaaaaaaaaaaaaaaaa\"}").c_str());
  TEST_ASSERT_EQUAL_STRING("label", refused_a("{\"label\":\"   \"}").c_str());
  TEST_ASSERT_EQUAL_STRING("label", refused_a("{\"label\":\"a\\u0007b\"}").c_str());
  TEST_ASSERT_EQUAL_STRING("label", refused_a("{\"label\":3}").c_str());
}

// Prefix of 47 accepted, 48 or a bad character refused, "" takes the default.
void test_patch_prefix()
{
  const std::string p47(47, 'a');
  Settings out;
  TEST_ASSERT_TRUE((patch<ApiA, kConfigA>("{\"topic\":\"" + p47 + "\"}", out).ok));
  TEST_ASSERT_EQUAL_STRING(p47.c_str(), out.prefix.c_str());
  TEST_ASSERT_EQUAL_STRING("topic", refused_a("{\"topic\":\"" + p47 + "a\"}").c_str());
  TEST_ASSERT_EQUAL_STRING("topic", refused_a("{\"topic\":\"a b\"}").c_str());
  TEST_ASSERT_EQUAL_STRING("topic", refused_a("{\"topic\":7}").c_str());
  TEST_ASSERT_TRUE((patch<ApiA, kConfigA>("{\"topic\":\"\"}", out).ok));
  TEST_ASSERT_EQUAL_STRING("fixture", out.prefix.c_str());
}

// Config B: windows lists of 0 and 5 refused, 1 and 4 accepted; a single `window` string read as one.
void test_patch_windows_b()
{
  const char *w = "\"07:00-08:00\"";
  TEST_ASSERT_FALSE(accepts_b(level("error", "\"windows\":[]")));
  TEST_ASSERT_TRUE(accepts_b(level("error", std::string("\"windows\":[") + w + "]")));
  TEST_ASSERT_TRUE(accepts_b(level("error", std::string("\"windows\":[") + w + "," + w + "," + w + "," + w + "]")));
  TEST_ASSERT_FALSE(
      accepts_b(level("error", std::string("\"windows\":[") + w + "," + w + "," + w + "," + w + "," + w + "]")));
  TEST_ASSERT_FALSE(accepts_b(level("error", "\"windows\":\"07:00-08:00\"")));
  TEST_ASSERT_FALSE(accepts_b(level("error", "\"windows\":[7]")));
  Settings out;
  TEST_ASSERT_TRUE((patch<ApiB, kConfigB>(level("error", "\"window\":\"09:00-10:00\""), out).ok));
  TEST_ASSERT_EQUAL_UINT8(1, out.severities[1].window_count);
  TEST_ASSERT_EQUAL_UINT16(9 * 60, out.severities[1].windows[0].start);
}

// Config A: the `window` string, over midnight accepted; a bad window and the list `windows` refused.
void test_patch_window_a()
{
  Settings out;
  TEST_ASSERT_TRUE((patch<ApiA, kConfigA>(level("warning", "\"window\":\"22:00-06:00\""), out).ok));
  TEST_ASSERT_EQUAL_UINT16(22 * 60, out.severities[2].windows[0].start);
  TEST_ASSERT_EQUAL_UINT16(6 * 60, out.severities[2].windows[0].end);
  TEST_ASSERT_EQUAL_STRING("levels", refused_a(level("warning", "\"window\":\"25:00-06:00\"")).c_str());
  TEST_ASSERT_EQUAL_STRING("levels", refused_a(level("warning", "\"window\":5")).c_str());
  JsonDocument doc;
  const PatchResult result =
      ApiA::patch(parse(doc, level("warning", "\"windows\":[\"01:00-02:00\"]")), defaults(kConfigA), kKeys, out);
  TEST_ASSERT_TRUE(result.kind == Field::Unknown);
  TEST_ASSERT_EQUAL_STRING("levels", result.field);
}

// A severity object has no recipient since 0.47.0: a patch naming one is refused as unknown.
void test_patch_severity_recipient_unknown()
{
  Settings out;
  JsonDocument doc;
  const PatchResult result =
      ApiA::patch(parse(doc, level("critical", "\"recipient\":\"ops\"")), defaults(kConfigA), kKeys, out);
  TEST_ASSERT_TRUE(result.kind == Field::Unknown);
  TEST_ASSERT_EQUAL_STRING("levels", result.field);
}

// A severity request merges over the current fields: unchanged fields keep their current values.
void test_patch_merges_severity()
{
  Settings current = defaults(kConfigA);
  current.severities[1].daily_cap = 7;
  JsonDocument doc;
  Settings out;
  TEST_ASSERT_TRUE(ApiA::patch(parse(doc, level("error", "\"gatherS\":10")), current, kKeys, out).ok);
  TEST_ASSERT_EQUAL_UINT16(7, out.severities[1].daily_cap);
  TEST_ASSERT_EQUAL_UINT32(10, out.severities[1].gather_s);
}

// An unknown key, an unknown severity field, an unknown severity and wrong types are refused with their field.
void test_patch_unknown_and_types()
{
  Settings out;
  JsonDocument doc;
  PatchResult result = ApiA::patch(parse(doc, "{\"other\":1}"), defaults(kConfigA), kKeys, out);
  TEST_ASSERT_TRUE(result.kind == Field::Unknown);
  TEST_ASSERT_EQUAL_STRING("other", result.field);
  result = ApiA::patch(parse(doc, level("error", "\"x\":1")), defaults(kConfigA), kKeys, out);
  TEST_ASSERT_TRUE(result.kind == Field::Unknown);
  TEST_ASSERT_EQUAL_STRING("levels", result.field);
  TEST_ASSERT_EQUAL_STRING("levels", refused_a("{\"levels\":{\"info\":{}}}").c_str());
  TEST_ASSERT_EQUAL_STRING("levels", refused_a("{\"levels\":[]}").c_str());
  TEST_ASSERT_EQUAL_STRING("levels", refused_a("{\"levels\":{\"error\":5}}").c_str());
  TEST_ASSERT_EQUAL_STRING("levels", refused_a(level("error", "\"enabled\":1")).c_str());
  TEST_ASSERT_EQUAL_STRING("on", refused_a("{\"on\":1}").c_str());
  TEST_ASSERT_EQUAL_STRING("picks", refused_a("{\"picks\":[]}").c_str());
  TEST_ASSERT_EQUAL_STRING("answer", refused_a("{\"answer\":\"y\"}").c_str());
}

namespace
{

// The extra keys of the next test: `chan` and `chanClear` belong to another part of the settings.
bool chan_key(std::string_view key)
{
  return key == "chan" || key == "chanClear";
}

} // namespace

// A key the `extra_known` predicate accepts is neither refused as unknown nor read; without it the key is unknown.
void test_patch_extra_known_keys()
{
  Settings out;
  JsonDocument doc;
  PatchResult result =
      ApiA::patch(parse(doc, "{\"chan\":\"x\",\"chanClear\":5,\"cap\":7}"), defaults(kConfigA), kKeys, out, chan_key);
  TEST_ASSERT_TRUE(result.ok);
  TEST_ASSERT_EQUAL_UINT16(7, out.daily_cap);
  result = ApiA::patch(parse(doc, "{\"chan\":\"x\",\"other\":1}"), defaults(kConfigA), kKeys, out, chan_key);
  TEST_ASSERT_TRUE(result.kind == Field::Unknown);
  TEST_ASSERT_EQUAL_STRING("other", result.field);
  result = ApiA::patch(parse(doc, "{\"chan\":\"x\"}"), defaults(kConfigA), kKeys, out);
  TEST_ASSERT_TRUE(result.kind == Field::Unknown);
  TEST_ASSERT_EQUAL_STRING("chan", result.field);
}


// A whole replace with the stored form of changed settings gives the same settings back (backup round trip).
void test_replace_round_trip()
{
  Settings settings = defaults(kConfigA);
  settings.daily_cap = 9;
  settings.severities[1].gather_s = 30;
  settings.await_answer = true;
  JsonDocument doc;
  Settings out;
  TEST_ASSERT_TRUE(ApiA::replace(parse(doc, json<ApiA>(settings)), defaults(kConfigA), kKeys, out).ok);
  TEST_ASSERT_EQUAL_STRING(json<ApiA>(settings).c_str(), json<ApiA>(out).c_str());
}

// A whole replace does not merge over `current`: missing keys and severity fields take their defaults.
void test_replace_missing_keys_default()
{
  Settings current = defaults(kConfigA);
  current.daily_cap = 9;
  current.severities[1].daily_cap = 7;
  JsonDocument doc;
  Settings out;
  TEST_ASSERT_TRUE(ApiA::replace(parse(doc, level("error", "\"gatherS\":10")), current, kKeys, out).ok);
  Settings expected = defaults(kConfigA);
  expected.severities[1].gather_s = 10;
  TEST_ASSERT_EQUAL_STRING(json<ApiA>(expected).c_str(), json<ApiA>(out).c_str());
}

// A whole replace refuses like patch() (same field and kind), `out` unchanged; extra keys are left to their owner.
void test_replace_refusal()
{
  JsonDocument doc;
  Settings out = defaults(kConfigB);
  const PatchResult result = ApiA::replace(parse(doc, "{\"cap\":-1,\"chan\":\"x\"}"), defaults(kConfigA), kKeys,
                                           out, chan_key);
  const PatchResult merged = ApiA::patch(doc.as<JsonObjectConst>(), defaults(kConfigA), kKeys, out, chan_key);
  TEST_ASSERT_FALSE(result.ok);
  TEST_ASSERT_TRUE(result.kind == merged.kind);
  TEST_ASSERT_EQUAL_STRING(merged.field, result.field);
  TEST_ASSERT_EQUAL_STRING(json<ApiB>(defaults(kConfigB)).c_str(), json<ApiB>(out).c_str());
}

// Codes replace the stored ones; defaults dropped; unknown, hidden, never codes and bad severities refused.
void test_patch_codes()
{
  Settings current = defaults(kConfigA);
  current.codes["MODULE_LOST"] = { false, Severity::Error };
  JsonDocument doc;
  Settings out;
  const std::string request =
      "{\"picks\":{\"LINK_DOWN\":{\"severity\":\"warning\"},\"SENSOR_SLOW\":{\"enabled\":true},"
      "\"OPT_IN\":{\"enabled\":true}}}";
  TEST_ASSERT_TRUE(ApiA::patch(parse(doc, request), current, kKeys, out).ok);
  TEST_ASSERT_EQUAL_UINT32(2, out.codes.size());
  TEST_ASSERT_TRUE(out.codes.at("LINK_DOWN").severity == Severity::Warning);
  TEST_ASSERT_TRUE(out.codes.at("OPT_IN").enabled);
  TEST_ASSERT_EQUAL_STRING("picks", refused_a("{\"picks\":{\"NOPE\":{}}}").c_str());
  TEST_ASSERT_EQUAL_STRING("picks", refused_a("{\"picks\":{\"HIDDEN\":{}}}").c_str());
  TEST_ASSERT_EQUAL_STRING("picks", refused_a("{\"picks\":{\"INFO_EVENT\":{}}}").c_str());
  TEST_ASSERT_EQUAL_STRING("picks", refused_a("{\"picks\":{\"LINK_DOWN\":{\"severity\":\"never\"}}}").c_str());
  TEST_ASSERT_EQUAL_STRING("picks", refused_a("{\"picks\":{\"LINK_DOWN\":true}}").c_str());
}

// The catalogue JSON lists every entry with its default, chosen severity, switch and selectability.
void test_catalog_json()
{
  Settings settings = defaults(kConfigA);
  settings.codes["MODULE_LOST"] = { false, Severity::Warning };
  const std::string text =
      json_of<JsonArray>([&](JsonArray out) { catalog_json(kConfigA.catalogue, settings, out); });
  TEST_ASSERT_EQUAL_STRING(
      "[{\"code\":\"LINK_DOWN\",\"text\":\"brak połączenia\",\"source\":\"controller\",\"severity\":\"critical\","
      "\"chosen\":\"critical\",\"enabled\":true,\"defaultEnabled\":true,\"selectable\":true},"
      "{\"code\":\"MODULE_LOST\",\"text\":\"moduł niedostępny\",\"source\":\"module\",\"severity\":\"error\","
      "\"chosen\":\"warning\",\"enabled\":false,\"defaultEnabled\":true,\"selectable\":true},"
      "{\"code\":\"SENSOR_SLOW\",\"text\":\"czujnik wolny\",\"source\":\"sensor\",\"severity\":\"warning\","
      "\"chosen\":\"warning\",\"enabled\":true,\"defaultEnabled\":true,\"selectable\":true},"
      "{\"code\":\"SENSOR_ODD\",\"text\":\"czujnik dziwny\",\"source\":\"sensor\",\"severity\":\"warning\","
      "\"chosen\":\"warning\",\"enabled\":true,\"defaultEnabled\":true,\"selectable\":true},"
      "{\"code\":\"INFO_EVENT\",\"text\":\"zdarzenie\",\"source\":\"controller\",\"severity\":\"never\","
      "\"chosen\":\"never\",\"enabled\":true,\"defaultEnabled\":true,\"selectable\":false},"
      "{\"code\":\"HIDDEN\",\"text\":\"ukryty\",\"source\":\"subsystem\",\"severity\":\"error\","
      "\"chosen\":\"error\",\"enabled\":true,\"defaultEnabled\":true,\"selectable\":false},"
      "{\"code\":\"OPT_IN\",\"text\":\"opcjonalny\",\"source\":\"subsystem\",\"severity\":\"critical\","
      "\"chosen\":\"critical\",\"enabled\":false,\"defaultEnabled\":false,\"selectable\":true}]",
      text.c_str());
}

// The file state table and the save rule.
void test_file_state_table()
{
  TEST_ASSERT_TRUE(file_state(false, false, false) == FileState::Missing);
  TEST_ASSERT_TRUE(file_state(false, true, true) == FileState::Missing);
  TEST_ASSERT_TRUE(file_state(true, false, false) == FileState::Unread);
  TEST_ASSERT_TRUE(file_state(true, true, false) == FileState::Damaged);
  TEST_ASSERT_TRUE(file_state(true, true, true) == FileState::Loaded);
  TEST_ASSERT_TRUE(save_allowed(FileState::Loaded));
  TEST_ASSERT_TRUE(save_allowed(FileState::Missing));
  TEST_ASSERT_TRUE(save_allowed(FileState::Damaged));
  TEST_ASSERT_FALSE(save_allowed(FileState::Unread));
}

// Every test reply row, the refusal mapping and the queued text.
void test_test_reply_rows()
{
  const RequestReply queued = test_reply(TestReply::Queued, kKeys);
  TEST_ASSERT_EQUAL_UINT16(200, queued.status);
  TEST_ASSERT_NULL(queued.text);
  RequestReply r = test_reply(TestReply::RefusedRecipient, kKeys);
  TEST_ASSERT_EQUAL_UINT16(400, r.status);
  TEST_ASSERT_EQUAL_STRING(kTestRefusedRecipient, r.text);
  TEST_ASSERT_EQUAL_STRING("recipient", r.field);
  r = test_reply(TestReply::RefusedCap, kKeys);
  TEST_ASSERT_EQUAL_UINT16(400, r.status);
  TEST_ASSERT_EQUAL_STRING(kTestRefusedCap, r.text);
  TEST_ASSERT_EQUAL_STRING("recipient", r.field);
  r = test_reply(TestReply::NotConfigured, kKeys);
  TEST_ASSERT_EQUAL_UINT16(400, r.status);
  TEST_ASSERT_EQUAL_STRING("Powiadomienia nie skonfigurowane", r.text);
  TEST_ASSERT_EQUAL_STRING("topic", r.field);
  r = test_reply(TestReply::NoClock, kKeys);
  TEST_ASSERT_EQUAL_UINT16(409, r.status);
  TEST_ASSERT_NULL(r.field);
  r = test_reply(TestReply::Unavailable, kKeys);
  TEST_ASSERT_EQUAL_UINT16(503, r.status);
  TEST_ASSERT_EQUAL_STRING(kTestBusyText, r.text);
  TEST_ASSERT_TRUE(test_reply_of(TestRefusal::None) == TestReply::Queued);
  TEST_ASSERT_TRUE(test_reply_of(TestRefusal::Recipient) == TestReply::RefusedRecipient);
  TEST_ASSERT_TRUE(test_reply_of(TestRefusal::Cap) == TestReply::RefusedCap);
  TEST_ASSERT_TRUE(test_reply_of(TestRefusal::NotConfigured) == TestReply::NotConfigured);
  TEST_ASSERT_EQUAL_STRING("Wysłano powiadomienie: abc", test_queued_text("abc").c_str());
}

// A save stored but not applied while a lock stayed busy (review R-20): 200 with the text that names the restart.
void test_save_reply_stored_not_applied()
{
  SaveOutcome outcome;
  outcome.saved = true;
  outcome.pending = true;
  const RequestReply reply = save_reply(outcome, 1, nullptr);
  TEST_ASSERT_EQUAL_UINT16(200, reply.status);
  TEST_ASSERT_EQUAL_STRING("Zapisano ustawienia powiadomień; zaczną działać po ponownym uruchomieniu urządzenia.",
                           reply.text);
  TEST_ASSERT_NULL(reply.field);
}

// Every save reply row, with the refusal texts by field and windows.
void test_save_reply_rows()
{
  SaveOutcome outcome;
  outcome.saved = true;
  TEST_ASSERT_EQUAL_UINT16(200, save_reply(outcome, 1, nullptr).status);
  TEST_ASSERT_EQUAL_STRING(kSavedText, save_reply(outcome, 1, nullptr).text);
  outcome = {};
  outcome.unread = true;
  TEST_ASSERT_EQUAL_UINT16(503, save_reply(outcome, 1, nullptr).status);
  TEST_ASSERT_EQUAL_STRING(kStoredNotReadText, save_reply(outcome, 1, nullptr).text);
  outcome = {};
  outcome.busy = true;
  TEST_ASSERT_EQUAL_STRING(kBusyText, save_reply(outcome, 1, nullptr).text);
  outcome = {};
  TEST_ASSERT_EQUAL_UINT16(500, save_reply(outcome, 1, nullptr).status);
  outcome.patch = { false, "levels", Field::Severities };
  RequestReply r = save_reply(outcome, 4, nullptr);
  TEST_ASSERT_EQUAL_UINT16(400, r.status);
  TEST_ASSERT_EQUAL_STRING("levels", r.field);
  TEST_ASSERT_EQUAL_STRING("Wagi: od 1 do 4 okien GG:MM-GG:MM, zbieranie 0–60 min, powtórka 0 lub 15 min–7 dni, limit 0–50.",
                           r.text);
  TEST_ASSERT_TRUE(std::string(refusal_text(Field::Severities, 1)).find("jedno okno") != std::string::npos);
  TEST_ASSERT_EQUAL_STRING("Nieznane pole ustawień powiadomień.", refusal_text(Field::Unknown, 1));
  const Field fields[] = { Field::Enabled, Field::Prefix, Field::Name,        Field::DailyCap,
                           Field::Segments, Field::Recipient, Field::Codes, Field::AwaitAnswer };
  for (const Field field : fields)
  {
    TEST_ASSERT_NOT_EQUAL(0, std::string(refusal_text(field, 1)).compare("Nieznane pole ustawień powiadomień."));
    TEST_ASSERT_NOT_NULL(key_of(field, kKeys));
  }
  TEST_ASSERT_NULL(key_of(Field::None, kKeys));
  SaveOutcome channel;
  channel.patch = { false, "chan", Field::Unknown };
  channel.refusal = "Kanał: MQTT, szybkisms.pl albo Pushover.";
  const RequestReply refused = save_reply(channel, 1, nullptr);
  TEST_ASSERT_EQUAL_UINT16(400, refused.status);
  TEST_ASSERT_EQUAL_STRING("Kanał: MQTT, szybkisms.pl albo Pushover.", refused.text);
  TEST_ASSERT_EQUAL_STRING("chan", refused.field);
}

// The access table fed to web_session::decide(): GETs open after setup, POSTs need a session and CSRF, all closed
// before setup.
void test_route_access()
{
  using web_session::Access;
  using web_session::Decision;
  using web_session::decide;
  const Access get = route_access(RouteKind::Status);
  TEST_ASSERT_TRUE(route_access(RouteKind::Catalog) == get);
  TEST_ASSERT_TRUE(decide(get, false, true, false, false) == Decision::Allow);
  TEST_ASSERT_TRUE(decide(get, false, false, false, false) == Decision::SetupRequired);
  for (const RouteKind kind : { RouteKind::Settings, RouteKind::Test })
  {
    const Access post = route_access(kind);
    TEST_ASSERT_TRUE(decide(post, true, true, false, true) == Decision::LoginRequired);
    TEST_ASSERT_TRUE(decide(post, true, true, true, false) == Decision::Forbidden);
    TEST_ASSERT_TRUE(decide(post, true, true, true, true) == Decision::Allow);
    TEST_ASSERT_TRUE(decide(post, true, false, false, true) == Decision::SetupRequired);
  }
}

// The status body: settings head in front of the state members; an empty state closes the object; bad input 0.
void test_status_compose()
{
  const std::string head = status_head(defaults(kConfigA), page_facts(kConfigA, kKeys, kRoutes, false));
  TEST_ASSERT_EQUAL_STRING(("{\"page\":" + kPageA + ",\"settings\":" + kDefaultsA + ",").c_str(), head.c_str());
  char out[1024];
  const std::string state = "{\"log\":[]}";
  std::size_t n = compose_status(head, state, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT32(status_length(head, state), n);
  TEST_ASSERT_EQUAL_STRING(("{\"page\":" + kPageA + ",\"settings\":" + kDefaultsA + ",\"log\":[]}").c_str(), std::string(out, n).c_str());
  n = compose_status(head, "{}", out, sizeof out);
  TEST_ASSERT_EQUAL_STRING(("{\"page\":" + kPageA + ",\"settings\":" + kDefaultsA + "}").c_str(), std::string(out, n).c_str());
  TEST_ASSERT_EQUAL_UINT32(0, compose_status(head, "[]", out, sizeof out));
  TEST_ASSERT_EQUAL_UINT32(0, compose_status(head, state, out, 10));
  TEST_ASSERT_EQUAL_UINT32(0, status_length(head, ""));
}

// The page member of a 1-window product without channels: no check route even when the product names one.
void test_page_json_one_window()
{
  const std::string text =
      json_of<JsonObject>([](JsonObject out) { page_json(page_facts(kConfigA, kKeys, kRoutes, false), out); });
  TEST_ASSERT_EQUAL_STRING(kPageA.c_str(), text.c_str());
}

// The page member of a 4-window product with the budget, an optional recipient and the channels: check route listed.
void test_page_json_four_windows_channels()
{
  const std::string text =
      json_of<JsonObject>([](JsonObject out) { page_json(page_facts(kConfigB, kKeys, kRoutes, true), out); });
  TEST_ASSERT_EQUAL_STRING(
      "{\"windows\":4,\"budget\":true,\"recipientRequired\":false,\"logEntries\":50,\"channels\":true,"
      "\"keys\":{\"enabled\":\"on\",\"prefix\":\"topic\",\"name\":\"label\",\"dailyCap\":\"cap\","
      "\"segments\":\"parts\",\"severities\":\"levels\",\"codes\":\"picks\",\"awaitAnswer\":\"answer\","
      "\"recipient\":\"to\"},"
      "\"routes\":{\"status\":\"/s\",\"catalog\":\"/c\",\"settings\":\"/p\",\"test\":\"/t\",\"check\":\"/k\"}}",
      text.c_str());
  constexpr Routes kNoCheck = { "/s", "/c", "/p", "/t" };
  const std::string without =
      json_of<JsonObject>([&](JsonObject out) { page_json(page_facts(kConfigB, kKeys, kNoCheck, true), out); });
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"/s\",\"catalog\":\"/c\",\"settings\":\"/p\",\"test\":\"/t\"}}",
                           without.substr(without.find("\"routes\":") + 9).c_str());
}

// Runs the tests.
// The settings body bound: the generic limit plus, per selectable code, its quoted key and the longest entry value;
// a body with every selectable code changed fits it.
void test_settings_body_max()
{
  TEST_ASSERT_EQUAL_UINT32(6, code_key_bytes("a\"b"));
  TEST_ASSERT_EQUAL_UINT32(9, code_key_bytes("a\x01"));
  constexpr std::size_t kMax = settings_body_max(kConfigA.catalogue);
  TEST_ASSERT_EQUAL_UINT32(kSettingsOtherMax + 16 + 57 + 5 * kCodeValueMax, kMax);
  JsonDocument doc;
  JsonObject codes = doc["notifyCodes"].to<JsonObject>();
  for (const CatalogEntry &entry : kConfigA.catalogue)
  {
    if (is_selectable(kConfigA.catalogue, entry.code))
    {
      JsonObject item = codes[entry.code].to<JsonObject>();
      item["enabled"] = false;
      item["severity"] = "critical";
    }
  }
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(kMax - kSettingsOtherMax, measureJson(doc));
}

int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_round_trip_defaults);
  RUN_TEST(test_round_trip_windows_b);
  RUN_TEST(test_load_one_bad_key);
  RUN_TEST(test_load_windows_on_a);
  RUN_TEST(test_normalize);
  RUN_TEST(test_patch_gather_range);
  RUN_TEST(test_patch_repeat_range);
  RUN_TEST(test_patch_caps);
  RUN_TEST(test_patch_segments);
  RUN_TEST(test_patch_name);
  RUN_TEST(test_patch_prefix);
  RUN_TEST(test_patch_windows_b);
  RUN_TEST(test_patch_window_a);
  RUN_TEST(test_patch_severity_recipient_unknown);
  RUN_TEST(test_patch_merges_severity);
  RUN_TEST(test_patch_unknown_and_types);
  RUN_TEST(test_patch_extra_known_keys);
  RUN_TEST(test_patch_codes);
  RUN_TEST(test_catalog_json);
  RUN_TEST(test_settings_body_max);
  RUN_TEST(test_file_state_table);
  RUN_TEST(test_test_reply_rows);
  RUN_TEST(test_save_reply_rows);
  RUN_TEST(test_save_reply_stored_not_applied);
  RUN_TEST(test_route_access);
  RUN_TEST(test_status_compose);
  RUN_TEST(test_page_json_one_window);
  RUN_TEST(test_page_json_four_windows_channels);
  RUN_TEST(test_replace_round_trip);
  RUN_TEST(test_replace_missing_keys_default);
  RUN_TEST(test_replace_refusal);
  return UNITY_END();
}
