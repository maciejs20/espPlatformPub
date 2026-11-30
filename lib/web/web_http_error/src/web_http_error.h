#pragma once

// Server error replies of the web server (since 0.32.0): the once-per-code guard of the logs of src/web (a status
// without a status line, an httpd error), and the Polish text of an httpd error status for the JSON reply of an
// `/api/` request.
//
// Threads: OncePerCode works on its own object (one owner or the caller's lock, not thread-safe).

#include <cstdint>

namespace http_error
{

// Polish text of the JSON error reply of an httpd error status (400, 404, 405, 408, 414, 431, 500); nullptr for any
// other (the caller writes "błąd urządzenia (HTTP <n>)").
const char *text(uint16_t status);

// True for the first call per status code; 16 fixed slots, a code that finds the table full gets false (logged no
// more).
class OncePerCode
{
public:
  bool first(uint16_t status);

private:
  static constexpr uint8_t kSlots = 16;
  uint16_t seen_[kSlots] = {};
  uint8_t count_ = 0;
};

} // namespace http_error
