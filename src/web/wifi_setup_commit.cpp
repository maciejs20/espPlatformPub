// Weak default of the product hook web::wifi_setup_commit() (docs/contract.md section 26): a product without the
// Wi-Fi setup wizard stores nothing, so a trial that reaches Saving ends as saveFailed.

#include "web/wifi_setup.h"

namespace web
{

// See web/wifi_setup.h: nothing stored.
[[gnu::weak]] bool wifi_setup_commit(const char *, const char *)
{
  return false;
}

} // namespace web
