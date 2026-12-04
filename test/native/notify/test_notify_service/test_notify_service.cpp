// Tests of lib/notify/notify_service: step and delivery, refund, recovery log, retries, path state, warnings, test
// message, outbox and log limits, state file round trip, damaged files, in-flight restore and the status body.
// Service A = zteBridge order (fixture kServiceA), service B = generic contract (kServiceB).
// Run: pio test -e native -f native/notify/test_notify_service
#include <unity.h>

#include <ArduinoJson.h>

#include <string>
#include <vector>

#include "notify_transport_fixture.h"
#include "notify_policy.h"
#include "notify_service.h"
#include "notify_transport.h"

using namespace fixture;

namespace
{

using ServiceA = Service<kServiceA>;
using ServiceB = Service<kServiceB>;

// 2026-06-10 10:00 local (CEST): every default window is open.
constexpr int64_t kT0 = utc_ms(2026, 6, 10, 8, 0);

FakePort s_port;

// The JSON text of the status body.
template <typename S> std::string status(const S &service, const Settings &settings, bool enabled = true,
                                         bool connected = true)
{
  return json_of<JsonObject>([&](JsonObject out) { service.status_json(settings, enabled, connected, out); });
}

// The parsed status body.
template <typename S> JsonDocument status_doc(const S &service, const Settings &settings)
{
  JsonDocument doc;
  deserializeJson(doc, status(service, settings));
  return doc;
}

// The state file text.
template <typename S> std::string saved(const S &service)
{
  return json_of<JsonObject>([&](JsonObject out) { service.save(out); });
}

// The `ref` of the published payload `index`.
std::string ref_of(std::size_t index)
{
  JsonDocument doc;
  deserializeJson(doc, s_port.published.at(index).second);
  return doc["ref"].as<std::string>();
}

// One LINK_DOWN critical message: a step opens the gather window, the next 60 s later sends.
template <typename S> void critical_message(S &service, const Settings &settings, int64_t at = kT0)
{
  const std::vector<Fault> faults = { fault("LINK_DOWN", "c1", at) };
  service.step(faults, settings, at, 0, true);
  TEST_ASSERT_TRUE(service.step(faults, settings, at + kMinute, 0, true));
}

// Pumps until a result, answering every published attempt with `answer` (nullptr = no answer), at most 400 passes
// 1 s apart from `start`.
template <typename S> SendResult deliver(S &service, const char *answer, int64_t start = 0)
{
  for (int pass = 0; pass < 400; ++pass)
  {
    const std::size_t before = s_port.published.size();
    PumpResult out = service.pump(start + pass * kSecond, kT0, true, "gw", s_port);
    if (out.result.has_value())
    {
      return *out.result;
    }
    if (answer != nullptr && s_port.published.size() > before)
    {
      service.on_answer("{\"ref\":\"" + ref_of(before) + "\"," + answer + "}", kT0 + 5 * kSecond);
    }
  }
  TEST_FAIL_MESSAGE("no result");
  return SendResult();
}

} // namespace

// Resets the fake port.
void setUp()
{
  s_port = FakePort();
}

// Nothing to clean up.
void tearDown()
{
}

