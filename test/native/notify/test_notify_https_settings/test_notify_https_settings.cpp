// Native tests of lib/notify/notify_https channel settings (https_settings, https_number): the merge of a settings
// request (the secret rule: kept on an empty field, dropped by `<key>Clear`), the public form (every protected value,
// the number too, only as `<key>Set`), the start's key-by-key load of stored settings, the split of the settings file
// and the protected values of NVS, the connection check body and the number policy, against the Node vectors where
// they exist. Key names: the source's (fixtures/notify_https_test_util.h).
// Run with: pio test -e native -f native/notify/test_notify_https_settings

#include <unity.h>

#include <ArduinoJson.h>

#include <optional>
#include <string>
#include <vector>

#include "https_api.h"
#include "https_number.h"
#include "https_settings.h"
#include "notify_https_fake_store.h"
#include "notify_https_test_util.h"
#include "notify_https_vectors.h"

using namespace notify::https;
using test_support::kVectorKeys;

namespace
{

// Keys reported refused by load_stored.
std::vector<std::string> s_refused;

// Collects a refused key.
void note_refused(const char *key)
{
  s_refused.emplace_back(key);
}

// The settings JSON as text.
std::string text_of(const ChannelSettings &settings)
{
  JsonDocument doc;
  to_json(settings, kVectorKeys, doc.to<JsonObject>());
  std::string text;
  serializeJson(doc, text);
  return text;
}

// A parsed request.
JsonDocument json(const char *text)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE(deserializeJson(doc, text) == DeserializationError::Ok);
  return doc;
}

// An invented Pushover key of the format (30 letters and digits).
constexpr const char *kKey = "a1B2c3D4e5F6g7H8i9J0k1L2m3N4o5";

// Settings with every channel key set.
ChannelSettings channel_settings()
{
  ChannelSettings settings;
  settings.channel = Channel::Szybkisms;
  settings.szybkisms_token = "tok-1";
  settings.szybkisms_number = "+48600000001";
  settings.szybkisms_type = 3;
  settings.szybkisms_sender = "Dom 1";
  settings.szybkisms_sandbox = true;
  settings.pushover_token = kKey;
  settings.pushover_user = "A1B2C3D4E5F6G7H8I9J0K1L2M3N4O5";
  return settings;
}

// What a device stores of `settings`: the settings file as text, the protected values in `store`.
std::string stored_split(const ChannelSettings &settings, test_support::FakeProtectedStore &store)
{
  JsonDocument file;
  file_json(settings, kVectorKeys, file.to<JsonObject>());
  std::string text;
  serializeJson(file, text);
  store.save(protected_values(settings));
  return text;
}

// What a start reads from the settings file `text` and `store`; the test fails on a refused key.
ChannelSettings started_from(const std::string &text, const test_support::FakeProtectedStore &store)
{
  JsonDocument file = json(text.c_str());
  merge_protected(file.as<JsonObject>(), store.load(), kVectorKeys);
  ChannelSettings settings;
  TEST_ASSERT_EQUAL_size_t(0, load_stored(file.as<JsonObjectConst>(), kVectorKeys, settings, note_refused));
  return settings;
}

// The result of a patch of `request` over `current`; the test fails when it is refused.
ChannelSettings patched(const char *request, const ChannelSettings &current)
{
  const JsonDocument doc = json(request);
  ChannelSettings out;
  const PatchResult result = patch(doc.as<JsonObjectConst>(), current, kVectorKeys, out);
  TEST_ASSERT_TRUE_MESSAGE(result.ok, result.field.c_str());
  return out;
}

// The refused field of a patch of `request` over `current` ("" when accepted).
std::string refused_by(const char *request, const ChannelSettings &current)
{
  const JsonDocument doc = json(request);
  ChannelSettings out;
  return patch(doc.as<JsonObjectConst>(), current, kVectorKeys, out).field;
}

} // namespace

// Clears the refused keys.
void setUp()
{
  s_refused.clear();
}

// Nothing to remove.
void tearDown()
{
}

