#pragma once

// Request decisions of the HTTPS channels, pure part: the Polish refusal of a channel key, a `<secret>Clear` flag or
// the `channel` of a check body (Node's `sms.errors.*` texts), the answer of a refused check body and the answer of the
// connection check route. Sending and the wait for the owner task stay in src/notify. Pure: any task.

#include <cstdint>
#include <string_view>

#include "https_settings.h"
#include "notify_api.h"

namespace notify::https
{

// Answer of a connection check handed to the owner task.
enum class CheckReply : uint8_t
{
  Done,       // the check ended with its result
  NoService,  // the owner task has not run its first pass
  Unanswered, // the owner did not end the check within the wait, or the request slot stayed busy
};

// Answer of a check before the owner's first pass: Node's error.notFoundMessage (its 404 without the service).
inline constexpr const char *kNotFoundText = "Ten adres panelu nie istnieje.";

// Writes `channelKeys{channel, szybkismsToken, szybkismsNumber, szybkismsType, szybkismsSender, szybkismsSandbox,
// pushoverToken, pushoverUser, clearSuffix, setSuffix}` into the page member `page` (docs/contract.md §31).
void page_channel_json(const ChannelKeys &keys, JsonObject page);
// The refusal text of a channel key, of a `<secret>Clear` flag or of the `channel` of a check body; the unknown-field
// text when `unknown` or for any other key.
const char *refusal_text(std::string_view field, bool unknown, const ChannelKeys &keys);
// The refusal of a check body (check_body): 400 with its text and field (`field` points into `body`, which must
// outlive the answer), or 200 when the check may go.
RequestReply check_refusal(const CheckBody &body, const ChannelKeys &keys);
// The answer of a check: 404 before the owner's first pass, else 200 (the result, or a check that did not end in
// time: ok false with the timeout detail, built by the caller).
RequestReply check_reply(CheckReply reply);

} // namespace notify::https
