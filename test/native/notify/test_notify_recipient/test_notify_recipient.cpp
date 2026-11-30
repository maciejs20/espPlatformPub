// Tests of lib/notify/notify_api, the one recipient (notify_recipient_json.cpp, since 0.47.0): the top-level key in
// to_json, normalize, load_stored, patch and replace, the migration of settings stored with per-severity recipients,
// and keys_valid(). Config A = kConfigA of notify_fixture.h.
// Run: pio test -e native -f native/notify/test_notify_recipient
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

using ApiA = Api<kConfigA>;

// Refused keys reported by load_stored.
std::vector<std::string> s_refused;

// Records a refused stored key.
void note_refused(const char *key)
{
  s_refused.emplace_back(key);
}

// The settings JSON text of `settings` under config A.
std::string json(const Settings &settings)
{
  return json_of<JsonObject>([&](JsonObject out) { ApiA::to_json(settings, kKeys, out); });
}

// Parses `text` into `doc` as an object.
JsonObjectConst parse(JsonDocument &doc, const std::string &text)
{
  deserializeJson(doc, text);
  return doc.as<JsonObjectConst>();
}

// The recipient load_stored reads from `text` (refusals go to s_refused).
std::string loaded(const std::string &text)
{
  JsonDocument doc;
  Settings out;
  ApiA::load_stored(parse(doc, text), kKeys, out, note_refused);
  return out.recipient;
}

// A stored object of the old form with the given per-severity recipients (nullptr = member absent).
std::string old_form(const char *critical, const char *error, const char *warning)
{
  std::string text = "{\"levels\":{";
  const char *values[] = { critical, error, warning };
  const char *names[] = { "critical", "error", "warning" };
  for (int i = 0; i < 3; ++i)
  {
    text += std::string(i == 0 ? "" : ",") + "\"" + names[i] + "\":{";
    if (values[i] != nullptr)
    {
      text += std::string("\"recipient\":\"") + values[i] + "\"";
    }
    text += "}";
  }
  return text + "}}";
}