// The defaults: MQTT, type 1, no sandbox, every text empty, in the source's key order.
void test_channel_defaults()
{
  const ChannelSettings settings;
  TEST_ASSERT_TRUE(settings.channel == Channel::Mqtt);
  TEST_ASSERT_EQUAL_UINT8(1, settings.szybkisms_type);
  TEST_ASSERT_FALSE(settings.szybkisms_sandbox);
  TEST_ASSERT_EQUAL_STRING(R"({"smsChannel":"mqtt","smsSzybkismsToken":"",)"
                           R"("smsSzybkismsNumber":"","smsSzybkismsType":1,"smsSzybkismsSender":"",)"
                           R"("smsSzybkismsSandbox":false,)"
                           R"("smsPushoverToken":"","smsPushoverUser":""})",
                           text_of(settings).c_str());
}

// A number typed as `600 000 001`, `0048600000001` or `+48 600-000-001` is stored as `+48600000001`; `700000001` and
// a foreign number are refused naming smsSzybkismsNumber, and nothing changes (Task 2 `normalizes and refuses
// numbers`).
void test_patch_normalizes_and_refuses_numbers()
{
  for (const char *typed : { R"({"smsSzybkismsNumber":"600 000 001"})", R"({"smsSzybkismsNumber":"0048600000001"})",
                             R"({"smsSzybkismsNumber":"+48 600-000-001"})" })
  {
    TEST_ASSERT_EQUAL_STRING_MESSAGE("+48600000001", patched(typed, ChannelSettings{}).szybkisms_number.c_str(), typed);
  }
  for (const char *refused : { R"({"smsSzybkismsNumber":"700000001"})", R"({"smsSzybkismsNumber":"+44600000001"})" })
  {
    const JsonDocument doc = json(refused);
    ChannelSettings out;
    const PatchResult result = patch(doc.as<JsonObjectConst>(), channel_settings(), kVectorKeys, out);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("smsSzybkismsNumber", result.field.c_str(), refused);
    TEST_ASSERT_FALSE(result.ok);
    TEST_ASSERT_EQUAL_STRING("", out.szybkisms_number.c_str());
  }
  TEST_ASSERT_EQUAL_STRING("", patched(R"({"smsSzybkismsNumber":""})", channel_settings()).szybkisms_number.c_str());
}

// A secret left out or sent empty keeps the stored value, a typed one replaces it (Task 2 `keeps stored secrets on an
// empty field`); the number is no secret: an empty one clears it.
void test_patch_keeps_stored_secrets_on_an_empty_field()
{
  const ChannelSettings current = channel_settings();
  ChannelSettings out = patched(R"({"smsSzybkismsToken":"","smsPushoverToken":"","smsName":"Dom"})", current);
  TEST_ASSERT_EQUAL_STRING("tok-1", out.szybkisms_token.c_str());
  TEST_ASSERT_EQUAL_STRING(kKey, out.pushover_token.c_str());
  TEST_ASSERT_EQUAL_STRING("A1B2C3D4E5F6G7H8I9J0K1L2M3N4O5", out.pushover_user.c_str());
  out = patched(R"({"smsSzybkismsToken":"tok-2","smsPushoverUser":"b1B2c3D4e5F6g7H8i9J0k1L2m3N4o5"})", current);
  TEST_ASSERT_EQUAL_STRING("tok-2", out.szybkisms_token.c_str());
  TEST_ASSERT_EQUAL_STRING("b1B2c3D4e5F6g7H8i9J0k1L2m3N4o5", out.pushover_user.c_str());
  TEST_ASSERT_EQUAL_STRING(kKey, out.pushover_token.c_str());
}

// `<key>Clear: true` drops a stored secret, also over a typed value; `false` changes nothing.
void test_patch_clears_a_secret_with_its_flag()
{
  const ChannelSettings current = channel_settings();
  ChannelSettings out =
      patched(R"({"smsSzybkismsTokenClear":true,"smsPushoverToken":"x","smsPushoverTokenClear":true})",
              current);
  TEST_ASSERT_EQUAL_STRING("", out.szybkisms_token.c_str());
  TEST_ASSERT_EQUAL_STRING("", out.pushover_token.c_str());
  TEST_ASSERT_EQUAL_STRING("A1B2C3D4E5F6G7H8I9J0K1L2M3N4O5", out.pushover_user.c_str());
  out = patched(R"({"smsPushoverUserClear":true})", current);
  TEST_ASSERT_EQUAL_STRING("", out.pushover_user.c_str());
  out = patched(R"({"smsSzybkismsTokenClear":false,"smsPushoverUserClear":false})", current);
  TEST_ASSERT_EQUAL_STRING(text_of(current).c_str(), text_of(out).c_str());
}

