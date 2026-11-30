#pragma once

// Text helpers of the HTTPS channel replies, internal to lib/notify/notify_https (https_reply.cpp): a detail made safe
// (no phone number, no 30 character key, one line, at most kDetailMax UTF-16 units), the reading of a reply body as
// Node reads it (WHATWG UTF-8 decoding, then JSON.parse) and JavaScript's String(), truthiness and `=== 1` of a parsed
// value. Pure: any task.

#include <optional>
#include <string>
#include <string_view>

#include "https_json.h"

namespace notify::https::detail
{

// What replaces a secret, a phone number or a key in a detail.
inline constexpr std::string_view kRedacted = "***";
// U+FFFD in UTF-8: the replacement character of a decoder and of a lone surrogate on a page.
inline constexpr std::string_view kReplacementUtf8 = "\xEF\xBF\xBD";

// Every run of JavaScript white space as one space, the ends trimmed (`replace(/\s+/g, ' ').trim()`).
std::string fold_spaces(std::string_view text);
// Makes a text safe for a detail (clean of the Node channels module).
std::string clean(std::string_view text);
// Parses a reply body as Node reads it; nothing when it is not JSON or longer than kReplyMax bytes.
std::optional<json::Value> parse_reply(std::string_view body);
// The number of a literal as JavaScript reads it (the nearest double).
double number_of(const json::Value &value);
// JavaScript's String(value) of a parsed JSON value.
std::string js_string(const json::Value &value);
// JavaScript truthiness of a parsed JSON value.
bool truthy(const json::Value &value);
// `value === 1` of JavaScript.
bool is_one(const json::Value &value);
// `value.errors.join('; ')` cleaned, '' unless `errors` is an array (Pushover's reasons).
std::string reasons_of(const json::Value &value);

} // namespace notify::https::detail
