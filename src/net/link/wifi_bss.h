#pragma once

// One ESP-IDF scan record as the Wi-Fi libraries see it (since 0.32.0 shared by the reconnect / roam scans of
// wifi_roam.cpp and the AP map of wifi_ap_map.cpp; one copy, defined in wifi_ap_map.cpp).  Feature `wifi`, net task.

#include <esp_wifi_types.h>

#include "net_wifi_roam.h"

namespace net::internal
{

// SSID, BSSID, primary channel, RSSI and security class of `rec`.
wifi_roam::Bss bss_of(const wifi_ap_record_t &rec);

} // namespace net::internal