// A `<secret>Clear` flag that is not a boolean is refused naming the flag (Node's sms.errors.clearFlag).
void test_patch_refuses_a_flag_that_is_not_boolean()
{
  TEST_ASSERT_EQUAL_STRING("smsPushoverUserClear",
                           refused_by(R"({"smsPushoverUserClear":"yes"})", channel_settings()).c_str());
  TEST_ASSERT_EQUAL_STRING("smsSzybkismsTokenClear",
                           refused_by(R"({"smsSzybkismsTokenClear":null})", channel_settings()).c_str());
}

// A Clear flag of a key that is no secret (the number) is no channel key (notify_api refuses it as unknown); the eight
// keys and the three secret Clear flags are.
void test_patch_refuses_a_flag_of_a_key_that_is_no_secret()
{
  TEST_ASSERT_FALSE(is_key(kVectorKeys, "smsSzybkismsNumberClear"));
  TEST_ASSERT_FALSE(is_key(kVectorKeys, "smsName"));
  for (const char *key : { "smsChannel", "smsSzybkismsToken", "smsSzybkismsNumber", "smsSzybkismsType",
                           "smsSzybkismsSender", "smsSzybkismsSandbox", "smsPushoverToken", "smsPushoverUser",
                           "smsSzybkismsTokenClear", "smsPushoverTokenClear", "smsPushoverUserClear" })
  {
    TEST_ASSERT_TRUE_MESSAGE(is_key(kVectorKeys, key), key);
  }
}

// A typed secret of the wrong format is refused naming the secret.
void test_patch_refuses_a_secret_of_the_wrong_format()
{
  TEST_ASSERT_EQUAL_STRING("smsPushoverToken",
                           refused_by(R"({"smsPushoverToken":"short"})", channel_settings()).c_str());
}

// A secret that is no string (null) is refused naming the secret; it does not keep the stored one.
void test_patch_refuses_a_secret_that_is_not_text()
{
  TEST_ASSERT_EQUAL_STRING("smsSzybkismsToken",
                           refused_by(R"({"smsSzybkismsToken":null})", channel_settings()).c_str());
}

// A text with an embedded NUL is refused as Node refuses it (its patterns see the NUL), also where the text before the
// NUL alone would pass or look empty; a secret `"\u0000"` does not keep the stored one.
void test_channel_texts_refuse_an_embedded_nul()
{
  const struct
  {
    const char *request;
    const char *field;
  } cases[] = {
    { R"({"smsSzybkismsToken":"tok\u0000x"})", "smsSzybkismsToken" },
    { R"({"smsSzybkismsToken":"\u0000"})", "smsSzybkismsToken" },
    { R"({"smsSzybkismsSender":"Dom\u0000"})", "smsSzybkismsSender" },
    { R"({"smsSzybkismsNumber":"\u0000600000001"})", "smsSzybkismsNumber" },
    { R"({"smsSzybkismsNumber":"600000001\u0000"})", "smsSzybkismsNumber" },
    { R"({"smsChannel":"pushover\u0000"})", "smsChannel" },
    { R"({"smsPushoverUser":"A1B2C3D4E5F6G7H8I9J0K1L2M3N4O\u0000"})", "smsPushoverUser" },
  };
  for (const auto &item : cases)
  {
    const JsonDocument doc = json(item.request);
    ChannelSettings out;
    TEST_ASSERT_EQUAL_STRING_MESSAGE(item.field, refused_by(item.request, channel_settings()).c_str(), item.request);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(item.field, normalize(doc.as<JsonObjectConst>(), kVectorKeys, out), item.request);
  }
}

