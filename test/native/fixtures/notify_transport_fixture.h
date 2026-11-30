#pragma once

// Fixture of the notifier transport and service tests (lib/notify/notify_transport, notify_service): a fake MQTT port
// and two service configurations on top of the policy fixture. Service A = zteBridge order, recipient required,
// recovery on, 1 window, log 100, outbox 16; service B = generic contract, recipient optional, recovery off,
// 4 windows, log 3, outbox 2, faults max 5; both as in a private build (Config::zte = kZteFormat). kServicePublic =
// service A as in a public build (no zteBridge format). Used by test/native/notify/test_notify_{transport,service,
// mqtt_format}.

#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "notify_fixture.h"
#include "notify_transport.h"

namespace fixture
{

inline constexpr Config kServiceA = { kCatalogue, kTexts, 1,     true, true, false, 100, "Fixture", "fixture",
                                      Contract::ZteOrder, "fix", 20, 16, 100, &kZteFormat };
inline constexpr Config kServiceB = { kCatalogue, kTexts, 4,     false, false, true, 3, "Fixture", "fixture",
                                      Contract::Generic,  "fix", 5,  2, 100, &kZteFormat };
inline constexpr Config kServicePublic = with_zte(kServiceA, nullptr);

// Fake MQTT port: records every publish; `refuse` makes publish return -1; ids in `acks` are acknowledged.
struct FakePort : Port
{
  std::vector<std::pair<std::string, std::string>> published;
  std::set<int> acks;
  bool refuse = false;
  bool ack_all = false;

  // Records the message and returns its id (index), or -1 when refusing.
  int publish(std::string_view topic, std::string_view payload) override
  {
    if (refuse)
    {
      return -1;
    }
    published.emplace_back(std::string(topic), std::string(payload));
    return static_cast<int>(published.size()) - 1;
  }

  // Whether the broker acknowledged `id`.
  bool acked(int id) override
  {
    return ack_all || acks.count(id) != 0;
  }
};

// The JSON text of a value written by `write(JsonObject|JsonArray)`.
template <typename Root, typename Fn> std::string json_of(Fn write)
{
  JsonDocument doc;
  write(doc.to<Root>());
  std::string out;
  serializeJson(doc, out);
  return out;
}

} // namespace fixture
