// The zteBridge order format of the notifier (notify_transport.h ZteFormat): its contract spec, payload function, JSON
// value and texts. Only a private build references kZteFormat (op. 2026-11-26, Z-983), so a public image links
// nothing of this file; scan_release.py --public refuses an image that holds `/sms/send`.

#include "notify_transport.h"

#include <ArduinoJson.h>

namespace notify
{

namespace
{

// zteBridge topics under the prefix and its answer rule (sms-alerts.md §Transport).
constexpr ContractSpec kZteSpec = { "/sms/send", "/sms/sent", true, &order_payload };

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
const ZteFormat kZteFormat = { &kZteSpec, "zte", "zteBridge (<prefix>/sms/send)", "Ogólny (<prefix>/notify)",
                               "Format wiadomości MQTT: wybierz Ogólny albo zteBridge." };

} // namespace notify