// A channel saved without its credentials is allowed (warning recipientMissing); switching back also works by the
// older MQTT channel name (the MQTT recipients are notifier settings, untouched by this patch).
void test_patch_switches_channel_without_credentials()
{
  const ChannelSettings current;
  const ChannelSettings pushover = patched(R"({"smsChannel":"pushover"})", current);
  TEST_ASSERT_TRUE(pushover.channel == Channel::Pushover);
  TEST_ASSERT_EQUAL_STRING("", pushover.pushover_token.c_str());
  const ChannelSettings back = patched(R"({"smsChannel":"ztebridge"})", pushover);
  TEST_ASSERT_TRUE(back.channel == Channel::Mqtt);
  TEST_ASSERT_TRUE(patched(R"({"smsChannel":"szybkisms"})", current).channel == Channel::Szybkisms);
}

// The public form: every protected value, the number too, is only its `<key>Set` flag whoever asks (core §7, op.
// 2026-11-25); the other keys as stored.
void test_public_settings_hide_the_secrets()
{
  JsonDocument doc;
  public_json(channel_settings(), kVectorKeys, doc.to<JsonObject>());
  std::string text;
  serializeJson(doc, text);
  TEST_ASSERT_EQUAL_STRING(R"({"smsChannel":"szybkisms","smsSzybkismsType":3,"smsSzybkismsSender":"Dom 1",)"
                           R"("smsSzybkismsSandbox":true,"smsSzybkismsTokenSet":true,"smsSzybkismsNumberSet":true,)"
                           R"("smsPushoverTokenSet":true,"smsPushoverUserSet":true})",
                           text.c_str());
  JsonDocument empty;
  public_json(ChannelSettings{}, kVectorKeys, empty.to<JsonObject>());
  text.clear();
  serializeJson(empty, text);
  TEST_ASSERT_EQUAL_STRING(R"({"smsChannel":"mqtt","smsSzybkismsType":1,"smsSzybkismsSender":"",)"
                           R"("smsSzybkismsSandbox":false,"smsSzybkismsTokenSet":false,"smsSzybkismsNumberSet":false,)"
                           R"("smsPushoverTokenSet":false,"smsPushoverUserSet":false})",
                           text.c_str());
}

// The stored file keeps every channel key, the secrets in clear: written and read again by the start's load it gives
// the same settings (file round trip of /cfg/sms_settings.json).
void test_channel_keys_file_round_trip()
{
  const ChannelSettings settings = channel_settings();
  JsonDocument file;
  to_json(settings, kVectorKeys, file.to<JsonObject>());
  std::string stored;
  serializeJson(file, stored);
  const JsonDocument read = json(stored.c_str());
  ChannelSettings again;
  TEST_ASSERT_EQUAL_size_t(0, load_stored(read.as<JsonObjectConst>(), kVectorKeys, again, note_refused));
  TEST_ASSERT_EQUAL_STRING(text_of(settings).c_str(), text_of(again).c_str());
  TEST_ASSERT_EQUAL_STRING("tok-1", again.szybkisms_token.c_str());
}

// A stored channel key that is refused at the start keeps its default and is reported, the others load (L-198).
void test_stored_channel_keys_load_key_by_key()
{
  const JsonDocument stored = json(R"({"smsChannel":"pushover","smsSzybkismsNumber":"700000001",)"
                                   R"("smsSzybkismsType":2,"smsPushoverUser":"A1B2C3D4E5F6G7H8I9J0K1L2M3N4O5"})");
  ChannelSettings out;
  TEST_ASSERT_EQUAL_size_t(2, load_stored(stored.as<JsonObjectConst>(), kVectorKeys, out, note_refused));
  TEST_ASSERT_TRUE(out.channel == Channel::Pushover);
  TEST_ASSERT_EQUAL_STRING("", out.szybkisms_number.c_str());
  TEST_ASSERT_EQUAL_UINT8(1, out.szybkisms_type);
  TEST_ASSERT_EQUAL_STRING("A1B2C3D4E5F6G7H8I9J0K1L2M3N4O5", out.pushover_user.c_str());
  TEST_ASSERT_EQUAL_STRING("smsSzybkismsNumber", s_refused[0].c_str());
  TEST_ASSERT_EQUAL_STRING("smsSzybkismsType", s_refused[1].c_str());
}

