// Native tests of lib/notify/notify_https (https_hook) with the notifier service (notify_service, the channel hook
// seam), port of the HTTPS tests of the Node alerts service: the channel's one recipient, the MQTT recipients kept,
// the 15 min backoff and `gatewayDown`, an alert held behind the failed send, a message queued on a channel no longer
// chosen, the channel's warnings replacing the MQTT ones, the configuration fault of a refusal before a request, the
// `channel` of the log and of the path, the connection check, the fingerprint; with a fake HTTPS port and fake clocks.
// Run with: pio test -e native -f native/notify/test_notify_https_hook

#include <unity.h>

#include <ArduinoJson.h>

#include <string>
#include <vector>

#include "https_hook.h"
#include "notify_https_fake_port.h"
#include "notify_service.h"
#include "notify_transport_fixture.h"

using namespace fixture;
using namespace notify::https;
using notify::Outcome;
using notify::PumpResult;
using notify::Service;
using notify::Settings;
using notify::TestRefusal;

namespace
{

// Generic contract, recovery on, recipient optional, one window, log 100, ref slug "clu", 20 faults, outbox 16.
inline constexpr notify::Config kHookConfig = { kCatalogue, kTexts, 1,  true, false, false, 100, "Fixture", "fixture",
                                                notify::Contract::Generic, "clu", 20, 16 };
using HookService = Service<kHookConfig>;

// 2026-06-10 10:00 local (CEST): every default window is open.
constexpr int64_t kT0 = utc_ms(2026, 6, 10, 8, 0);
constexpr const char *kPushToken = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr const char *kPushUser = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr const char *kOtherUser = "cccccccccccccccccccccccccccccc";

FakePort s_port;
test_support::FakeHttpPort s_http;
HttpsHook *s_hook = nullptr;
Settings s_settings;
ChannelSettings s_channel;
int64_t s_mono = 0;

// Notifier settings with the recipient ops and no gather window for critical.
Settings configured()
{
  Settings settings = settings_with(kHookConfig, "ops");
  settings.severities[0].gather_s = 0;
  return settings;
}

// A ready Pushover channel.
ChannelSettings pushover_channel()
{
  ChannelSettings channel;
  channel.channel = Channel::Pushover;
  channel.pushover_token = kPushToken;
  channel.pushover_user = kPushUser;
  return channel;
}

// A ready szybkisms.pl channel.
ChannelSettings szybkisms_channel()
{
  ChannelSettings channel;
  channel.channel = Channel::Szybkisms;
  channel.szybkisms_token = "token-1";
  channel.szybkisms_number = "+48600000001";
  return channel;
}

// One critical fault of source `source`.
std::vector<Fault> critical(const char *source = "c1")
{
  return { fault("LINK_DOWN", source, kT0) };
}

// The hook follows the current channel settings.
void follow()
{
  s_hook->follow(s_channel, s_settings.name);
}

// A step at the current fake time with the hook; true when the state file should be written.
bool step_now(HookService &service, const std::vector<Fault> &faults)
{
  follow();
  return service.step(faults, s_settings, kT0 + s_mono, s_mono, true, true, s_hook);
}

// A test message with the hook.
notify::TestOutcome send_test(HookService &service)
{
  follow();
  return service.send_test(s_settings, kT0 + s_mono, s_hook);
}

// Pumps once at the current fake time.
PumpResult pump(HookService &service)
{
  return service.pump(s_mono, kT0 + s_mono, true, "gw", s_port, s_hook);
}

// Every HTTPS request answered with `outcome`.
void answer_https(const HttpOutcome &outcome)
{
  s_http.script = [outcome](std::size_t, const HttpRequest &) { return outcome; };
}

// Pumps twice per step and moves 60 s on between steps until a delivery ends; at most 20 steps.
PumpResult deliver(HookService &service)
{
  for (int step = 0; step < 20; ++step)
  {
    for (int pass = 0; pass < 2; ++pass)
    {
      if (PumpResult result = pump(service); result.result.has_value())
      {
        return result;
      }
    }
    s_mono += notify::kRetryDelayMs;
  }
  TEST_FAIL_MESSAGE("the delivery did not end");
  return {};
}

// The status body (state part) with the hook.
JsonDocument status(const HookService &service, bool mqtt = true, bool connected = true)
{
  JsonDocument doc;
  service.status_json(s_settings, mqtt, connected, doc.to<JsonObject>(), s_hook);
  return doc;
}

// The `path` of the status as text.
std::string path_text(const HookService &service)
{
  std::string text;
  serializeJson(status(service)["path"], text);
  return text;
}

// The warning codes of the status, comma separated.
std::string warning_codes(const JsonDocument &doc)
{
  std::string codes;
  for (JsonVariantConst item : doc["warnings"].as<JsonArrayConst>())
  {
    codes += std::string(codes.empty() ? "" : ",") + item["code"].as<const char *>();
  }
  return codes;
}

// The reasons of the queue, comma separated.
std::string queue_reasons(const HookService &service)
{
  std::string reasons;
  for (JsonVariantConst item : status(service)["queue"].as<JsonArrayConst>())
  {
    reasons += std::string(reasons.empty() ? "" : ",") + item["reason"].as<const char *>();
  }
  return reasons;
}

// The saved state file.
JsonDocument stored(const HookService &service)
{
  JsonDocument doc;
  service.save(doc.to<JsonObject>());
  return doc;
}

} // namespace

