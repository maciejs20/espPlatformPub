#pragma once

// Test helper: a fake HTTPS client of the notification channels (notify::https::HttpPort): records every begun
// request and answers it from
// `script` (called with the 1-based request number and the request), handed out by the next take(). A script that
// returns nothing leaves the request hanging (the port stays silent); `refuse` makes begin() fail; `hold` keeps an
// outcome back until it is cleared (a request still running).

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "https_transport.h"

namespace test_support
{

// The fake port.
class FakeHttpPort : public notify::https::HttpPort
{
public:
  using Script =
      std::function<std::optional<notify::https::HttpOutcome>(std::size_t, const notify::https::HttpRequest &)>;

  // Records the request and prepares its outcome; false while refusing.
  bool begin(const notify::https::HttpRequest &request) override
  {
    if (refuse)
    {
      return false;
    }
    requests.push_back(request);
    pending = script ? script(requests.size(), request) : std::nullopt;
    return true;
  }

  // The outcome of the last request, once, unless held.
  std::optional<notify::https::HttpOutcome> take() override
  {
    if (hold)
    {
      return std::nullopt;
    }
    std::optional<notify::https::HttpOutcome> out = std::move(pending);
    pending.reset();
    return out;
  }

  std::vector<notify::https::HttpRequest> requests;
  std::optional<notify::https::HttpOutcome> pending;
  Script script;
  bool refuse = false;
  bool hold = false;
};

// An HTTP reply outcome.
inline notify::https::HttpOutcome http_reply(int status, std::string body)
{
  notify::https::HttpOutcome outcome;
  outcome.kind = notify::https::HttpOutcome::Kind::Reply;
  outcome.reply = { status, std::move(body) };
  return outcome;
}

// A no-connection outcome with the client's reason.
inline notify::https::HttpOutcome no_connection(std::string detail)
{
  notify::https::HttpOutcome outcome;
  outcome.kind = notify::https::HttpOutcome::Kind::NoConnection;
  outcome.detail = std::move(detail);
  return outcome;
}

// A timeout outcome.
inline notify::https::HttpOutcome http_timeout()
{
  notify::https::HttpOutcome outcome;
  outcome.kind = notify::https::HttpOutcome::Kind::Timeout;
  return outcome;
}

} // namespace test_support
