// Tests of the MQTT format setting of the fault notifier (since 0.49.0): lib/notify/notify_api (the settings key in
// to_json, patch and load_stored, the default of Config::contract, refusals) and lib/notify/notify_service with
// lib/notify/notify_transport (topic, payload and answer topic of each value). Service A = zteBridge default
// (fixture kServiceA), service B = generic default (kServiceB), both with the zteBridge format of a private build;
// kServicePublic = service A in a public build (since 0.51.0, Z-983: no format setting, generic contract only).
// Run: pio test -e native -f native/notify/test_notify_mqtt_format
#include <unity.h>

#include <ArduinoJson.h>

#include <string>
#include <vector>

#include "notify_api.h"
#include "notify_service.h"
#include "notify_transport.h"
#include "notify_transport_fixture.h"

using namespace fixture;

namespace
{

// Key names of the fixture product.
constexpr Keys kKeys = { "on", "topic", "label", "cap", "parts", "levels", "picks", "answer", "to", "format" };

using ApiA = Api<kServiceA>;
using ApiB = Api<kServiceB>;
using ApiP = Api<kServicePublic>;
using ServiceA = Service<kServiceA>;
using ServiceB = Service<kServiceB>;
using ServiceP = Service<kServicePublic>;
// Routes of the page JSON tests.
constexpr Routes kRoutes = { "/s", "/c", "/p", "/t" };

// 2026-06-10 10:00 local (CEST): every default window is open.
constexpr int64_t kT0 = utc_ms(2026, 6, 10, 8, 0);

FakePort s_port;
// Refused keys reported by load_stored.
std::vector<std::string> s_refused;

// Records a refused stored key.
void note_refused(const char *key)
{
  s_refused.emplace_back(key);
}

// Parses `text` into `doc` as an object.
JsonObjectConst parse(JsonDocument &doc, const std::string &text)
{
  deserializeJson(doc, text);
  return doc.as<JsonObjectConst>();
}

// The `format` member of the settings JSON of `settings` under service B.
std::string format_of(const Settings &settings)
{
  JsonDocument doc;
  ApiB::to_json(settings, kKeys, doc.to<JsonObject>());
  return doc["format"].as<std::string>();
}

// The contract load_stored of `A` reads from `text` (refusals go to s_refused).
template <typename A> Contract loaded(const std::string &text)
{
  JsonDocument doc;
  Settings out;
  A::load_stored(parse(doc, text), kKeys, out, note_refused);
  return out.contract;
}

// Patches the defaults of service B with `request`; `out` gets the result.
PatchResult patch_b(const std::string &request, Settings &out)
{
  JsonDocument doc;
  return ApiB::patch(parse(doc, request), defaults(kServiceB), kKeys, out);
}

// Sends one LINK_DOWN critical message with `settings` and pumps it once, so its first attempt is published.
template <typename S> void publish_one(S &service, const Settings &settings)
{
  const std::vector<Fault> faults = { fault("LINK_DOWN", "c1", kT0) };
  service.step(faults, settings, kT0, 0, true);
  TEST_ASSERT_TRUE(service.step(faults, settings, kT0 + kMinute, 0, true));
  service.pump(0, kT0, true, "gw", s_port);
  TEST_ASSERT_EQUAL_UINT32(1, s_port.published.size());
}

// The settings JSON of `settings` under the public service.
std::string public_json(const Settings &settings)
{
  JsonDocument doc;
  ApiP::to_json(settings, kKeys, doc.to<JsonObject>());
  std::string text;
  serializeJson(doc, text);
  return text;
}

// The page member of `config` without channels, as text.
std::string page_text(const Config &config)
{
  JsonDocument doc;
  page_json(page_facts(config, kKeys, kRoutes, false), doc.to<JsonObject>());
  std::string text;
  serializeJson(doc, text);
  return text;
}

// The member names of the published payload `index`, in order.
std::string members(std::size_t index)
{
  JsonDocument doc;
  deserializeJson(doc, s_port.published.at(index).second);
  std::string names;
  for (JsonPairConst pair : doc.as<JsonObjectConst>())
  {
    names += std::string(names.empty() ? "" : ",") + pair.key().c_str();
  }
  return names;
}

} // namespace

// Resets the fake port and the refused keys.
void setUp()
{
  s_port = FakePort();
  s_refused.clear();
}

// Nothing to clean up.
void tearDown()
{
}

// The default is the product's Config::contract, written as `zte` or `generic`.
void test_default_follows_config()
{
  TEST_ASSERT_TRUE(defaults(kServiceA).contract == Contract::ZteOrder);
  TEST_ASSERT_TRUE(defaults(kServiceB).contract == Contract::Generic);
  TEST_ASSERT_EQUAL_STRING("generic", format_of(defaults(kServiceB)).c_str());
  TEST_ASSERT_EQUAL_STRING("zte", format_of(defaults(kServiceA)).c_str());
}

