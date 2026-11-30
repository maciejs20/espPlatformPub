// Server error replies of the web server (see web_http_error.h).

#include "web_http_error.h"

namespace http_error
{

// Texts for the user (Polish, the panel's language), each naming the status.
const char *text(uint16_t status)
{
  switch (status)
  {
  case 400: return "błędne żądanie (HTTP 400)";
  case 404: return "nie ma takiego adresu (HTTP 404)";
  case 405: return "ta metoda nie jest obsługiwana (HTTP 405)";
  case 408: return "urządzenie nie dostało całego żądania na czas (HTTP 408)";
  case 414: return "adres żądania za długi (HTTP 414)";
  case 431: return "nagłówki żądania za duże (HTTP 431)";
  case 500: return "błąd wewnętrzny urządzenia (HTTP 500), spróbuj ponownie";
  default: return nullptr;
  }
}

// A seen code is false; a new one takes a free slot (true) or, with the table full, is false.
bool OncePerCode::first(uint16_t status)
{
  for (uint8_t i = 0; i < count_; ++i)
  {
    if (seen_[i] == status)
    {
      return false;
    }
  }
  if (count_ >= kSlots)
  {
    return false;
  }
  seen_[count_++] = status;
  return true;
}

} // namespace http_error