// The settings file holds every channel key but the three secrets and the number, and none of their values.
void test_settings_file_holds_no_protected_value()
{
  test_support::FakeProtectedStore store;
  const std::string text = stored_split(channel_settings(), store);
  TEST_ASSERT_EQUAL_STRING(R"({"smsChannel":"szybkisms","smsSzybkismsType":3,"smsSzybkismsSender":"Dom 1",)"
                           R"("smsSzybkismsSandbox":true})",
                           text.c_str());
  TEST_ASSERT_FALSE(holds_protected(json(text.c_str()).as<JsonObjectConst>(), kVectorKeys));
  TEST_ASSERT_EQUAL_size_t(4, store.size());
}

// The protected values survive a restart through the store, and a cleared one comes back '' with its key removed;
// the settings read back export the four values like the ones saved (the backup's `sms` part).
void test_protected_values_survive_a_restart()
{
  test_support::FakeProtectedStore store;
  const ChannelSettings saved = channel_settings();
  const ChannelSettings again = started_from(stored_split(saved, store), store);
  TEST_ASSERT_EQUAL_STRING(text_of(saved).c_str(), text_of(again).c_str());
  TEST_ASSERT_EQUAL_STRING("tok-1", again.szybkisms_token.c_str());
  TEST_ASSERT_EQUAL_STRING("+48600000001", again.szybkisms_number.c_str());
  TEST_ASSERT_EQUAL_STRING(kKey, again.pushover_token.c_str());
  TEST_ASSERT_EQUAL_STRING("A1B2C3D4E5F6G7H8I9J0K1L2M3N4O5", again.pushover_user.c_str());
  ChannelSettings cleared = again;
  cleared.szybkisms_token.clear();
  cleared.szybkisms_number.clear();
  const ChannelSettings after = started_from(stored_split(cleared, store), store);
  TEST_ASSERT_EQUAL_size_t(2, store.size());
  TEST_ASSERT_EQUAL_STRING("", after.szybkisms_token.c_str());
  TEST_ASSERT_EQUAL_STRING("", after.szybkisms_number.c_str());
  TEST_ASSERT_EQUAL_STRING(kKey, after.pushover_token.c_str());
}

// A start with an empty store and a file without the protected keys loads them as '' (a new device).
void test_missing_protected_values_load_empty()
{
  const test_support::FakeProtectedStore store;
  const ChannelSettings settings = started_from(R"({"smsChannel":"pushover"})", store);
  TEST_ASSERT_TRUE(settings.channel == Channel::Pushover);
  const ProtectedValues values = protected_values(settings);
  for (const std::optional<std::string> &value : values)
  {
    TEST_ASSERT_EQUAL_STRING("", value->c_str());
  }
}

// A file of a build before the split holds the four keys: the start loads them from the file, and after they are
// moved (store written, file written again) the file holds none and the next start reads the same settings.
void test_file_with_protected_values_moves_them()
{
  const ChannelSettings saved = channel_settings();
  JsonDocument old_file;
  to_json(saved, kVectorKeys, old_file.to<JsonObject>());
  std::string old_text;
  serializeJson(old_file, old_text);
  TEST_ASSERT_TRUE(holds_protected(old_file.as<JsonObjectConst>(), kVectorKeys));
  test_support::FakeProtectedStore store;
  const ChannelSettings first = started_from(old_text, store);
  TEST_ASSERT_EQUAL_STRING(text_of(saved).c_str(), text_of(first).c_str());
  const std::string new_text = stored_split(first, store);
  TEST_ASSERT_FALSE(holds_protected(json(new_text.c_str()).as<JsonObjectConst>(), kVectorKeys));
  TEST_ASSERT_EQUAL_STRING(text_of(saved).c_str(), text_of(started_from(new_text, store)).c_str());
}