// A patch sets either value; the JSON reads back the same.
void test_patch_values()
{
  Settings out;
  TEST_ASSERT_TRUE(patch_b("{\"format\":\"zte\"}", out).ok);
  TEST_ASSERT_TRUE(out.contract == Contract::ZteOrder);
  TEST_ASSERT_EQUAL_STRING("zte", format_of(out).c_str());
  TEST_ASSERT_TRUE(patch_b("{\"format\":\"generic\"}", out).ok);
  TEST_ASSERT_TRUE(out.contract == Contract::Generic);
}

// A bad value is refused with the key, the kind and the Polish text; the settings stay unchanged.
void test_patch_refusals()
{
  for (const char *request : { "{\"format\":\"sms\"}", "{\"format\":\"\"}", "{\"format\":\"ZTE\"}",
                               "{\"format\":1}", "{\"format\":null}", "{\"format\":true}" })
  {
    Settings out = defaults(kServiceA);
    const PatchResult result = patch_b(request, out);
    TEST_ASSERT_FALSE(result.ok);
    TEST_ASSERT_EQUAL_STRING("format", result.field);
    TEST_ASSERT_TRUE(result.kind == Field::MqttFormat);
    TEST_ASSERT_TRUE(out.contract == Contract::ZteOrder);
  }
  SaveOutcome outcome;
  outcome.patch = { false, "format", Field::MqttFormat };
  TEST_ASSERT_EQUAL_STRING("Format wiadomości MQTT: wybierz Ogólny albo zteBridge.",
                           save_reply(outcome, 1, &kZteFormat).text);
  TEST_ASSERT_EQUAL_STRING("format", key_of(Field::MqttFormat, kKeys));
}

// A file stored before 0.49.0 (no key) gets the product default; a stored value is kept; a bad one is reported and
// gives the default.
void test_load_migration()
{
  TEST_ASSERT_TRUE(loaded<ApiB>("{\"label\":\"Dom\"}") == Contract::Generic);
  TEST_ASSERT_TRUE(loaded<ApiA>("{\"label\":\"Dom\"}") == Contract::ZteOrder);
  TEST_ASSERT_TRUE(loaded<ApiB>("{\"format\":\"zte\"}") == Contract::ZteOrder);
  TEST_ASSERT_TRUE(loaded<ApiA>("{\"format\":\"generic\"}") == Contract::Generic);
  TEST_ASSERT_EQUAL_UINT32(0, s_refused.size());
  TEST_ASSERT_TRUE(loaded<ApiB>("{\"format\":\"x\"}") == Contract::Generic);
  TEST_ASSERT_EQUAL_UINT32(1, s_refused.size());
  TEST_ASSERT_EQUAL_STRING("format", s_refused[0].c_str());
}

// The specs and answer topics of both values: the generic ones under the prefix, the zteBridge ones fixed.
void test_contract_specs()
{
  TEST_ASSERT_EQUAL_STRING("/notify", contract_spec(Contract::Generic, &kZteFormat).send_topic);
  TEST_ASSERT_EQUAL_STRING("/internet/mc889/sms/send", contract_spec(Contract::ZteOrder, &kZteFormat).send_topic);
  TEST_ASSERT_EQUAL_STRING("gw/notify/result",
                           answer_topic(contract_spec(Contract::Generic, &kZteFormat), "gw").c_str());
  TEST_ASSERT_EQUAL_STRING("/internet/mc889/sms/sent",
                           answer_topic(contract_spec(Contract::ZteOrder, &kZteFormat), "gw").c_str());
}

// A generic-default service set to zteBridge publishes the order `{to, text, ref}` on the fixed
// `/internet/mc889/sms/send`, whatever the prefix.
void test_service_sends_zte_order()
{
  ServiceB service;
  Settings settings = settings_with(kServiceB, "ops");
  settings.contract = Contract::ZteOrder;
  publish_one(service, settings);
  TEST_ASSERT_EQUAL_STRING("/internet/mc889/sms/send", s_port.published[0].first.c_str());
  TEST_ASSERT_EQUAL_STRING("to,text,ref", members(0).c_str());
}

// A zteBridge-default service set to generic publishes the notification on `<prefix>/notify`.
void test_service_sends_generic()
{
  ServiceA service;
  Settings settings = settings_with(kServiceA, "ops");
  settings.contract = Contract::Generic;
  publish_one(service, settings);
  TEST_ASSERT_EQUAL_STRING("gw/notify", s_port.published[0].first.c_str());
  TEST_ASSERT_EQUAL_STRING("ref,name,kind,severity,to,text,faults,more,ts", members(0).c_str());
}