// A fresh fake port, HTTPS port, hook and settings (Pushover ready, recipients ops) at time 0.
void setUp()
{
  s_port = FakePort();
  s_port.ack_all = true;
  s_http = test_support::FakeHttpPort();
  delete s_hook;
  s_hook = new HttpsHook(kHookConfig, s_http);
  s_settings = configured();
  s_channel = pushover_channel();
  s_mono = 0;
}

// Drops the hook.
void tearDown()
{
  delete s_hook;
  s_hook = nullptr;
}

// An alert goes through the HTTPS channel: nothing over MQTT, the log names the channel and its recipient, the path
// shows the channel (Node `an alert goes through the HTTPS transport when the channel is pushover`).
void test_alert_goes_through_the_https_channel()
{
  HookService service;
  answer_https(test_support::http_reply(200, R"({"status":1,"request":"r"})"));
  step_now(service, critical());
  const PumpResult done = deliver(service);
  TEST_ASSERT_EQUAL_STRING("pushover", done.channel.c_str());
  TEST_ASSERT_EQUAL_size_t(0, s_port.published.size());
  TEST_ASSERT_EQUAL_size_t(1, s_http.requests.size());
  TEST_ASSERT_EQUAL_STRING("https://api.pushover.net/1/messages.json", s_http.requests[0].url.c_str());
  const JsonDocument file = stored(service);
  TEST_ASSERT_EQUAL_STRING("pushover", file["log"][0]["channel"]);
  TEST_ASSERT_EQUAL_STRING("pushover", file["log"][0]["recipient"]);
  TEST_ASSERT_EQUAL_STRING("sent", file["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_STRING(("{\"mqttEnabled\":true,\"connected\":true,\"lastAnswer\":{\"atMs\":" +
                            std::to_string(kT0 + s_mono) +
                            ",\"outcome\":\"sent\",\"error\":\"\"},\"configFault\":null,\"bridgeSilent\":false,"
                            "\"channel\":\"pushover\",\"gatewayDown\":false,\"backoffUntilMs\":null}")
                               .c_str(),
                           path_text(service).c_str());
  TEST_ASSERT_EQUAL_INT(1, status(service)["today"]["total"].as<int>());
}

// Switching to Pushover and back to MQTT keeps the recipient id of the settings: the HTTPS message goes
// to the channel's name, the next MQTT message to ops (Node `switching channel back restores the MQTT recipients`).
void test_switching_channel_back_restores_mqtt_recipients()
{
  HookService service;
  answer_https(test_support::http_reply(200, R"({"status":1})"));
  step_now(service, critical());
  deliver(service);
  TEST_ASSERT_EQUAL_size_t(1, s_http.requests.size());
  TEST_ASSERT_EQUAL_STRING("ops", s_settings.recipient.c_str());
  s_channel = ChannelSettings{};
  step_now(service, { critical()[0], fault("LINK_DOWN", "c2", kT0) });
  deliver(service);
  JsonDocument payload;
  deserializeJson(payload, s_port.published.back().second);
  TEST_ASSERT_EQUAL_STRING("ops", payload["to"]);
  TEST_ASSERT_TRUE(stored(service)["log"][0]["channel"].isNull());
  TEST_ASSERT_EQUAL_STRING("mqtt", status(service)["path"]["channel"]);
}

// During an outage one alert makes one attempt with its retries per 15 min; a change of the channel settings ends the
// backoff (Node `backs off for 15 min after gatewayDown`).
void test_backs_off_for_15_min_after_gateway_down()
{
  HookService service;
  answer_https(test_support::no_connection("connect failed"));
  step_now(service, critical());
  TEST_ASSERT_TRUE(deliver(service).save);
  TEST_ASSERT_EQUAL_size_t(4, s_http.requests.size());
  const int64_t failed_at = s_mono;
  TEST_ASSERT_EQUAL_STRING("noAck", stored(service)["log"][0]["outcome"]);
  JsonDocument body = status(service);
  TEST_ASSERT_TRUE(body["path"]["gatewayDown"].as<bool>());
  TEST_ASSERT_EQUAL_INT64(kT0 + failed_at + kBackoffMs, body["path"]["backoffUntilMs"].as<int64_t>());
  TEST_ASSERT_EQUAL_INT(0, body["today"]["total"].as<int>());
  step_now(service, critical());
  TEST_ASSERT_EQUAL_STRING("path", queue_reasons(service).c_str());
  TEST_ASSERT_EQUAL_STRING("gatewayDown", warning_codes(status(service)).c_str());
  s_mono = failed_at + kBackoffMs - 1;
  step_now(service, critical());
  pump(service);
  pump(service);
  TEST_ASSERT_EQUAL_size_t(4, s_http.requests.size());
  TEST_ASSERT_EQUAL_size_t(1, stored(service)["log"].size());
  s_mono += 1;
  step_now(service, critical());
  deliver(service);
  TEST_ASSERT_EQUAL_size_t(8, s_http.requests.size());
  TEST_ASSERT_EQUAL_size_t(2, stored(service)["log"].size());
  TEST_ASSERT_EQUAL_INT64(kT0 + s_mono + kBackoffMs, status(service)["path"]["backoffUntilMs"].as<int64_t>());
  answer_https(test_support::http_reply(200, R"({"status":1,"request":"r-2"})"));
  step_now(service, critical());
  pump(service);
  TEST_ASSERT_EQUAL_size_t(8, s_http.requests.size());
  s_channel.pushover_user = kOtherUser;
  step_now(service, critical());
  deliver(service);
  TEST_ASSERT_EQUAL_size_t(9, s_http.requests.size());
  body = status(service);
  TEST_ASSERT_FALSE(body["path"]["gatewayDown"].as<bool>());
  TEST_ASSERT_TRUE(body["path"]["backoffUntilMs"].isNull());
}

// An alert queued behind the send that starts the backoff is held: `noAck` `noConnection`, no answer time, refunded,
// the backoff end unchanged; after the backoff its fault goes out (Node `holds SMS queued behind the send that started
// the backoff`).
void test_sms_queued_behind_the_failed_send_is_held()
{
  HookService service;
  answer_https(test_support::no_connection("connect failed"));
  const std::vector<Fault> both = { critical()[0], fault("LINK_DOWN", "c2", kT0) };
  step_now(service, critical());
  pump(service);
  step_now(service, both);
  TEST_ASSERT_EQUAL_size_t(2, stored(service)["inFlight"].size());
  deliver(service);
  const int64_t failed_at = s_mono;
  const int64_t until = status(service)["path"]["backoffUntilMs"].as<int64_t>();
  const PumpResult held = pump(service);
  TEST_ASSERT_TRUE(held.save);
  TEST_ASSERT_TRUE(held.result.has_value());
  TEST_ASSERT_EQUAL_STRING("noConnection", held.result->error.c_str());
  TEST_ASSERT_EQUAL_size_t(4, s_http.requests.size());
  JsonDocument file = stored(service);
  TEST_ASSERT_EQUAL_STRING("noAck", file["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_STRING("noConnection", file["log"][0]["error"]);
  TEST_ASSERT_TRUE(file["log"][0]["answeredMs"].isNull());
  TEST_ASSERT_EQUAL_INT(0, status(service)["today"]["total"].as<int>());
  TEST_ASSERT_EQUAL_size_t(0, file["inFlight"].size());
  TEST_ASSERT_EQUAL_INT64(until, status(service)["path"]["backoffUntilMs"].as<int64_t>());
  answer_https(test_support::http_reply(200, R"({"status":1,"request":"r-1"})"));
  s_mono = failed_at + kBackoffMs;
  step_now(service, both);
  deliver(service);
  TEST_ASSERT_EQUAL_size_t(5, s_http.requests.size());
  TEST_ASSERT_EQUAL_STRING("sent", stored(service)["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_size_t(2, stored(service)["log"][0]["faults"].size());
}

// The backoff ends exactly 15 min after the failed send: ready at the boundary, not one millisecond before; the
// gateway stays down until a message is sent.
void test_backoff_boundary()
{
  HookService service;
  answer_https(test_support::http_timeout());
  send_test(service);
  deliver(service);
  const int64_t failed_at = s_mono;
  s_mono = failed_at + kBackoffMs - 1;
  pump(service);
  TEST_ASSERT_FALSE(status(service)["path"]["backoffUntilMs"].isNull());
  TEST_ASSERT_FALSE(s_hook->ready(s_mono));
  s_mono += 1;
  pump(service);
  TEST_ASSERT_TRUE(status(service)["path"]["backoffUntilMs"].isNull());
  TEST_ASSERT_TRUE(s_hook->ready(s_mono));
  TEST_ASSERT_EQUAL_STRING("gatewayDown", warning_codes(status(service)).c_str());
}

// A settings change during the retries neither backs off nor marks the new settings down.
void test_settings_change_during_retries_does_not_back_off()
{
  HookService service;
  answer_https(test_support::no_connection("connect failed"));
  step_now(service, critical());
  pump(service);
  pump(service);
  TEST_ASSERT_EQUAL_size_t(1, s_http.requests.size());
  s_channel.pushover_user = kOtherUser;
  follow();
  deliver(service);
  TEST_ASSERT_EQUAL_size_t(4, s_http.requests.size());
  const JsonDocument body = status(service);
  TEST_ASSERT_FALSE(body["path"]["gatewayDown"].as<bool>());
  TEST_ASSERT_TRUE(body["path"]["backoffUntilMs"].isNull());
}

// A message queued on a channel no longer chosen is not sent and is refunded, without a configuration fault.
void test_sms_queued_on_a_changed_channel_is_refunded()
{
  HookService service;
  step_now(service, critical());
  s_channel = szybkisms_channel();
  follow();
  const PumpResult result = pump(service);
  TEST_ASSERT_TRUE(result.save);
  TEST_ASSERT_EQUAL_STRING("pushover", result.channel.c_str());
  TEST_ASSERT_EQUAL_size_t(0, s_http.requests.size());
  JsonDocument entry = stored(service)["log"][0];
  entry.remove("id");
  entry.remove("faults");
  entry.remove("text");
  std::string text;
  serializeJson(entry, text);
  const std::string expected =
      "{\"atMs\":" + std::to_string(kT0) +
      R"(,"severity":"critical","recovery":false,"recipient":"pushover","outcome":"configError","ref":"",)"
      R"("error":"recipientMissing","recipients":[{"id":"pushover","channel":"pushover","status":"failed",)"
      R"("hint":"recipientMissing","detail":"channel changed"}],"answeredMs":null,"channel":"pushover"})";
  TEST_ASSERT_EQUAL_STRING(expected.c_str(), text.c_str());
  TEST_ASSERT_EQUAL_INT(0, status(service)["today"]["total"].as<int>());
  TEST_ASSERT_TRUE(status(service)["path"]["configFault"].isNull());
}

// A message queued over MQTT under the HTTPS product is refused the same way once an HTTPS channel is chosen (its
// recipient entry names mqtt).
void test_mqtt_message_refused_after_switch()
{
  HookService service;
  s_channel = ChannelSettings{};
  step_now(service, critical());
  s_channel = pushover_channel();
  follow();
  const PumpResult result = pump(service);
  TEST_ASSERT_TRUE(result.result.has_value());
  TEST_ASSERT_TRUE(result.result->outcome == Outcome::ConfigError);
  TEST_ASSERT_EQUAL_STRING("mqtt", result.result->recipients[0].channel.c_str());
  TEST_ASSERT_EQUAL_size_t(0, s_port.published.size());
  TEST_ASSERT_TRUE(stored(service)["log"][0]["channel"].isNull());
}

// A change of the channel clears configFault and gatewayDown; the step that sees it asks for a save.
void test_channel_change_clears_config_fault_and_gateway_down()
{
  HookService service;
  answer_https(test_support::http_reply(401, R"({"status":0,"errors":["application token is invalid"]})"));
  step_now(service, {});
  send_test(service);
  deliver(service);
  JsonDocument body = status(service);
  TEST_ASSERT_EQUAL_STRING("configFault", warning_codes(body).c_str());
  TEST_ASSERT_EQUAL_STRING("unauthorized", body["warnings"][0]["error"]);
  answer_https(test_support::no_connection("connect failed"));
  send_test(service);
  deliver(service);
  TEST_ASSERT_EQUAL_STRING("gatewayDown,configFault", warning_codes(status(service)).c_str());
  s_channel = szybkisms_channel();
  TEST_ASSERT_TRUE(step_now(service, {}));
  body = status(service);
  TEST_ASSERT_EQUAL_STRING("", warning_codes(body).c_str());
  TEST_ASSERT_TRUE(body["path"]["configFault"].isNull());
  TEST_ASSERT_FALSE(body["path"]["gatewayDown"].as<bool>());
  TEST_ASSERT_TRUE(body["path"]["backoffUntilMs"].isNull());
}

// A change of the channel settings ends the backoff and clears gatewayDown.
void test_channel_settings_change_clears_gateway_down()
{
  HookService service;
  answer_https(test_support::no_connection("connect failed"));
  send_test(service);
  deliver(service);
  TEST_ASSERT_EQUAL_STRING("gatewayDown", warning_codes(status(service)).c_str());
  s_channel.pushover_user = kOtherUser;
  follow();
  TEST_ASSERT_FALSE(s_hook->gateway_down());
  TEST_ASSERT_EQUAL_STRING("", warning_codes(status(service)).c_str());
  TEST_ASSERT_TRUE(status(service)["path"]["backoffUntilMs"].isNull());
}

// A test message goes out during a running backoff, to the channel's one recipient.
void test_test_sms_goes_out_during_the_backoff()
{
  HookService service;
  answer_https(test_support::no_connection("connect failed"));
  send_test(service);
  deliver(service);
  TEST_ASSERT_FALSE(status(service)["path"]["backoffUntilMs"].isNull());
  answer_https(test_support::http_reply(200, R"({"status":1,"request":"r-4"})"));
  send_test(service);
  deliver(service);
  TEST_ASSERT_EQUAL_size_t(5, s_http.requests.size());
  TEST_ASSERT_EQUAL_STRING("sent", stored(service)["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_STRING("pushover", stored(service)["log"][0]["recipient"]);
}

// A recovery message goes through the HTTPS channel to its recipient, with the product name as the Pushover title.
void test_recovery_sms_goes_through_the_channel()
{
  HookService service;
  answer_https(test_support::http_reply(200, R"({"status":1})"));
  step_now(service, critical());
  deliver(service);
  s_mono += 15000;
  step_now(service, {});
  deliver(service);
  TEST_ASSERT_EQUAL_size_t(0, s_port.published.size());
  TEST_ASSERT_EQUAL_size_t(2, s_http.requests.size());
  JsonDocument request;
  deserializeJson(request, s_http.requests[1].body);
  TEST_ASSERT_EQUAL_STRING("Fixture", request["title"]);
  const JsonDocument file = stored(service);
  TEST_ASSERT_TRUE(file["log"][0]["recovery"].as<bool>());
  TEST_ASSERT_EQUAL_STRING("pushover", file["log"][0]["channel"]);
  TEST_ASSERT_EQUAL_STRING("pushover", file["log"][0]["recipient"]);
  TEST_ASSERT_EQUAL_STRING("sent", file["log"][0]["outcome"]);
}

// busy after its retries and a timeout also start the backoff; a timeout is not retried and the MQTT receiver is not
// marked silent.
void test_busy_and_timeout_start_the_backoff()
{
  HookService service;
  answer_https(test_support::http_reply(503, "{}"));
  send_test(service);
  deliver(service);
  TEST_ASSERT_EQUAL_size_t(4, s_http.requests.size());
  TEST_ASSERT_EQUAL_STRING("busy", stored(service)["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_INT64(kT0 + s_mono + kBackoffMs, status(service)["path"]["backoffUntilMs"].as<int64_t>());
  setUp();
  HookService silent;
  answer_https(test_support::http_timeout());
  send_test(silent);
  deliver(silent);
  TEST_ASSERT_EQUAL_size_t(1, s_http.requests.size());
  TEST_ASSERT_EQUAL_STRING("timeout", stored(silent)["log"][0]["outcome"]);
  const JsonDocument body = status(silent);
  TEST_ASSERT_TRUE(body["path"]["gatewayDown"].as<bool>());
  TEST_ASSERT_EQUAL_INT64(kT0 + s_mono + kBackoffMs, body["path"]["backoffUntilMs"].as<int64_t>());
  TEST_ASSERT_FALSE(body["path"]["bridgeSilent"].as<bool>());
}

// gatewayDown is cleared by the next sent message.
void test_gateway_down_is_cleared_by_a_sent_sms()
{
  HookService service;
  answer_https(test_support::no_connection("connect failed"));
  send_test(service);
  deliver(service);
  TEST_ASSERT_EQUAL_STRING("gatewayDown", warning_codes(status(service)).c_str());
  answer_https(test_support::http_reply(200, R"({"status":1,"request":"r-3"})"));
  send_test(service);
  deliver(service);
  const JsonDocument body = status(service);
  TEST_ASSERT_EQUAL_STRING("", warning_codes(body).c_str());
  TEST_ASSERT_FALSE(body["path"]["gatewayDown"].as<bool>());
  TEST_ASSERT_TRUE(body["path"]["backoffUntilMs"].isNull());
}

// Pushover without its user key: recipientMissing for every enabled severity, the alert waits for its recipient, the
// test message is refused and nothing is requested.
void test_recipient_missing_for_pushover_without_user_key()
{
  HookService service;
  s_channel.pushover_user.clear();
  step_now(service, critical());
  TEST_ASSERT_EQUAL_STRING("recipientMissing", warning_codes(status(service, false)).c_str());
  TEST_ASSERT_EQUAL_size_t(3, status(service, false)["warnings"][0]["severities"].size());
  TEST_ASSERT_EQUAL_STRING("recipient", queue_reasons(service).c_str());
  TEST_ASSERT_TRUE(send_test(service).refusal == TestRefusal::Recipient);
  pump(service);
  pump(service);
  TEST_ASSERT_EQUAL_size_t(0, s_http.requests.size());
}

// The MQTT warnings and notConfigured are absent with an HTTPS channel, and its test message goes to the channel's
// name.
void test_mqtt_warnings_absent_with_an_https_channel()
{
  HookService service;
  s_channel = szybkisms_channel();
  s_settings.prefix.clear();
  answer_https(test_support::http_reply(200, R"([{"id":"m-1","status_code":"QUEUED"}])"));
  step_now(service, {});
  TEST_ASSERT_EQUAL_STRING("", warning_codes(status(service, false)).c_str());
  TEST_ASSERT_EQUAL_STRING("", warning_codes(status(service, true, false)).c_str());
  TEST_ASSERT_EQUAL_size_t(0, service.warning_count(s_settings, false, false, s_hook));
  TEST_ASSERT_EQUAL_size_t(2, service.warning_count(s_settings, false, false));
  send_test(service);
  deliver(service);
  TEST_ASSERT_EQUAL_STRING("szybkisms", stored(service)["log"][0]["recipient"]);
  TEST_ASSERT_EQUAL_STRING("https://api.szybkisms.pl/rest/messages/sms", s_http.requests[0].url.c_str());
}

// A configuration fault of the HTTPS channel found before a request is a configFault warning until a message is
// sent; the message is refunded and the gateway is not marked down.
void test_https_config_fault_until_an_sms_is_sent()
{
  HookService service;
  step_now(service, critical());
  ChannelSettings broken = s_channel;
  broken.pushover_token.clear();
  s_hook->follow(broken, s_settings.name);
  deliver(service);
  TEST_ASSERT_EQUAL_size_t(0, s_http.requests.size());
  TEST_ASSERT_EQUAL_STRING("configError", stored(service)["log"][0]["outcome"]);
  JsonDocument body = status(service);
  TEST_ASSERT_EQUAL_INT64(kT0 + s_mono, body["path"]["configFault"]["atMs"].as<int64_t>());
  TEST_ASSERT_EQUAL_STRING("recipientMissing", body["path"]["configFault"]["error"]);
  TEST_ASSERT_FALSE(body["path"]["gatewayDown"].as<bool>());
  TEST_ASSERT_EQUAL_INT(0, body["today"]["total"].as<int>());
  follow();
  TEST_ASSERT_EQUAL_STRING("configFault", warning_codes(status(service)).c_str());
  answer_https(test_support::http_reply(200, R"({"status":1})"));
  step_now(service, critical());
  deliver(service);
  TEST_ASSERT_EQUAL_STRING("sent", stored(service)["log"][0]["outcome"]);
  TEST_ASSERT_EQUAL_STRING("", warning_codes(status(service)).c_str());
}

// With the hook given and the MQTT channel chosen the path names mqtt, no gateway state, and the MQTT warnings stay.
void test_mqtt_channel_path_with_the_hook()
{
  HookService service;
  s_channel = ChannelSettings{};
  step_now(service, {});
  TEST_ASSERT_EQUAL_STRING("{\"mqttEnabled\":true,\"connected\":true,\"lastAnswer\":null,\"configFault\":null,"
                           "\"bridgeSilent\":false,\"channel\":\"mqtt\",\"gatewayDown\":false,\"backoffUntilMs\":null}",
                           path_text(service).c_str());
  TEST_ASSERT_EQUAL_STRING("brokerDown", warning_codes(status(service, true, false)).c_str());
}

// The connection check runs through the hook's HTTPS client and redacts the stored secrets.
void test_check_runs_through_the_service()
{
  HookService service;
  follow();
  answer_https(test_support::http_reply(200, std::string(R"({"status":0,"errors":["bad )") + kPushToken + R"("]})"));
  CheckFields fields;
  fields.pushover_token = "form-token";
  fields.pushover_user = kPushUser;
  s_hook->start_check(Channel::Pushover, fields, s_mono);
  pump(service);
  TEST_ASSERT_FALSE(s_hook->take_check().has_value());
  pump(service);
  const std::optional<CheckResult> result = s_hook->take_check();
  TEST_ASSERT_TRUE(result.has_value());
  TEST_ASSERT_FALSE(result->ok);
  TEST_ASSERT_EQUAL_STRING("bad ***", result->detail.c_str());
  TEST_ASSERT_EQUAL_STRING("https://api.pushover.net/1/users/validate.json", s_http.requests[0].url.c_str());
}

// A configuration fault loaded from the state file survives the first step, whatever its channel; only a later change
// of the channel clears it.
void test_loaded_config_fault_survives_the_first_settings()
{
  JsonDocument file;
  deserializeJson(file, R"({"version":1,"state":{},"log":[],"path":{"configFault":{"atMs":5,"error":"unauthorized"}},)"
                        R"("inFlight":[]})");
  HookService service;
  TEST_ASSERT_TRUE(service.load(file.as<JsonVariantConst>()));
  step_now(service, {});
  TEST_ASSERT_EQUAL_STRING("configFault", warning_codes(status(service)).c_str());
  s_channel = szybkisms_channel();
  TEST_ASSERT_TRUE(step_now(service, {}));
  TEST_ASSERT_EQUAL_STRING("", warning_codes(status(service)).c_str());
}

// The fingerprint follows the channel and its own keys only.
void test_channel_fingerprint()
{
  const ChannelSettings base = pushover_channel();
  ChannelSettings other = base;
  TEST_ASSERT_EQUAL_UINT64(channel_fingerprint(base), channel_fingerprint(other));
  other.szybkisms_token = "x";
  TEST_ASSERT_EQUAL_UINT64(channel_fingerprint(base), channel_fingerprint(other));
  other.pushover_user = kOtherUser;
  TEST_ASSERT_NOT_EQUAL(channel_fingerprint(base), channel_fingerprint(other));
  ChannelSettings szybkisms = szybkisms_channel();
  const uint64_t before = channel_fingerprint(szybkisms);
  szybkisms.szybkisms_sandbox = true;
  TEST_ASSERT_NOT_EQUAL(before, channel_fingerprint(szybkisms));
  ChannelSettings mqtt;
  const uint64_t plain = channel_fingerprint(mqtt);
  mqtt.pushover_user = "x";
  TEST_ASSERT_EQUAL_UINT64(plain, channel_fingerprint(mqtt));
}

// The hook's retry note carries the cleaned detail of the failed attempt, once.
void test_retry_note_of_the_hook()
{
  HookService service;
  answer_https(test_support::no_connection("connect failed"));
  send_test(service);
  pump(service);
  pump(service);
  TEST_ASSERT_FALSE(s_hook->take_retry().has_value());
  pump(service);
  const std::optional<notify::Transport::RetryNote> note = s_hook->take_retry();
  TEST_ASSERT_TRUE(note.has_value());
  TEST_ASSERT_TRUE(note->outcome == Outcome::NoAck);
  TEST_ASSERT_EQUAL_STRING("connect failed", note->detail.c_str());
  TEST_ASSERT_FALSE(s_hook->take_retry().has_value());
}

// Runs the tests.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_alert_goes_through_the_https_channel);
  RUN_TEST(test_switching_channel_back_restores_mqtt_recipients);
  RUN_TEST(test_backs_off_for_15_min_after_gateway_down);
  RUN_TEST(test_sms_queued_behind_the_failed_send_is_held);
  RUN_TEST(test_backoff_boundary);
  RUN_TEST(test_settings_change_during_retries_does_not_back_off);
  RUN_TEST(test_sms_queued_on_a_changed_channel_is_refunded);
  RUN_TEST(test_mqtt_message_refused_after_switch);
  RUN_TEST(test_channel_change_clears_config_fault_and_gateway_down);
  RUN_TEST(test_channel_settings_change_clears_gateway_down);
  RUN_TEST(test_test_sms_goes_out_during_the_backoff);
  RUN_TEST(test_recovery_sms_goes_through_the_channel);
  RUN_TEST(test_busy_and_timeout_start_the_backoff);
  RUN_TEST(test_gateway_down_is_cleared_by_a_sent_sms);
  RUN_TEST(test_recipient_missing_for_pushover_without_user_key);
  RUN_TEST(test_mqtt_warnings_absent_with_an_https_channel);
  RUN_TEST(test_https_config_fault_until_an_sms_is_sent);
  RUN_TEST(test_mqtt_channel_path_with_the_hook);
  RUN_TEST(test_check_runs_through_the_service);
  RUN_TEST(test_loaded_config_fault_survives_the_first_settings);
  RUN_TEST(test_channel_fingerprint);
  RUN_TEST(test_retry_note_of_the_hook);
  return UNITY_END();
}
