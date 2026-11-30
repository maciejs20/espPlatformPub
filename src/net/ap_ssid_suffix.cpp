// Weak default of the optional product hook net::ap_ssid_suffix (contract section 4.5, since 0.27.0): no product
// suffix, the AP name keeps the MAC suffix.  A separate translation unit so the compiler never inlines this default
// into net::ap_ssid() and a product's strong definition always wins at link time.

#include "net/net.h"

namespace net
{

// See net.h: false = no product suffix (the MAC suffix is used).  Any task.
[[gnu::weak]] bool ap_ssid_suffix(char (&)[kApSsidSuffixCap])
{
  return false;
}

} // namespace net