// Public build: the default is generic although the product's default is the zteBridge order; no format key in JSON.
void test_public_default_generic_no_key()
{
  const Settings base = defaults(kServicePublic);
  TEST_ASSERT_TRUE(base.contract == Contract::Generic);
  TEST_ASSERT_TRUE(default_contract(kServicePublic) == Contract::Generic);
  TEST_ASSERT_TRUE(default_contract(kServiceA) == Contract::ZteOrder);
  TEST_ASSERT_EQUAL(std::string::npos, public_json(base).find("\"format\""));
  Settings forced = base;
  forced.contract = Contract::ZteOrder;
  TEST_ASSERT_EQUAL(std::string::npos, public_json(forced).find("\"format\""));
}

// Public build: a patch with the format key is refused as an unknown key, whatever its value.
void test_public_patch_format_unknown()
{
  for (const char *request : { "{\"format\":\"zte\"}", "{\"format\":\"generic\"}", "{\"format\":1}" })
  {
    JsonDocument doc;
    Settings out = defaults(kServicePublic);
    const PatchResult result = ApiP::patch(parse(doc, request), defaults(kServicePublic), kKeys, out);
    TEST_ASSERT_FALSE(result.ok);
    TEST_ASSERT_EQUAL_STRING("format", result.field);
    TEST_ASSERT_TRUE(result.kind == Field::Unknown);
  }
  JsonDocument doc;
  Settings out;
  TEST_ASSERT_TRUE(ApiP::patch(parse(doc, "{\"label\":\"Dom\"}"), defaults(kServicePublic), kKeys, out).ok);
  TEST_ASSERT_TRUE(out.contract == Contract::Generic);
}

// Public build: a format value a private build stored is reported once and ignored; the other keys load.
void test_public_load_ignores_stored_format()
{
  TEST_ASSERT_TRUE(loaded<ApiP>("{\"format\":\"zte\",\"label\":\"Dom\"}") == Contract::Generic);
  TEST_ASSERT_EQUAL_UINT32(1, s_refused.size());
  TEST_ASSERT_EQUAL_STRING("format", s_refused[0].c_str());
  s_refused.clear();
  TEST_ASSERT_TRUE(loaded<ApiP>("{\"label\":\"Dom\"}") == Contract::Generic);
  TEST_ASSERT_EQUAL_UINT32(0, s_refused.size());
  JsonDocument doc;
  Settings out;
  TEST_ASSERT_EQUAL_UINT32(1, ApiP::load_stored(parse(doc, "{\"format\":\"zte\",\"label\":\"Dom\"}"), kKeys, out,
                                                nullptr));
  TEST_ASSERT_EQUAL_STRING("Dom", out.name.c_str());
}

// Public build: a whole backup of a private build is restored without its format key.
void test_public_replace_drops_format()
{
  JsonDocument doc;
  Settings out;
  const PatchResult result =
      ApiP::replace(parse(doc, "{\"format\":\"zte\",\"label\":\"Dom\"}"), defaults(kServicePublic), kKeys, out);
  TEST_ASSERT_TRUE(result.ok);
  TEST_ASSERT_TRUE(out.contract == Contract::Generic);
  TEST_ASSERT_EQUAL_STRING("Dom", out.name.c_str());
  JsonDocument private_doc;
  Settings private_out;
  TEST_ASSERT_TRUE(
      ApiA::replace(parse(private_doc, "{\"format\":\"generic\"}"), defaults(kServiceA), kKeys, private_out).ok);
  TEST_ASSERT_TRUE(private_out.contract == Contract::Generic);
}

// The page member: the format key and its two options only in a private build; the zteBridge option carries its
// fixed order topic as the third element.
void test_page_format_only_private()
{
  const std::string head = "{\"windows\":1,\"budget\":false,\"recipientRequired\":true,\"logEntries\":100,"
                           "\"channels\":false,\"keys\":{\"enabled\":\"on\",\"prefix\":\"topic\",\"name\":\"label\","
                           "\"dailyCap\":\"cap\",\"segments\":\"parts\",\"severities\":\"levels\",\"codes\":\"picks\","
                           "\"awaitAnswer\":\"answer\",\"recipient\":\"to\"";
  const std::string routes = "\"routes\":{\"status\":\"/s\",\"catalog\":\"/c\",\"settings\":\"/p\",\"test\":\"/t\"}}";
  TEST_ASSERT_EQUAL_STRING((head + "}," + routes).c_str(), page_text(kServicePublic).c_str());
  TEST_ASSERT_EQUAL_STRING((head + ",\"mqttFormat\":\"format\"},\"mqttFormats\":[[\"generic\","
                                   "\"Ogólny (<prefix>/notify)\"],[\"zte\",\"zteBridge (/internet/mc889/sms/send)\","
                                   "\"/internet/mc889/sms/send\"]]," +
                            routes)
                               .c_str(),
                           page_text(kServiceA).c_str());
}

