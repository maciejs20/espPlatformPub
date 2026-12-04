// The zteBridge order format of the notifier (notify_transport.h ZteFormat): its contract spec, payload function, JSON
// value and texts. Only a private build references kZteFormat (op. 2026-11-26, Z-983), so a public image links
// nothing of this file; scan_release.py --public refuses an image that holds `/sms/send`.

#include "notify_transport.h"

#include <ArduinoJson.h>

namespace notify
{

namespace
{

// The zteBridge order topic and its answer topic: fixed, the prefix setting does not apply (op. 2026-12-01,
// sms-alerts-impl.md §Transport; zteBridge docs/mqtt.md: `<its prefix>/sms/send`, answer `<its prefix>/sms/sent`, its
// prefix being /internet/mc889). The receiver always answers.
constexpr const char *kZteSendTopic = "/internet/mc889/sms/send";
constexpr ContractSpec kZteSpec = { kZteSendTopic, "/internet/mc889/sms/sent", true, false, &order_payload };

} // namespace

// See notify_transport.h.
std::string order_payload(const PayloadInput &input)
{
  JsonDocument doc;
  doc["to"] = input.message.recipient;
  doc["text"] = input.message.text;
  doc["ref"] = input.ref;
  std::string payload;
  serializeJson(doc, payload);
  return payload;
}

// See notify_transport.h.
const ZteFormat kZteFormat = { &kZteSpec,
                               kZteSendTopic,
                               "zte",
                               "zteBridge (/internet/mc889/sms/send)",
                               "Ogólny (<prefix>/notify)",
                               "Format wiadomości MQTT: wybierz Ogólny albo zteBridge." };

} // namespace notify
