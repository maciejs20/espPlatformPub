// Weak default of the optional product hook web::auth_unreadable_opens_setup (contract section 4.1, since 0.33.0):
// false, an unreadable stored hash fails closed (503 until a read succeeds).  A separate translation unit so the
// compiler never inlines this default into auth.cpp and a product's strong definition always wins at link time.

#include "web/auth.h"

namespace web
{

// See auth.h: false = fail closed.  Any task; constant.
[[gnu::weak]] bool auth_unreadable_opens_setup()
{
  return false;
}

} // namespace web
