#pragma once

// HTTP status lines of the web server (since 0.32.0): every status code a handler or the server sends has its line
// here.  A code without a line was sent before 0.32.0 as "500 Internal Server Error" (the wizard's "HTTP 500" after a
// 202); scripts/build/check_status_codes.py fails when a sent literal is missing from this table.
//
// Pure: callable from any task (no shared state).

namespace http_status
{

// "<code> <reason phrase>" (RFC 9110) for a listed status, nullptr for any other.
const char *line(int status);

} // namespace http_status
