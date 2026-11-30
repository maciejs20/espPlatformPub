#pragma once

// JSON helpers shared by the files of lib/notify/notify_service (internal): text and number of a JSON value, an
// optional number member and the recipients of an answer. Pure: any task.

#include <ArduinoJson.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "notify_transport.h"

namespace notify::detail
{

// Text of a JSON value, or "".
std::string text_or(JsonVariantConst value);
// A number of a JSON value, or nothing.
std::optional<int64_t> number_of(JsonVariantConst value);
// The JSON of the recipients of an answer.
void recipients_json(const std::vector<AnswerRecipient> &recipients, JsonArray out);
// Writes member `key`: the number, or null.
void optional_json(JsonObject out, const char *key, const std::optional<int64_t> &value);

} // namespace notify::detail
