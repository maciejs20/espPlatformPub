// Requests of the HTTPS channels (https_channels.h): a send through szybkisms.pl or Pushover, the connection check,
// the readiness of the chosen channel.

#include "https_channels.h"

#include <initializer_list>

#include "https_number.h"
#include "json_escape.h"

namespace notify::https
{

namespace
{

// JSON.stringify of a text (lib/web/json_buf).
using json_escape::quoted;

// szybkisms.pl (GSMService) REST API: base URLs, Bearer token, `POST /messages/sms` answering an array of messages
// with `status_code` QUEUED or REJECTED, `GET /account` answering `{login, credit, currency}` (zteBridge
// `src/gateway/szybkisms.js`, fact F-08, official SDK 4.0.1; the same constants as channels.js).
constexpr std::string_view kSzybkismsBase = "https://api.szybkisms.pl/rest";
constexpr std::string_view kSzybkismsSandboxBase = "https://api.szybkisms.pl/rest-sandbox";
// Pushover API (https://pushover.net/api, read 2026-11-13 for channels.js): JSON bodies, success is HTTP 200
// `{"status": 1, "request": "<uuid>"}`, `users/validate.json` answers `status` 1 and the active `devices`.
constexpr const char *kPushoverMessagesUrl = "https://api.pushover.net/1/messages.json";
constexpr const char *kPushoverValidateUrl = "https://api.pushover.net/1/users/validate.json";
// Normal priority: no sound override, no emergency retries (an emergency message needs retry and expire fields).
constexpr int kPushoverPriorityNormal = 0;

// A header list from name and value pairs.
std::vector<Header> headers_of(std::initializer_list<Header> list)
{
  return std::vector<Header>(list);
}

// Base URL of szybkisms.pl.
std::string szybkisms_base(bool sandbox)
{
  return std::string(sandbox ? kSzybkismsSandboxBase : kSzybkismsBase);
}

// The Authorization header of szybkisms.pl.
Header bearer(std::string_view token)
{
  return { "Authorization", "Bearer " + std::string(token) };
}

// The Accept header both channels send.
Header accept_json()
{
  return { "Accept", "application/json" };
}

// The Content-Type header of a JSON body.
Header content_json()
{
  return { "Content-Type", "application/json" };
}

} // namespace

// See https_channels.h.
std::optional<HttpRequest> szybkisms_request(const ChannelSettings &settings, std::string_view text)
{
  const NumberCheck number = check_number(settings.szybkisms_number);
  if (!number.allowed)
  {
    return std::nullopt;
  }
  HttpRequest request;
  request.method = HttpMethod::Post;
  request.url = szybkisms_base(settings.szybkisms_sandbox) + "/messages/sms";
  request.headers = headers_of({ bearer(settings.szybkisms_token), accept_json(), content_json() });
  request.body = "{\"recipients\":" + quoted(number.number) + ",\"message\":" + quoted(text) +
                 ",\"type\":" + std::to_string(settings.szybkisms_type) + ",\"unicode\":false";
  if (!settings.szybkisms_sender.empty())
  {
    request.body += ",\"sender\":" + quoted(settings.szybkisms_sender);
  }
  request.body += "}";
  return request;
}

// See https_channels.h.
HttpRequest pushover_request(const ChannelSettings &settings, std::string_view name, std::string_view text)
{
  HttpRequest request;
  request.method = HttpMethod::Post;
  request.url = kPushoverMessagesUrl;
  request.headers = headers_of({ accept_json(), content_json() });
  request.body = "{\"token\":" + quoted(settings.pushover_token) +
                 ",\"user\":" + quoted(settings.pushover_user) + ",\"message\":" + quoted(text) +
                 ",\"title\":" + quoted(name) +
                 ",\"priority\":" + std::to_string(kPushoverPriorityNormal) + "}";
  return request;
}

// See https_channels.h.
std::optional<HttpRequest> check_request(Channel channel, const CheckFields &fields)
{
  HttpRequest request;
  if (channel == Channel::Szybkisms)
  {
    request.method = HttpMethod::Get;
    request.url = szybkisms_base(fields.szybkisms_sandbox) + "/account";
    request.headers = headers_of({ bearer(fields.szybkisms_token), accept_json() });
    return request;
  }
  if (channel == Channel::Pushover)
  {
    request.method = HttpMethod::Post;
    request.url = kPushoverValidateUrl;
    request.headers = headers_of({ accept_json(), content_json() });
    request.body = "{\"token\":" + quoted(fields.pushover_token) + ",\"user\":" + quoted(fields.pushover_user) + "}";
    return request;
  }
  return std::nullopt;
}

// See https_channels.h.
bool channel_ready(const ChannelSettings &settings)
{
  switch (settings.channel)
  {
  case Channel::Mqtt:
    return true;
  case Channel::Szybkisms:
    return !settings.szybkisms_token.empty() && check_number(settings.szybkisms_number).allowed;
  case Channel::Pushover:
    return !settings.pushover_token.empty() && !settings.pushover_user.empty();
  }
  return false;
}

// See https_channels.h.
std::string_view host_of(std::string_view url)
{
  constexpr std::string_view kScheme = "https://";
  if (!url.starts_with(kScheme))
  {
    return {};
  }
  const std::string_view rest = url.substr(kScheme.size());
  return rest.substr(0, rest.find_first_of(":/?#"));
}

} // namespace notify::https