// The spec without the zteBridge format is always the generic one; the format refusal text only with it.
void test_public_spec_and_refusal()
{
  TEST_ASSERT_EQUAL_STRING("/notify", contract_spec(Contract::ZteOrder, nullptr).send_topic);
  TEST_ASSERT_FALSE(contract_spec(Contract::ZteOrder, nullptr).answer_always);
  SaveOutcome outcome;
  outcome.patch = { false, "format", Field::MqttFormat };
  TEST_ASSERT_EQUAL_STRING("Nieznane pole ustawień powiadomień.", save_reply(outcome, 1, nullptr).text);
  TEST_ASSERT_EQUAL_STRING("Nieznane pole ustawień powiadomień.", refusal_text(Field::MqttFormat, 1));
}

// Public build: settings forced to the zteBridge order still publish the generic notification on `<prefix>/notify`.
void test_public_service_sends_generic()
{
  ServiceP service;
  Settings settings = settings_with(kServicePublic, "ops");
  settings.contract = Contract::ZteOrder;
  publish_one(service, settings);
  TEST_ASSERT_EQUAL_STRING("gw/notify", s_port.published[0].first.c_str());
  TEST_ASSERT_EQUAL_STRING("ref,name,kind,severity,to,text,faults,more,ts", members(0).c_str());
}

// The warnings of `service` under `settings`, MQTT on and connected, as text.
template <typename S> std::string warnings_of(const S &service, const Settings &settings)
{
  JsonDocument doc;
  service.status_json(settings, true, true, doc.to<JsonObject>());
  std::string text;
  serializeJson(doc["warnings"], text);
  return text;
}

// Review R-17: the zteBridge order needs a recipient also where the product does not require one; without it nothing
// is published, the page warns recipientMissing and the test is refused.
void test_zte_without_recipient_waits()
{
  ServiceB service;
  Settings settings = settings_with(kServiceB, "");
  settings.contract = Contract::ZteOrder;
  const std::vector<Fault> faults = { fault("LINK_DOWN", "c1", kT0) };
  service.step(faults, settings, kT0, 0, true);
  service.step(faults, settings, kT0 + kMinute, 0, true);
  service.pump(0, kT0 + kMinute, true, "gw", s_port);
  TEST_ASSERT_EQUAL_UINT32(0, s_port.published.size());
  TEST_ASSERT_NOT_EQUAL(std::string::npos, warnings_of(service, settings).find("\"recipientMissing\""));
  TEST_ASSERT_TRUE(service.send_test(settings, kT0).refusal == TestRefusal::Recipient);
}

// The generic contract keeps the product's rule: service B (recipient optional) sends without a recipient, and a
// public build forced to the order needs none either.
void test_generic_without_recipient_sends()
{
  ServiceB service;
  publish_one(service, settings_with(kServiceB, ""));
  TEST_ASSERT_EQUAL_STRING("gw/notify", s_port.published[0].first.c_str());
  TEST_ASSERT_EQUAL(std::string::npos, warnings_of(service, settings_with(kServiceB, "")).find("recipientMissing"));
  TEST_ASSERT_FALSE(recipient_needed(kServiceB, Contract::Generic));
  TEST_ASSERT_TRUE(recipient_needed(kServiceB, Contract::ZteOrder));
  TEST_ASSERT_FALSE(recipient_needed(with_zte(kServiceB, nullptr), Contract::ZteOrder));
  TEST_ASSERT_TRUE(recipient_needed(kServiceA, Contract::Generic));
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_default_follows_config);
  RUN_TEST(test_patch_values);
  RUN_TEST(test_patch_refusals);
  RUN_TEST(test_load_migration);
  RUN_TEST(test_contract_specs);
  RUN_TEST(test_service_sends_zte_order);
  RUN_TEST(test_service_sends_generic);
  RUN_TEST(test_public_default_generic_no_key);
  RUN_TEST(test_public_patch_format_unknown);
  RUN_TEST(test_public_load_ignores_stored_format);
  RUN_TEST(test_public_replace_drops_format);
  RUN_TEST(test_page_format_only_private);
  RUN_TEST(test_public_spec_and_refusal);
  RUN_TEST(test_public_service_sends_generic);
  RUN_TEST(test_zte_without_recipient_waits);
  RUN_TEST(test_generic_without_recipient_sends);
  return UNITY_END();
}