// A step logs the message as pending and the pump delivers it on the order topic.
void test_step_logs_and_delivers()
{
  ServiceA service;
  const Settings settings = settings_with(kServiceA, "ops");
  critical_message(service, settings);
  JsonDocument doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_STRING("pending", doc["log"][0]["outcome"]);
  s_port.ack_all = true;
  const SendResult result = deliver(service, "\"ok\":true");
  TEST_ASSERT_TRUE(result.outcome == Outcome::Sent);
  TEST_ASSERT_EQUAL_STRING("/internet/mc889/sms/send", s_port.published[0].first.c_str());
  doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_STRING("sent", doc["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_STRING(ref_of(0).c_str(), doc["log"][0]["ref"]);
  TEST_ASSERT_EQUAL_STRING("critical", doc["log"][0]["severity"]);
  TEST_ASSERT_EQUAL_INT(1, doc["today"]["critical"].as<int>());
  TEST_ASSERT_EQUAL_STRING("sent", doc["path"]["lastAnswer"]["outcome"]);
}

// A message no attempt of which was acknowledged is refunded: counters back, the fault queued again.
void test_unacknowledged_refunded()
{
  ServiceB service;
  const Settings settings = settings_with(kServiceB, "");
  critical_message(service, settings);
  const SendResult result = deliver(service, nullptr);
  TEST_ASSERT_TRUE(result.outcome == Outcome::NoAck);
  JsonDocument doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_STRING("noAck", doc["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_INT(0, doc["today"]["total"].as<int>());
  const std::vector<Fault> faults = { fault("LINK_DOWN", "c1", kT0) };
  service.step(faults, settings, kT0 + 2 * kMinute, 0, true);
  doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_STRING("gather", doc["queue"][0]["reason"]);
  service.step(faults, settings, kT0 + 3 * kMinute, 0, true);
  doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_UINT32(2, doc["log"].size());
}

// An acknowledged message with an answered error is not refunded and sets the configuration fault.
void test_answered_error_not_refunded()
{
  ServiceA service;
  const Settings settings = settings_with(kServiceA, "ops");
  critical_message(service, settings);
  s_port.ack_all = true;
  const SendResult result = deliver(service, "\"ok\":false,\"error\":\"sendDisabled\"");
  TEST_ASSERT_TRUE(result.outcome == Outcome::ConfigError);
  const JsonDocument doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_INT(1, doc["today"]["critical"].as<int>());
  TEST_ASSERT_EQUAL_STRING("sendDisabled", doc["path"]["configFault"]["error"]);
  TEST_ASSERT_EQUAL_STRING("[{\"code\":\"configFault\",\"error\":\"sendDisabled\"}]",
                           json_of<JsonArray>([&](JsonArray out) { out.set(doc["warnings"]); }).c_str());
}

// A recovery message is logged as recovery (A).
void test_recovery_logged()
{
  ServiceA service;
  const Settings settings = settings_with(kServiceA, "ops");
  critical_message(service, settings);
  s_port.ack_all = true;
  deliver(service, "\"ok\":true");
  service.step({}, settings, kT0 + 2 * kMinute, 0, true);
  service.step({}, settings, kT0 + 4 * kMinute, 0, true);
  const JsonDocument doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_UINT32(2, doc["log"].size());
  TEST_ASSERT_TRUE(doc["log"][0]["recovery"].as<bool>());
  TEST_ASSERT_FALSE(doc["log"][1]["recovery"].as<bool>());
}

// A retried attempt is reported with its ref and recipient.
void test_retry_reported()
{
  ServiceA service;
  const Settings settings = settings_with(kServiceA, "ops");
  critical_message(service, settings);
  s_port.ack_all = true;
  service.pump(0, kT0, true, "gw", s_port);
  service.on_answer("{\"ref\":\"" + ref_of(0) + "\",\"ok\":false,\"error\":\"busy\"}", kT0);
  const PumpResult out = service.pump(10, kT0, true, "gw", s_port);
  TEST_ASSERT_TRUE(out.retry.has_value());
  TEST_ASSERT_EQUAL_STRING(ref_of(0).c_str(), out.retry->ref.c_str());
  TEST_ASSERT_EQUAL_STRING("ops", out.recipient.c_str());
  TEST_ASSERT_FALSE(out.result.has_value());
}

// The path state follows the answers: timeout = silent receiver, a sent answer clears it and the config fault.
void test_path_follows_answers()
{
  ServiceA service;
  const Settings settings = settings_with(kServiceA, "ops");
  critical_message(service, settings);
  s_port.ack_all = true;
  TEST_ASSERT_TRUE(deliver(service, nullptr).outcome == Outcome::Timeout);
  JsonDocument doc = status_doc(service, settings);
  TEST_ASSERT_TRUE(doc["path"]["bridgeSilent"].as<bool>());
  TEST_ASSERT_EQUAL_STRING("bridgeSilent", doc["warnings"][0]["code"]);
  TEST_ASSERT_EQUAL_INT(1, doc["today"]["critical"].as<int>());
  service.send_test(settings, kT0 + kHour);
  deliver(service, "\"ok\":false,\"error\":\"unknownRecipient\"", 1000000);
  service.send_test(settings, kT0 + kHour);
  deliver(service, "\"ok\":true", 2000000);
  doc = status_doc(service, settings);
  TEST_ASSERT_FALSE(doc["path"]["bridgeSilent"].as<bool>());
  TEST_ASSERT_TRUE(doc["path"]["configFault"].isNull());
  TEST_ASSERT_EQUAL_STRING("sent", doc["path"]["lastAnswer"]["outcome"]);
}

// Warnings and their order; none when switched off; notConfigured with an empty prefix.
void test_warnings()
{
  Settings settings = settings_with(kServiceB, "");
  WarningInput input;
  input.bridge_silent = true;
  input.config_fault = "sendDisabled";
  input.missing_recipient = { Severity::Error };
  const auto text = [&](const Settings &s)
  { return json_of<JsonArray>([&](JsonArray out) { service_warnings(s, input, out); }); };
  TEST_ASSERT_EQUAL_STRING("[{\"code\":\"mqttOff\"},{\"code\":\"configFault\",\"error\":\"sendDisabled\"},"
                           "{\"code\":\"recipientMissing\",\"severities\":[\"error\"]}]",
                           text(settings).c_str());
  settings.prefix = "";
  settings.await_answer = true;
  input.mqtt_enabled = true;
  TEST_ASSERT_EQUAL_STRING("[{\"code\":\"notConfigured\"},{\"code\":\"brokerDown\"},{\"code\":\"bridgeSilent\"},"
                           "{\"code\":\"configFault\",\"error\":\"sendDisabled\"},"
                           "{\"code\":\"recipientMissing\",\"severities\":[\"error\"]}]",
                           text(settings).c_str());
  input.recipient_required = true;
  input.connected = true;
  settings.await_answer = false;
  input.config_fault.reset();
  input.missing_recipient.clear();
  TEST_ASSERT_EQUAL_STRING("[{\"code\":\"notConfigured\"}]", text(settings).c_str());
  input.answer_always = true;
  input.connected = false;
  TEST_ASSERT_EQUAL_STRING("[{\"code\":\"notConfigured\"},{\"code\":\"bridgeSilent\"}]", text(settings).c_str());
  settings.recipient = "ops";
  TEST_ASSERT_EQUAL_STRING("[{\"code\":\"notConfigured\"},{\"code\":\"brokerDown\"},{\"code\":\"bridgeSilent\"}]",
                           text(settings).c_str());
  settings.enabled = false;
  TEST_ASSERT_EQUAL_STRING("[]", text(settings).c_str());
}

// Empty prefix: not ready, nothing sent, the fault waits; warning_count counts notConfigured.
void test_not_configured_sends_nothing()
{
  ServiceB service;
  Settings settings = settings_with(kServiceB, "");
  settings.prefix = "";
  const std::vector<Fault> faults = { fault("LINK_DOWN", "c1", kT0) };
  service.step(faults, settings, kT0, 0, true);
  service.step(faults, settings, kT0 + 2 * kMinute, 0, true);
  const JsonDocument doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_UINT32(0, doc["log"].size());
  TEST_ASSERT_EQUAL_STRING("path", doc["queue"][0]["reason"]);
  TEST_ASSERT_EQUAL_UINT32(1, service.warning_count(settings, true, true));
}

// Test message: queued with its id and text, refused without recipient, refused by the global cap.
void test_test_message()
{
  ServiceA service;
  Settings settings = settings_with(kServiceA, "ops");
  const TestOutcome queued = service.send_test(settings, kT0);
  TEST_ASSERT_TRUE(queued.refusal == TestRefusal::None);
  TEST_ASSERT_EQUAL_STRING(("Test Fixture: powiadomienia dzialaja, 10:00"), queued.text.c_str());
  JsonDocument doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_STRING(queued.id.c_str(), doc["log"][0]["id"]);
  TEST_ASSERT_EQUAL_STRING("test", doc["log"][0]["severity"]);
  settings.recipient = "";
  TEST_ASSERT_TRUE(service.send_test(settings, kT0).refusal == TestRefusal::Recipient);
  settings.recipient = "ops";
  settings.daily_cap = 1;
  const TestOutcome capped = service.send_test(settings, kT0);
  TEST_ASSERT_TRUE(capped.refusal == TestRefusal::Cap);
  TEST_ASSERT_EQUAL_STRING("", capped.id.c_str());
}

// A full outbox refunds the message and logs it as noAck (B: outbox 2).
void test_full_outbox_refunds()
{
  ServiceB service;
  const Settings settings = settings_with(kServiceB, "");
  for (int i = 0; i < 3; ++i)
  {
    service.send_test(settings, kT0);
  }
  const JsonDocument doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_STRING("noAck", doc["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_STRING("pending", doc["log"][1]["outcome"]);
  TEST_ASSERT_EQUAL_INT(2, doc["today"]["total"].as<int>());
}

// The log keeps the N newest entries (B: 4 messages keep the 3 newest).
void test_log_limit()
{
  ServiceB service;
  const Settings settings = settings_with(kServiceB, "");
  s_port.ack_all = true;
  std::vector<std::string> ids;
  for (int i = 0; i < 4; ++i)
  {
    ids.push_back(service.send_test(settings, kT0 + i).id);
    TEST_ASSERT_TRUE(deliver(service, nullptr, i * 10000).outcome == Outcome::Sent);
  }
  const JsonDocument doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_UINT32(3, doc["log"].size());
  TEST_ASSERT_EQUAL_STRING(ids[3].c_str(), doc["log"][0]["id"]);
  TEST_ASSERT_EQUAL_STRING(ids[1].c_str(), doc["log"][2]["id"]);
}

// The state file round trip into a fresh service gives the same file.
void test_state_file_round_trip()
{
  ServiceA service;
  const Settings settings = settings_with(kServiceA, "ops");
  critical_message(service, settings);
  s_port.ack_all = true;
  deliver(service, "\"ok\":false,\"error\":\"sendDisabled\",\"recipients\":[{\"id\":\"ops\",\"status\":\"failed\"}]");
  const std::string file = saved(service);
  JsonDocument doc;
  deserializeJson(doc, file);
  TEST_ASSERT_EQUAL_INT(1, doc["version"].as<int>());
  TEST_ASSERT_EQUAL_UINT32(0, doc["inFlight"].size());
  ServiceA fresh;
  TEST_ASSERT_TRUE(fresh.load(doc.as<JsonVariantConst>()));
  TEST_ASSERT_FALSE(fresh.settled_on_load());
  TEST_ASSERT_EQUAL_STRING(file.c_str(), saved(fresh).c_str());
}

// A file of another version is refused with nothing taken; damaged log items are skipped.
void test_damaged_and_wrong_version()
{
  ServiceA service;
  JsonDocument doc;
  deserializeJson(doc, "{\"version\":2,\"log\":[{\"id\":\"x\"}]}");
  TEST_ASSERT_FALSE(service.load(doc.as<JsonVariantConst>()));
  deserializeJson(doc, "{\"log\":[]}");
  TEST_ASSERT_FALSE(service.load(doc.as<JsonVariantConst>()));
  const Settings settings = settings_with(kServiceA, "ops");
  TEST_ASSERT_EQUAL_UINT32(0, status_doc(service, settings)["log"].size());
  deserializeJson(doc, "{\"version\":1,\"state\":7,\"path\":{\"lastAnswer\":3,\"bridgeSilent\":\"x\"},"
                       "\"log\":[5,{\"id\":\"a\",\"atMs\":\"x\",\"outcome\":1},\"t\"],\"inFlight\":{}}");
  TEST_ASSERT_TRUE(service.load(doc.as<JsonVariantConst>()));
  const JsonDocument st = status_doc(service, settings);
  TEST_ASSERT_EQUAL_UINT32(1, st["log"].size());
  TEST_ASSERT_EQUAL_STRING("pending", st["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_INT(0, st["log"][0]["atMs"].as<int>());
  TEST_ASSERT_TRUE(st["path"]["lastAnswer"].isNull());
}

// A message pending at stop is refunded on load and its entry becomes noAck.
void test_pending_at_stop_refunded()
{
  ServiceA service;
  const Settings settings = settings_with(kServiceA, "ops");
  critical_message(service, settings);
  JsonDocument doc;
  deserializeJson(doc, saved(service));
  TEST_ASSERT_EQUAL_UINT32(1, doc["inFlight"].size());
  ServiceA fresh;
  TEST_ASSERT_TRUE(fresh.load(doc.as<JsonVariantConst>()));
  TEST_ASSERT_TRUE(fresh.settled_on_load());
  const JsonDocument st = status_doc(fresh, settings);
  TEST_ASSERT_EQUAL_STRING("noAck", st["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_INT(0, st["today"]["critical"].as<int>());
}

// A delivered message is not refunded on load.
void test_delivered_not_refunded()
{
  ServiceA service;
  const Settings settings = settings_with(kServiceA, "ops");
  critical_message(service, settings);
  s_port.ack_all = true;
  deliver(service, "\"ok\":true");
  JsonDocument doc;
  deserializeJson(doc, saved(service));
  ServiceA fresh;
  fresh.load(doc.as<JsonVariantConst>());
  TEST_ASSERT_FALSE(fresh.settled_on_load());
  TEST_ASSERT_EQUAL_INT(1, status_doc(fresh, settings)["today"]["critical"].as<int>());
}

// in_flight_from_json skips damaged items and keeps at most the limit.
void test_in_flight_damaged_and_limit()
{
  Message message;
  message.test = true;
  message.text = "t";
  message.day = "2026-06-10";
  JsonDocument doc;
  JsonArray items = doc.to<JsonArray>();
  items.add(5);
  JsonObject no_id = items.add<JsonObject>();
  message_to_json(message, no_id["sms"].to<JsonObject>());
  items.add<JsonObject>()["id"] = "bad";
  for (int i = 0; i < 5; ++i)
  {
    JsonObject item = items.add<JsonObject>();
    item["id"] = std::to_string(i);
    message_to_json(message, item["sms"].to<JsonObject>());
  }
  const std::vector<InFlight> read = in_flight_from_json(doc.as<JsonArrayConst>(), 3);
  TEST_ASSERT_EQUAL_UINT32(3, read.size());
  TEST_ASSERT_EQUAL_STRING("0", read[0].id.c_str());
  TEST_ASSERT_EQUAL_STRING("2", read[2].id.c_str());
  TEST_ASSERT_EQUAL_UINT32(0, in_flight_from_json(JsonArrayConst(), 3).size());
}

// The status body of a fresh service, whole.
void test_status_shape()
{
  ServiceA service;
  const Settings settings = settings_with(kServiceA, "ops");
  TEST_ASSERT_EQUAL_STRING("{\"path\":{\"mqttEnabled\":true,\"connected\":false,\"lastAnswer\":null,"
                           "\"configFault\":null,\"bridgeSilent\":false},\"warnings\":[{\"code\":\"brokerDown\"}],"
                           "\"today\":{\"day\":\"\",\"critical\":0,\"error\":0,\"warning\":0,\"total\":0},"
                           "\"queue\":[],\"log\":[]}",
                           status(service, settings, true, false).c_str());
  TEST_ASSERT_EQUAL_UINT32(1, service.warning_count(settings, true, false));
  TEST_ASSERT_EQUAL_STRING("/internet/mc889/sms/sent", contract_spec(settings.contract, &kZteFormat).answer_topic);
  TEST_ASSERT_EQUAL_STRING("/notify/result", contract_spec(defaults(kServiceB).contract, &kZteFormat).answer_topic);
}

// A log entry has no `channel` member for MQTT; mqtt and ztebridge read as none, another channel is kept.
void test_log_entry_channel()
{
  LogEntry entry;
  entry.id = "1-1";
  TEST_ASSERT_EQUAL_STRING("[{\"id\":\"1-1\",\"atMs\":0,\"severity\":\"\",\"recovery\":false,\"recipient\":\"\","
                           "\"text\":\"\",\"faults\":[],\"outcome\":\"pending\",\"ref\":\"\",\"error\":\"\","
                           "\"recipients\":[],\"answeredMs\":null}]",
                           json_of<JsonArray>([&](JsonArray out) { log_to_json({ entry }, out); }).c_str());
  JsonDocument doc;
  deserializeJson(doc, "[{\"channel\":\"mqtt\"},{\"channel\":\"ztebridge\"},{\"channel\":\"push\","
                       "\"recipients\":[{\"id\":\"ops\"}],\"answeredMs\":5}]");
  const std::vector<LogEntry> log = log_from_json(doc.as<JsonArrayConst>(), 10);
  TEST_ASSERT_EQUAL_STRING("", log[0].channel.c_str());
  TEST_ASSERT_EQUAL_STRING("", log[1].channel.c_str());
  TEST_ASSERT_EQUAL_STRING("push", log[2].channel.c_str());
  TEST_ASSERT_EQUAL_STRING("ops", log[2].recipients[0].id.c_str());
  TEST_ASSERT_EQUAL_INT64(5, *log[2].answered_ms);
  const std::string text = json_of<JsonArray>([&](JsonArray out) { log_to_json(log, out); });
  TEST_ASSERT_EQUAL_INT(1, static_cast<int>(text.find("\"channel\":\"push\"") != std::string::npos));
  TEST_ASSERT_EQUAL_INT(1, static_cast<int>(text.find("\"channel\":\"mqtt\"") == std::string::npos));
}

// Runs the tests.
namespace
{

// A fake direct channel: active while `on`; records started refs; poll ends with `outcome` once `ready`.
struct FakeHook : ChannelHook
{
  bool on = true;
  bool start_ok = true;
  bool ready = false;
  Outcome outcome = Outcome::Sent;
  std::vector<std::string> refs;

  // Whether the channel takes messages.
  bool active(const Settings &) override
  {
    return on;
  }
  // The channel name.
  const char *name() override
  {
    return "push";
  }
  // Records the ref; returns start_ok.
  bool start(const Message &, std::string_view ref, int64_t) override
  {
    refs.emplace_back(ref);
    return start_ok;
  }
  // The result once ready.
  std::optional<SendResult> poll(int64_t) override
  {
    if (!ready)
    {
      return std::nullopt;
    }
    SendResult result;
    result.ref = refs.back();
    result.outcome = outcome;
    result.acked = outcome == Outcome::Sent;
    return result;
  }
};

} // namespace

// An empty prefix refuses the test as NotConfigured before the policy: nothing logged.
void test_send_test_not_configured()
{
  ServiceB service;
  Settings settings = settings_with(kServiceB, "");
  settings.prefix.clear();
  const TestOutcome outcome = service.send_test(settings, kT0);
  TEST_ASSERT_TRUE(outcome.refusal == TestRefusal::NotConfigured);
  TEST_ASSERT_EQUAL_STRING("", outcome.id.c_str());
  TEST_ASSERT_EQUAL_UINT32(0, status_doc(service, settings)["log"].size());
}

// An active hook gets the message instead of MQTT; the port stays untouched and the log entry names the channel.
void test_hook_active_takes_message()
{
  ServiceB service;
  const Settings settings = settings_with(kServiceB, "");
  FakeHook hook;
  critical_message(service, settings);
  PumpResult out = service.pump(0, kT0, true, "gw", s_port, &hook);
  TEST_ASSERT_FALSE(out.result.has_value());
  hook.ready = true;
  out = service.pump(kSecond, kT0, true, "gw", s_port, &hook);
  TEST_ASSERT_TRUE(out.result.has_value());
  TEST_ASSERT_TRUE(out.result->outcome == Outcome::Sent);
  TEST_ASSERT_EQUAL_STRING("push", out.channel.c_str());
  TEST_ASSERT_TRUE(out.save);
  TEST_ASSERT_EQUAL_UINT32(0, s_port.published.size());
  TEST_ASSERT_EQUAL_UINT32(1, hook.refs.size());
  TEST_ASSERT_EQUAL_STRING(hook.refs[0].c_str(), out.result->ref.c_str());
  const JsonDocument doc = status_doc(service, settings);
  TEST_ASSERT_EQUAL_STRING("push", doc["log"][0]["channel"]);
  TEST_ASSERT_EQUAL_STRING("sent", doc["log"][0]["outcome"]);
}

// An inactive hook or none: the message goes over MQTT and the log entry has no channel.
void test_hook_inactive_or_null_uses_mqtt()
{
  for (int round = 0; round < 2; ++round)
  {
    s_port = FakePort();
    s_port.ack_all = true;
    ServiceB service;
    const Settings settings = settings_with(kServiceB, "");
    FakeHook hook;
    hook.on = false;
    critical_message(service, settings);
    PumpResult out;
    for (int pass = 0; pass < 5 && !out.result.has_value(); ++pass)
    {
      out = service.pump(pass * kSecond, kT0, true, "gw", s_port, round == 0 ? &hook : nullptr);
    }
    TEST_ASSERT_TRUE(out.result.has_value());
    TEST_ASSERT_EQUAL_UINT32(1, s_port.published.size());
    TEST_ASSERT_EQUAL_UINT32(0, hook.refs.size());
    TEST_ASSERT_TRUE(status_doc(service, settings)["log"][0]["channel"].isNull());
  }
}

// A hook that cannot start ends the message as noAck at once (refunded); one that turns inactive mid-message too.
void test_hook_start_failure_and_loss()
{
  ServiceB service;
  const Settings settings = settings_with(kServiceB, "");
  FakeHook hook;
  hook.start_ok = false;
  critical_message(service, settings);
  PumpResult out = service.pump(0, kT0, true, "gw", s_port, &hook);
  TEST_ASSERT_TRUE(out.result.has_value());
  TEST_ASSERT_TRUE(out.result->outcome == Outcome::NoAck);
  TEST_ASSERT_EQUAL_INT(0, status_doc(service, settings)["today"]["total"].as<int>());
  ServiceB second;
  FakeHook lost;
  critical_message(second, settings);
  TEST_ASSERT_FALSE(second.pump(0, kT0, true, "gw", s_port, &lost).result.has_value());
  lost.on = false;
  out = second.pump(kSecond, kT0, true, "gw", s_port, &lost);
  TEST_ASSERT_TRUE(out.result.has_value());
  TEST_ASSERT_TRUE(out.result->outcome == Outcome::NoAck);
  TEST_ASSERT_EQUAL_STRING("push", status_doc(second, settings)["log"][0]["channel"]);
}

// Under an active hook with the default seam (configured, ready) the policy decides with a settings copy whose
// recipient = the hook's name (never the saved one), the message is queued on its channel and the test message goes to the name; the default path and
// warnings add nothing and notConfigured is not shown for an empty prefix.
void test_hook_default_seam()
{
  ServiceB service;
  Settings settings = settings_with(kServiceB, "ops");
  settings.prefix.clear();
  FakeHook hook;
  const std::vector<Fault> faults = { fault("LINK_DOWN", "c1", kT0) };
  service.step(faults, settings, kT0, 0, false, true, &hook);
  TEST_ASSERT_TRUE(service.step(faults, settings, kT0 + kMinute, 0, false, true, &hook));
  JsonDocument doc;
  service.status_json(settings, true, true, doc.to<JsonObject>(), &hook);
  TEST_ASSERT_EQUAL_STRING("push", doc["log"][0]["recipient"]);
  TEST_ASSERT_EQUAL_STRING("push", doc["log"][0]["channel"]);
  TEST_ASSERT_EQUAL_UINT32(0, doc["warnings"].size());
  TEST_ASSERT_TRUE(doc["path"]["channel"].isUnbound());
  TEST_ASSERT_EQUAL_size_t(1, service.warning_count(settings, true, true));
  TEST_ASSERT_EQUAL_size_t(0, service.warning_count(settings, true, true, &hook));
  const TestOutcome test = service.send_test(settings, kT0, &hook);
  TEST_ASSERT_TRUE(test.refusal == TestRefusal::None);
  hook.ready = true;
  service.pump(0, kT0, true, "gw", s_port, &hook);
  const PumpResult out = service.pump(kSecond, kT0, true, "gw", s_port, &hook);
  TEST_ASSERT_TRUE(out.result.has_value());
  TEST_ASSERT_EQUAL_UINT32(2, hook.refs.size());
}

int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_step_logs_and_delivers);
  RUN_TEST(test_unacknowledged_refunded);
  RUN_TEST(test_answered_error_not_refunded);
  RUN_TEST(test_recovery_logged);
  RUN_TEST(test_retry_reported);
  RUN_TEST(test_path_follows_answers);
  RUN_TEST(test_warnings);
  RUN_TEST(test_not_configured_sends_nothing);
  RUN_TEST(test_test_message);
  RUN_TEST(test_full_outbox_refunds);
  RUN_TEST(test_log_limit);
  RUN_TEST(test_state_file_round_trip);
  RUN_TEST(test_damaged_and_wrong_version);
  RUN_TEST(test_pending_at_stop_refunded);
  RUN_TEST(test_delivered_not_refunded);
  RUN_TEST(test_in_flight_damaged_and_limit);
  RUN_TEST(test_status_shape);
  RUN_TEST(test_log_entry_channel);
  RUN_TEST(test_send_test_not_configured);
  RUN_TEST(test_hook_active_takes_message);
  RUN_TEST(test_hook_inactive_or_null_uses_mqtt);
  RUN_TEST(test_hook_start_failure_and_loss);
  RUN_TEST(test_hook_default_seam);
  return UNITY_END();
}
