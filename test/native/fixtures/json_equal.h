#pragma once

// Test helper: deep comparison of two JSON values as JavaScript's assert.deepStrictEqual sees parsed JSON (object key
// order ignored, arrays in order, numbers by value); the first difference is named by its path.

#include <ArduinoJson.h>

#include <string>

namespace test_support
{

// "" when equal, else the path of the first difference and both values.
inline std::string json_difference(JsonVariantConst actual, JsonVariantConst expected, const std::string &path = "$")
{
  const auto shown = [](JsonVariantConst value) {
    std::string text;
    serializeJson(value, text);
    return text;
  };
  const std::string where = path + ": got " + shown(actual) + ", expected " + shown(expected);
  if (expected.is<JsonObjectConst>())
  {
    if (!actual.is<JsonObjectConst>() || actual.size() != expected.size())
    {
      return where;
    }
    for (JsonPairConst pair : expected.as<JsonObjectConst>())
    {
      const JsonVariantConst other = actual[pair.key()];
      if (other.isUnbound())
      {
        return path + "." + pair.key().c_str() + ": missing";
      }
      const std::string inner = json_difference(other, pair.value(), path + "." + pair.key().c_str());
      if (!inner.empty())
      {
        return inner;
      }
    }
    return "";
  }
  if (expected.is<JsonArrayConst>())
  {
    if (!actual.is<JsonArrayConst>() || actual.size() != expected.size())
    {
      return where;
    }
    for (size_t i = 0; i < expected.size(); ++i)
    {
      const std::string inner = json_difference(actual[i], expected[i], path + "[" + std::to_string(i) + "]");
      if (!inner.empty())
      {
        return inner;
      }
    }
    return "";
  }
  if (expected.is<bool>() || actual.is<bool>())
  {
    return actual.is<bool>() && expected.is<bool>() && actual.as<bool>() == expected.as<bool>() ? "" : where;
  }
  if (expected.is<double>())
  {
    return actual.is<double>() && actual.as<double>() == expected.as<double>() ? "" : where;
  }
  if (expected.is<const char *>())
  {
    return actual.is<const char *>() && std::string(actual.as<const char *>()) == expected.as<const char *>() ? ""
                                                                                                               : where;
  }
  return actual.isNull() && expected.isNull() ? "" : where;
}

} // namespace test_support