// A value in the store wins over the same key left in the file; a key only in the file is kept.
void test_store_value_wins_over_the_file()
{
  test_support::FakeProtectedStore store;
  ProtectedValues values = { std::string("tok-new"), std::string(""), std::string(""), std::string("") };
  store.save(values);
  const ChannelSettings settings =
      started_from(R"({"smsSzybkismsToken":"tok-old","smsSzybkismsNumber":"+48600000003"})",
                   store);
  TEST_ASSERT_EQUAL_STRING("tok-new", settings.szybkisms_token.c_str());
  TEST_ASSERT_EQUAL_STRING("+48600000003", settings.szybkisms_number.c_str());
}

// Only the values that differ from the store are written: an unchanged one is absent, a cleared one present as '',
// and '' also for a key the store lacks (a read error may have hidden it).
void test_changed_protected_values()
{
  const ProtectedValues stored = { std::string("tok-1"), std::nullopt, std::string(kKey), std::nullopt };
  const ProtectedValues values = { std::string("tok-1"), std::string(""), std::string(""), std::string("u") };
  const ProtectedValues changed = changed_protected(stored, values);
  TEST_ASSERT_FALSE(changed[0].has_value());
  TEST_ASSERT_EQUAL_STRING("", changed[1]->c_str());
  TEST_ASSERT_EQUAL_STRING("", changed[2]->c_str());
  TEST_ASSERT_EQUAL_STRING("u", changed[3]->c_str());
}

// A file of a build before the split whose move to the store failed at the start (store still empty): a later save of
// the same settings, diffed against the store, writes the four values, and the next start reads them back.
void test_save_after_a_failed_move_keeps_the_values()
{
  const ChannelSettings saved = channel_settings();
  JsonDocument old_file;
  to_json(saved, kVectorKeys, old_file.to<JsonObject>());
  std::string old_text;
  serializeJson(old_file, old_text);
  test_support::FakeProtectedStore store;
  const ChannelSettings first = started_from(old_text, store);
  JsonDocument file;
  file_json(first, kVectorKeys, file.to<JsonObject>());
  std::string new_text;
  serializeJson(file, new_text);
  store.save(changed_protected(store.load(), protected_values(first)));
  TEST_ASSERT_EQUAL_size_t(4, store.size());
  TEST_ASSERT_EQUAL_STRING(text_of(saved).c_str(), text_of(started_from(new_text, store)).c_str());
}

// Channel names: the three of CHANNELS, the MQTT channel's name before 2.67.0 read as mqtt (exact), nothing else.
void test_channel_names()
{
  Channel old = Channel::Pushover;
  TEST_ASSERT_TRUE(parse_channel("ztebridge", old, kVectorKeys.old_mqtt_name));
  TEST_ASSERT_TRUE(old == Channel::Mqtt);
  TEST_ASSERT_FALSE(parse_channel("ZTEBRIDGE", old, kVectorKeys.old_mqtt_name));
  TEST_ASSERT_TRUE(parse_channel("mqtt", old));
  Channel channel = Channel::Mqtt;
  TEST_ASSERT_TRUE(parse_channel("pushover", channel));
  TEST_ASSERT_TRUE(channel == Channel::Pushover);
  TEST_ASSERT_FALSE(parse_channel("Pushover", channel));
  TEST_ASSERT_FALSE(parse_channel("", channel));
  TEST_ASSERT_TRUE(channel == Channel::Pushover);
  TEST_ASSERT_EQUAL_STRING("mqtt", channel_name(Channel::Mqtt));
  TEST_ASSERT_EQUAL_STRING("szybkisms", channel_name(Channel::Szybkisms));
  TEST_ASSERT_FALSE(parse_channel("ztebridge", old));
}

// Every number of the Node vectors is allowed in canonical form or refused with Node's reason.
void test_numbers_match_node()
{
  const JsonDocument cases = test_support::parse(notify_https_vectors::kNumbers);
  TEST_ASSERT_TRUE(cases.size() >= 40);
  for (JsonObjectConst item : cases.as<JsonArrayConst>())
  {
    const NumberCheck check = check_number(item["text"].as<const char *>());
    JsonDocument actual;
    actual["allowed"] = check.allowed;
    if (check.allowed)
    {
      actual["number"] = check.number;
    }
    else
    {
      actual["reason"] = check.reason;
    }
    test_support::expect_same(actual.as<JsonVariantConst>(), item["output"], item["text"].as<const char *>());
  }
}