// The refused key of a config A patch of `request` ("" when accepted); `out` gets the result.
std::string refused(const std::string &request, Settings &out)
{
  JsonDocument doc;
  const PatchResult result = ApiA::patch(parse(doc, request), defaults(kConfigA), kKeys, out);
  return result.ok ? "" : result.field;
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

// to_json writes the recipient at the top level and no recipient in a severity object.
void test_to_json_shape()
{
  Settings settings = defaults(kConfigA);
  settings.recipient = "ops";
  const std::string text = json(settings);
  TEST_ASSERT_TRUE(text.find("\"parts\":1,\"to\":\"ops\",\"levels\"") != std::string::npos);
  TEST_ASSERT_EQUAL_size_t(std::string::npos, text.find("\"recipient\""));
}

// normalize: trimmed and lower case; 32 characters accepted, 33 and a bad id or type refused as the recipient key.
void test_normalize_limits()
{
  Settings out;
  TEST_ASSERT_EQUAL_STRING("", refused("{\"to\":\" Ops_1 \"}", out).c_str());
  TEST_ASSERT_EQUAL_STRING("ops_1", out.recipient.c_str());
  const std::string at(32, 'a');
  TEST_ASSERT_EQUAL_STRING("", refused("{\"to\":\"" + at + "\"}", out).c_str());
  TEST_ASSERT_EQUAL_STRING(at.c_str(), out.recipient.c_str());
  TEST_ASSERT_EQUAL_STRING("to", refused("{\"to\":\"" + at + "a\"}", out).c_str());
  TEST_ASSERT_EQUAL_STRING("to", refused("{\"to\":\"a b\"}", out).c_str());
  TEST_ASSERT_EQUAL_STRING("to", refused("{\"to\":1}", out).c_str());
  TEST_ASSERT_EQUAL_STRING("", refused("{\"to\":\"  \"}", out).c_str());
  TEST_ASSERT_EQUAL_STRING("", out.recipient.c_str());
  JsonDocument doc;
  TEST_ASSERT_EQUAL_STRING("to", ApiA::normalize(parse(doc, "{\"to\":\"A B\"}"), kKeys, out));
  TEST_ASSERT_EQUAL_STRING(kTestRefusedRecipient, refusal_text(Field::Recipient, 1));
  TEST_ASSERT_EQUAL_STRING("to", key_of(Field::Recipient, kKeys));
}

// Migration table: the first valid old recipient of critical, error, warning; none gives "".
void test_migration_table()
{
  TEST_ASSERT_EQUAL_STRING("crit", loaded(old_form("crit", "", "")).c_str());
  TEST_ASSERT_EQUAL_STRING("warn", loaded(old_form(nullptr, nullptr, " WARN ")).c_str());
  TEST_ASSERT_EQUAL_STRING("warn", loaded(old_form("", "a b", "warn")).c_str());
  TEST_ASSERT_EQUAL_STRING("", loaded(old_form("", "", "")).c_str());
  TEST_ASSERT_EQUAL_STRING("", loaded("{}").c_str());
  TEST_ASSERT_EQUAL_STRING("", loaded("{\"levels\":{\"critical\":{\"recipient\":5}}}").c_str());
  TEST_ASSERT_TRUE(s_refused.empty());
}

// A present top-level recipient wins over the old members; a refused one gives "" and is counted, no fallback.
void test_migration_top_level()
{
  const std::string old = old_form("crit", "", "");
  TEST_ASSERT_EQUAL_STRING("top", loaded("{\"to\":\"top\"," + old.substr(1)).c_str());
  TEST_ASSERT_EQUAL_STRING("", loaded("{\"to\":\"\"," + old.substr(1)).c_str());
  TEST_ASSERT_TRUE(s_refused.empty());
  JsonDocument doc;
  Settings out;
  TEST_ASSERT_EQUAL_UINT32(1, ApiA::load_stored(parse(doc, "{\"to\":\"a b\"," + old.substr(1)), kKeys, out,
                                                note_refused));
  TEST_ASSERT_EQUAL_STRING("", out.recipient.c_str());
  TEST_ASSERT_EQUAL_size_t(1, s_refused.size());
  TEST_ASSERT_EQUAL_STRING("to", s_refused[0].c_str());
}

// The old members are never refused by normalize or load_stored and the other severity fields still load.
void test_old_members_ignored()
{
  const std::string old = "{\"levels\":{\"error\":{\"recipient\":\"ops\",\"dailyCap\":7}}}";
  JsonDocument doc;
  Settings out;
  TEST_ASSERT_NULL(ApiA::normalize(parse(doc, old), kKeys, out));
  TEST_ASSERT_EQUAL_STRING("ops", out.recipient.c_str());
  TEST_ASSERT_EQUAL_UINT16(7, out.severities[1].daily_cap);
  TEST_ASSERT_EQUAL_UINT32(0, ApiA::load_stored(parse(doc, old), kKeys, out, note_refused));
  TEST_ASSERT_EQUAL_UINT16(7, out.severities[1].daily_cap);
}

// replace of an old backup migrates the recipient and accepts the old members.
void test_replace_old_backup()
{
  JsonDocument doc;
  Settings out;
  const PatchResult result = ApiA::replace(parse(doc, old_form("", "err", "warn")), defaults(kConfigA), kKeys, out);
  TEST_ASSERT_TRUE(result.ok);
  TEST_ASSERT_EQUAL_STRING("err", out.recipient.c_str());
  TEST_ASSERT_TRUE(ApiA::replace(parse(doc, "{\"to\":\"x\"," + old_form("crit", "", "").substr(1)),
                                 defaults(kConfigA), kKeys, out)
                       .ok);
  TEST_ASSERT_EQUAL_STRING("x", out.recipient.c_str());
}

// Round trip: settings with a recipient saved, loaded by a fresh read, give the same JSON.
void test_round_trip()
{
  Settings settings = defaults(kConfigA);
  settings.recipient = "night_1";
  const std::string text = json(settings);
  JsonDocument doc;
  Settings out;
  TEST_ASSERT_EQUAL_UINT32(0, ApiA::load_stored(parse(doc, text), kKeys, out, note_refused));
  TEST_ASSERT_EQUAL_STRING(text.c_str(), json(out).c_str());
}

// keys_valid: true for distinct non-empty keys; false for a null, an empty or a duplicate key.
void test_keys_valid()
{
  static_assert(keys_valid(kKeys));
  constexpr Keys kNull = { "on", "topic", "label", "cap", "parts", "levels", "picks", "answer", nullptr, "format" };
  constexpr Keys kEmpty = { "on", "", "label", "cap", "parts", "levels", "picks", "answer", "to", "format" };
  constexpr Keys kTwice = { "on", "topic", "label", "cap", "parts", "levels", "picks", "answer", "on", "format" };
  static_assert(!keys_valid(kNull));
  static_assert(!keys_valid(kEmpty));
  static_assert(!keys_valid(kTwice));
  TEST_ASSERT_TRUE(keys_valid(kKeys));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_to_json_shape);
  RUN_TEST(test_normalize_limits);
  RUN_TEST(test_migration_table);
  RUN_TEST(test_migration_top_level);
  RUN_TEST(test_old_members_ignored);
  RUN_TEST(test_replace_old_backup);
  RUN_TEST(test_round_trip);
  RUN_TEST(test_keys_valid);
  return UNITY_END();
}
