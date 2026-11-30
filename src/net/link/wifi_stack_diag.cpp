// Diagnostics of the Wi-Fi stack configuration (since 0.32.0, contract section 27): what the IDF Wi-Fi stack holds at
// the start of the net task (it may have loaded `nvs.net80211` written by an older firmware before setup(); stalls of
// the configuration AP disappeared after a full flash erase, cause unproven, op. 2026-11-20: diagnostics only, no fix)
// and the radio settings of the AP at every AP start.  Never the SSID or password text.  Built only on boards with the
// feature `wifi`.  Net task only.

#include "net/internal/state.h"

#include <esp_wifi.h>
#include <nvs.h>

#include <cstdio>

#include "core/log.h"
#include "net_text.h"

// The protocol bits and auth names of lib/net/net_text follow the IDF values.
static_assert(WIFI_PROTOCOL_11B == net_text::kProto11b && WIFI_PROTOCOL_11G == net_text::kProto11g &&
                  WIFI_PROTOCOL_11N == net_text::kProto11n && WIFI_PROTOCOL_LR == net_text::kProtoLr,
              "Wi-Fi protocol bits differ from net_text");
static_assert(WIFI_AUTH_OPEN == 0 && WIFI_AUTH_WPA2_PSK == 3 && WIFI_AUTH_OWE == 9 && WIFI_AUTH_WPA_ENTERPRISE == 16,
              "Wi-Fi auth modes differ from net_text::auth_name");

namespace net::internal
{

namespace
{

// NVS namespace of the IDF Wi-Fi stack's stored configuration.
constexpr const char *kWifiNvsNamespace = "nvs.net80211";

// Entries of the stack's NVS namespace (an iterator search, which creates nothing); -1 when the search fails.
int nvs_entry_count()
{
  nvs_iterator_t it = nullptr;
  esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, kWifiNvsNamespace, NVS_TYPE_ANY, &it);
  if (err == ESP_ERR_NVS_NOT_FOUND)
  {
    return 0;
  }
  int n = 0;
  while (err == ESP_OK)
  {
    ++n;
    err = nvs_entry_next(&it);
  }
  nvs_release_iterator(it);
  return err == ESP_ERR_NVS_NOT_FOUND ? n : -1;
}

// "HT20" / "HT40" of an interface's bandwidth, "?" when it cannot be read.
const char *bandwidth_name(wifi_interface_t ifx)
{
  wifi_bandwidth_t bw = WIFI_BW_HT20;
  if (esp_wifi_get_bandwidth(ifx, &bw) != ESP_OK)
  {
    return "?";
  }
  return bw == WIFI_BW_HT40 ? "HT40" : (bw == WIFI_BW_HT20 ? "HT20" : "?");
}

// Protocol text of an interface into `out` ("?" when it cannot be read).
void protocol_of(wifi_interface_t ifx, char (&out)[net_text::kProtocolCap])
{
  uint8_t bits = 0;
  if (esp_wifi_get_protocol(ifx, &bits) != ESP_OK || !net_text::protocol_text(bits, out, sizeof out))
  {
    std::snprintf(out, sizeof out, "?");
  }
}

// "<cc> <first>-<last> <auto|manual>" of the country setting into `out` ("?" when it cannot be read).
void country_of(char (&out)[24])
{
  wifi_country_t c = {};
  if (esp_wifi_get_country(&c) != ESP_OK)
  {
    std::snprintf(out, sizeof out, "?");
    return;
  }
  std::snprintf(out, sizeof out, "%c%c %u-%u %s", c.cc[0], c.cc[1], static_cast<unsigned>(c.schan),
                static_cast<unsigned>(c.schan + c.nchan - 1), c.policy == WIFI_COUNTRY_POLICY_AUTO ? "auto" : "manual");
}

} // namespace

// See state.h: one line with what the stack holds; every value read separately, "?" for a failed read.
void wifi_stack_log_start()
{
  const int entries = nvs_entry_count();
  char nvs[12];
  if (entries < 0)
  {
    std::snprintf(nvs, sizeof nvs, "?");
  }
  else
  {
    std::snprintf(nvs, sizeof nvs, "%d", entries);
  }
  wifi_config_t sta = {};
  const bool sta_ok = esp_wifi_get_config(WIFI_IF_STA, &sta) == ESP_OK;
  wifi_config_t ap = {};
  const bool ap_ok = esp_wifi_get_config(WIFI_IF_AP, &ap) == ESP_OK;
  char proto[net_text::kProtocolCap];
  protocol_of(WIFI_IF_STA, proto);
  wifi_ps_type_t ps = WIFI_PS_NONE;
  const char *ps_text = esp_wifi_get_ps(&ps) == ESP_OK ? net_text::ps_name(static_cast<uint8_t>(ps)) : "?";
  char country[24];
  country_of(country);
  LOGI(kTag,
       "Wi-Fi stack at start: nvs.net80211 %s entries; STA ssid %s, bssid %s, ch %d; AP ssid %s, ch %d; protocol STA "
       "%s; bandwidth STA %s; PS %s; country %s",
       nvs, !sta_ok ? "?" : (sta.sta.ssid[0] != 0 ? "set" : "empty"),
       !sta_ok ? "?" : (sta.sta.bssid_set ? "set" : "no"),
       sta_ok ? static_cast<int>(sta.sta.channel) : -1, !ap_ok ? "?" : (ap.ap.ssid[0] != 0 ? "set" : "empty"),
       ap_ok ? static_cast<int>(ap.ap.channel) : -1, proto, bandwidth_name(WIFI_IF_STA), ps_text, country);
}

// See state.h: protocol, bandwidth, client limit and security of the AP interface just started.
void wifi_ap_radio_log()
{
  char proto[net_text::kProtocolCap];
  protocol_of(WIFI_IF_AP, proto);
  wifi_config_t ap = {};
  const bool ok = esp_wifi_get_config(WIFI_IF_AP, &ap) == ESP_OK;
  LOGI(kTag, "AP radio: protocol %s, bandwidth %s, max clients %d, auth %s", proto, bandwidth_name(WIFI_IF_AP),
       ok ? static_cast<int>(ap.ap.max_connection) : -1,
       ok ? net_text::auth_name(static_cast<uint8_t>(ap.ap.authmode)) : "?");
}

} // namespace net::internal