namespace
{

// The result of check_body as Node's check request writes it: {channel, fields} with the channel's credentials, or
// {error, field} with the refusal text.
JsonDocument check_json(const CheckBody &checked)
{
  JsonDocument out;
  if (!checked.field.empty())
  {
    out["error"] = refusal_text(checked.field, checked.unknown, kVectorKeys);
    out["field"] = checked.field;
    return out;
  }
  out["channel"] = channel_name(checked.channel);
  JsonObject fields = out["fields"].to<JsonObject>();
  if (checked.channel == Channel::Szybkisms)
  {
    fields["smsSzybkismsToken"] = checked.szybkisms_token;
    fields["smsSzybkismsSandbox"] = checked.szybkisms_sandbox;
  }
  else
  {
    fields["smsPushoverToken"] = checked.pushover_token;
    fields["smsPushoverUser"] = checked.pushover_user;
  }
  return out;
}

// Asserts one request answer.
void assert_reply(uint16_t status, const char *text, const char *field, const notify::RequestReply &reply)
{
  TEST_ASSERT_EQUAL_UINT16(status, reply.status);
  TEST_ASSERT_EQUAL_STRING(text, reply.text);
  TEST_ASSERT_EQUAL_STRING(field, reply.field);
}

} // namespace

// Every check body of the Node vectors gives Node's channel and credentials, or its refusal text and field.
void test_check_bodies_match_node()
{
  const JsonDocument cases = test_support::parse(notify_https_vectors::kCheckBodies);
  TEST_ASSERT_EQUAL(66, cases.size());
  for (JsonObjectConst item : cases.as<JsonArrayConst>())
  {
    const ChannelSettings stored = test_support::channel_settings_of(item["settings"]);
    const JsonDocument actual = check_json(check_body(item["body"].as<JsonObjectConst>(), stored, kVectorKeys));
    std::string name;
    serializeJson(item["body"], name);
    test_support::expect_same(actual.as<JsonVariantConst>(), item["output"], name);
  }
}

// A check body: accepted, a refused key with its text and field, an unknown key with the unknown text.
void test_check_refusal()
{
  CheckBody body;
  assert_reply(200, nullptr, nullptr, check_refusal(body, kVectorKeys));
  body.field = "channel";
  assert_reply(400, refusal_text("channel", false, kVectorKeys), "channel", check_refusal(body, kVectorKeys));
  body.field = "obcy";
  body.unknown = true;
  assert_reply(400, refusal_text("obcy", true, kVectorKeys), "obcy", check_refusal(body, kVectorKeys));
  TEST_ASSERT_EQUAL_STRING("Nieznane pole ustawień powiadomień.", refusal_text("obcy", false, kVectorKeys));
  TEST_ASSERT_EQUAL_STRING("Znacznik usunięcia: wybierz tak lub nie.",
                           refusal_text("smsPushoverUserClear", false, kVectorKeys));
  TEST_ASSERT_EQUAL_STRING("Typ SMS: 1 (PRO), 3 (ECO) albo 4 (2WAY).",
                           refusal_text("smsSzybkismsType", false, kVectorKeys));
}

// The check answers: 404 before the owner's first pass, 200 for a result and for a check that did not end in time.
void test_check_reply()
{
  assert_reply(404, kNotFoundText, nullptr, check_reply(CheckReply::NoService));
  assert_reply(200, nullptr, nullptr, check_reply(CheckReply::Done));
  assert_reply(200, nullptr, nullptr, check_reply(CheckReply::Unanswered));
}

// The page member gets every channel key name and both suffixes under channelKeys; other members stay.
void test_page_channel_json()
{
  JsonDocument doc;
  JsonObject page = doc.to<JsonObject>();
  page["windows"] = 1;
  page_channel_json(kVectorKeys, page);
  std::string text;
  serializeJson(doc, text);
  TEST_ASSERT_EQUAL_STRING("{\"windows\":1,\"channelKeys\":{\"channel\":\"smsChannel\","
                           "\"szybkismsToken\":\"smsSzybkismsToken\",\"szybkismsNumber\":\"smsSzybkismsNumber\","
                           "\"szybkismsType\":\"smsSzybkismsType\",\"szybkismsSender\":\"smsSzybkismsSender\","
                           "\"szybkismsSandbox\":\"smsSzybkismsSandbox\",\"pushoverToken\":\"smsPushoverToken\","
                           "\"pushoverUser\":\"smsPushoverUser\",\"clearSuffix\":\"Clear\",\"setSuffix\":\"Set\"}}",
                           text.c_str());
}

