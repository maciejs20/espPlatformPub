#pragma once

// Text with every control character 0x00-0x1F, a quote, a backslash and a Polish letter, and its JSON string literal
// as JavaScript JSON.stringify writes it (ECMA-262 QuoteJSONString: \b \t \n \f \r short, the rest \u00xx in lower
// case, '"' and '\' escaped, other bytes as they are). Used by the tests of every JSON string escaper.

#include <string>
#include <string_view>

namespace json_escape_cases
{

// 36 bytes (the letter takes two UTF-8 bytes); holds a NUL, so always used with its size.
inline constexpr std::string_view kText{ "\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f"
                                         "\x10\x11\x12\x13\x14\x15\x16\x17\x18\x19\x1a\x1b\x1c\x1d\x1e\x1f"
                                         "\"\\ł",
                                         36 };
// JSON.stringify(kText).
inline constexpr std::string_view kJson = "\"\\u0000\\u0001\\u0002\\u0003\\u0004\\u0005\\u0006\\u0007"
                                          "\\b\\t\\n\\u000b\\f\\r\\u000e\\u000f"
                                          "\\u0010\\u0011\\u0012\\u0013\\u0014\\u0015\\u0016\\u0017"
                                          "\\u0018\\u0019\\u001a\\u001b\\u001c\\u001d\\u001e\\u001f"
                                          "\\\"\\\\ł\"";

// "x" + kText + "x", for a field the module trims before it writes it.
inline std::string padded_text()
{
  return "x" + std::string(kText) + "x";
}

// JSON.stringify(padded_text()).
inline std::string padded_json()
{
  return "\"x" + std::string(kJson.substr(1, kJson.size() - 2)) + "x\"";
}

} // namespace json_escape_cases
