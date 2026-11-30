// HTTP status lines (see web_http_status.h).  The table is read by scripts/build/check_status_codes.py: keep one
// `{<code>, "<line>"}` row per status.

#include "web_http_status.h"

namespace http_status
{

// Reason phrases of RFC 9110 section 15, one `{code, line}` row per status.
const char *line(int status)
{
  static constexpr struct
  {
    int code;
    const char *text;
  } kLines[] = {
      {200, "200 OK"},
      {202, "202 Accepted"},
      {204, "204 No Content"},
      {302, "302 Found"},
      {304, "304 Not Modified"},
      {400, "400 Bad Request"},
      {401, "401 Unauthorized"},
      {403, "403 Forbidden"},
      {404, "404 Not Found"},
      {405, "405 Method Not Allowed"},
      {408, "408 Request Timeout"},
      {409, "409 Conflict"},
      {411, "411 Length Required"},
      {413, "413 Payload Too Large"},
      {414, "414 URI Too Long"},
      {429, "429 Too Many Requests"},
      {431, "431 Request Header Fields Too Large"},
      {500, "500 Internal Server Error"},
      {503, "503 Service Unavailable"},
  };
  for (const auto &l : kLines)
  {
    if (l.code == status)
    {
      return l.text;
    }
  }
  return nullptr;
}

} // namespace http_status