// Runs the tests.

// A whole replace with the stored form (secrets in clear) restores every key; the round trip is equal.
void test_replace_round_trip()
{
  const ChannelSettings settings = channel_settings();
  JsonDocument full;
  to_json(settings, kVectorKeys, full.to<JsonObject>());
  ChannelSettings out;
  TEST_ASSERT_TRUE(replace(full.as<JsonObjectConst>(), kVectorKeys, out).ok);
  TEST_ASSERT_EQUAL_STRING(text_of(settings).c_str(), text_of(out).c_str());
}

// A whole replace with an empty object gives the defaults, secrets dropped (no merge over a stored value).
void test_replace_missing_keys_default()
{
  JsonDocument empty;
  ChannelSettings out = channel_settings();
  TEST_ASSERT_TRUE(replace(empty.to<JsonObject>(), kVectorKeys, out).ok);
  TEST_ASSERT_EQUAL_STRING(text_of(ChannelSettings{}).c_str(), text_of(out).c_str());
}

// A whole replace refuses an invalid key like patch() and leaves `out` unchanged.
void test_replace_refusal()
{
  const ChannelSettings before = channel_settings();
  ChannelSettings out = before;
  const JsonDocument request = json(R"({"smsSzybkismsType":99})");
  const PatchResult result = replace(request.as<JsonObjectConst>(), kVectorKeys, out);
  const PatchResult merged = patch(request.as<JsonObjectConst>(), before, kVectorKeys, out);
  TEST_ASSERT_FALSE(result.ok);
  TEST_ASSERT_EQUAL_STRING(merged.field.c_str(), result.field.c_str());
  TEST_ASSERT_EQUAL_STRING(text_of(before).c_str(), text_of(out).c_str());
}

int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_channel_defaults);
  RUN_TEST(test_patch_normalizes_and_refuses_numbers);
  RUN_TEST(test_patch_keeps_stored_secrets_on_an_empty_field);
  RUN_TEST(test_patch_clears_a_secret_with_its_flag);
  RUN_TEST(test_patch_refuses_a_flag_that_is_not_boolean);
  RUN_TEST(test_patch_refuses_a_flag_of_a_key_that_is_no_secret);
  RUN_TEST(test_patch_refuses_a_secret_of_the_wrong_format);
  RUN_TEST(test_patch_refuses_a_secret_that_is_not_text);
  RUN_TEST(test_channel_texts_refuse_an_embedded_nul);
  RUN_TEST(test_patch_switches_channel_without_credentials);
  RUN_TEST(test_public_settings_hide_the_secrets);
  RUN_TEST(test_channel_keys_file_round_trip);
  RUN_TEST(test_stored_channel_keys_load_key_by_key);
  RUN_TEST(test_settings_file_holds_no_protected_value);
  RUN_TEST(test_protected_values_survive_a_restart);
  RUN_TEST(test_missing_protected_values_load_empty);
  RUN_TEST(test_file_with_protected_values_moves_them);
  RUN_TEST(test_store_value_wins_over_the_file);
  RUN_TEST(test_changed_protected_values);
  RUN_TEST(test_save_after_a_failed_move_keeps_the_values);
  RUN_TEST(test_channel_names);
  RUN_TEST(test_numbers_match_node);
  RUN_TEST(test_check_bodies_match_node);
  RUN_TEST(test_check_refusal);
  RUN_TEST(test_check_reply);
  RUN_TEST(test_page_channel_json);
  RUN_TEST(test_replace_round_trip);
  RUN_TEST(test_replace_missing_keys_default);
  RUN_TEST(test_replace_refusal);
  return UNITY_END();
}
