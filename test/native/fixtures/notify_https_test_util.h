#pragma once

// Test helper of the HTTPS channel suites (test_notify_https_*): parses a vector's JSON text, compares a result with
// the vector's expected JSON naming the case and the first difference, the channel keys of the vectors (the source
// key names) and the channel settings and product name of a vector's settings object. Test support, not production
// code.

#include <unity.h>

#include <ArduinoJson.h>

#include <string>

#include "https_settings.h"
#include "json_equal.h"

namespace test_support
{

// The channel keys of the Node vectors (the source's key names, its suffixes and its older MQTT channel name).
inline constexpr notify::https::ChannelKeys kVectorKeys = {
  "smsChannel",          "smsSzybkismsToken", "smsSzybkismsNumber", "smsSzybkismsType", "smsSzybkismsSender",
  "smsSzybkismsSandbox", "smsPushoverToken",  "smsPushoverUser",    "Clear",            "Set",
  "ztebridge"
};
// The key of the product name in a vector's settings object.
inline constexpr const char *kVectorNameKey = "smsName";

// Parses a vector text; fails the test when it is no JSON.
inline JsonDocument parse(const char *text)
{
  JsonDocument doc;
  TEST_ASSERT_TRUE_MESSAGE(deserializeJson(doc, text) == DeserializationError::Ok, "vector JSON");
  return doc;
}

// Fails with the case name and the first difference.
inline void expect_same(JsonVariantConst actual, JsonVariantConst expected, const std::string &name)
{
  const std::string difference = test_support::json_difference(actual, expected);
  TEST_ASSERT_TRUE_MESSAGE(difference.empty(), (name + " " + difference).c_str());
}

// The channel settings of a vector's settings object (already normalized by the generator).
inline notify::https::ChannelSettings channel_settings_of(JsonObjectConst json)
{
  notify::https::ChannelSettings settings;
  TEST_ASSERT_NULL_MESSAGE(notify::https::normalize(json, kVectorKeys, settings), "vector settings");
  return settings;
}

// The product name of a vector's settings object (the default name of the vectors when absent).
inline std::string name_of_settings(JsonObjectConst json)
{
  return json[kVectorNameKey].is<const char *>() ? json[kVectorNameKey].as<std::string>() : std::string("Device");
}

} // namespace test_support
