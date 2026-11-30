// Request decisions of the HTTPS channels (https_api.h).

#include "https_api.h"

#include <array>
#include <string>

namespace notify::https
{

namespace
{

// Node's sms.errors.clearFlag, the refusal of a `<secret>Clear` flag that is not a boolean.
constexpr const char *kClearFlag = "Znacznik usunięcia: wybierz tak lub nie.";
// Node's sms.errors.channel, the refusal of the channel of a check body.
constexpr const char *kCheckChannel = "Kanał: wybierz szybkisms.pl albo Pushover.";
// The key of the channel in a check body.
constexpr std::string_view kCheckChannelKey = "channel";

// Node's sms.errors.<key> of each channel key, by ChannelKeys member order.
constexpr std::array<const char *, 8> kKeyTexts = {
  "Kanał: MQTT, szybkisms.pl albo Pushover.",
  "Token szybkisms.pl: 1–256 znaków ASCII bez spacji.",
  "Numer telefonu: pełny polski numer, bez numerów specjalnych.",
  "Typ SMS: 1 (PRO), 3 (ECO) albo 4 (2WAY).",
  "Nadawca: do 11 znaków A–Z a–z 0–9 spacja . -",
  "Tryb testowy: wybierz tak lub nie.",
  "Token Pushover: dokładnie 30 liter i cyfr.",
  "Klucz użytkownika Pushover: dokładnie 30 liter i cyfr.",
};

// Whether `field` is `<secret><clear_suffix>` of one of the three secrets.
bool clear_flag(std::string_view field, const ChannelKeys &keys)
{
  for (const char *secret : { keys.szybkisms_token, keys.pushover_token, keys.pushover_user })
  {
    if (field == std::string(secret) + keys.clear_suffix)
    {
      return true;
    }
  }
  return false;
}

} // namespace

// See https_api.h.
const char *refusal_text(std::string_view field, bool unknown, const ChannelKeys &keys)
{
  const char *unknown_text = notify::refusal_text(Field::Unknown, 1);
  if (unknown)
  {
    return unknown_text;
  }
  const std::array<const char *, 8> order = { keys.channel,          keys.szybkisms_token,   keys.szybkisms_number,
                                              keys.szybkisms_type,   keys.szybkisms_sender,  keys.szybkisms_sandbox,
                                              keys.pushover_token,   keys.pushover_user };
  for (std::size_t index = 0; index < order.size(); ++index)
  {
    if (field == order[index])
    {
      return kKeyTexts[index];
    }
  }
  if (clear_flag(field, keys))
  {
    return kClearFlag;
  }
  return field == kCheckChannelKey ? kCheckChannel : unknown_text;
}

// See https_api.h.
RequestReply check_refusal(const CheckBody &body, const ChannelKeys &keys)
{
  if (body.field.empty())
  {
    return { 200, nullptr, nullptr };
  }
  return { 400, refusal_text(body.field, body.unknown, keys), body.field.c_str() };
}

// See https_api.h.
RequestReply check_reply(CheckReply reply)
{
  return reply == CheckReply::NoService ? RequestReply{ 404, kNotFoundText, nullptr }
                                        : RequestReply{ 200, nullptr, nullptr };
}

// See https_api.h.
void page_channel_json(const ChannelKeys &keys, JsonObject page)
{
  JsonObject out = page["channelKeys"].to<JsonObject>();
  out["channel"] = keys.channel;
  out["szybkismsToken"] = keys.szybkisms_token;
  out["szybkismsNumber"] = keys.szybkisms_number;
  out["szybkismsType"] = keys.szybkisms_type;
  out["szybkismsSender"] = keys.szybkisms_sender;
  out["szybkismsSandbox"] = keys.szybkisms_sandbox;
  out["pushoverToken"] = keys.pushover_token;
  out["pushoverUser"] = keys.pushover_user;
  out["clearSuffix"] = keys.clear_suffix;
  out["setSuffix"] = keys.set_suffix;
}

} // namespace notify::https
