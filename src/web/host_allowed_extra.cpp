// Weak default of the optional product hook web::host_allowed_extra (contract section 4.1): false, only the device's
// own names pass the DNS-rebinding guard.  A separate translation unit so the compiler never inlines this default into
// http_server.cpp and a product's strong definition always wins at link time.

#include "web/http_server.h"

namespace web
{

// See http_server.h: false = no extra names.  httpd task; constant.
[[gnu::weak]] bool host_allowed_extra(const char *)
{
  return false;
}

} // namespace web
