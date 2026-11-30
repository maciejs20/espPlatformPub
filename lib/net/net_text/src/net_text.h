#pragma once

// Text of network addresses in fixed buffers (Z-515): the net task builds its status snapshot and its log lines from
// these instead of the Arduino String of IPAddress::toString() and macAddress(), whose heap allocation fails on a
// board short of internal RAM (a null String turned into a crash in the Ethernet poll, first KC868-A8 run 0.3.32).
// The texts equal the Arduino ones: "a.b.c.d" with decimal octets, MAC "AA:BB:CC:DD:EE:FF" in upper-case hex.
//
// Pure logic: callable from any task (no shared state).

#include <cstddef>
#include <cstdint>

namespace net_text
{

// Buffer sizes with the NUL: "255.255.255.255" and "AA:BB:CC:DD:EE:FF".
constexpr std::size_t kIpv4Cap = 16;
constexpr std::size_t kMacCap = 18;

// Writes the dotted IPv4 text of `octets` (first octet first) into `out` of `cap` bytes.  false and `out` empty (when
// `cap` > 0) when `cap` is below kIpv4Cap.
bool ipv4(const std::uint8_t (&octets)[4], char *out, std::size_t cap);

// Same text from an IPv4 address word as lwIP stores it (ip4_addr_t.addr, esp_ip4_addr_t.addr): network byte order in
// memory, so on the little-endian ESP32 the first octet is the lowest byte (`addr & 0xFF`). Same result and failures
// as the octet form.
bool ipv4(std::uint32_t addr, char *out, std::size_t cap);

// Parses dotted decimal IPv4 text into `out` (first octet first): exactly 4 parts separated by '.', each 1-3 digits
// with a value 0-255 and no leading zero (only "0" itself starts with 0), no blanks, signs, hex or anything after the
// fourth part. false and `out` unchanged for nullptr or any other text.
bool parse_ipv4(const char *text, std::uint8_t (&out)[4]);

// The same, into an address word in the order of ipv4(std::uint32_t) (lwIP network order, first octet lowest byte).
bool parse_ipv4(const char *text, std::uint32_t &out);

// Writes the MAC text of `bytes` into `out` of `cap` bytes.  false and `out` empty (when `cap` > 0) when `cap` is
// below kMacCap or `bytes` is nullptr (no address, e.g. no BSSID while not connected).
bool mac(const std::uint8_t *bytes, char *out, std::size_t cap);

// Parses the MAC text "AA:BB:CC:DD:EE:FF" (hex pairs, either case, ':' separated, nothing after) into `out`.  false
// and `out` unchanged for nullptr, empty, short, long or malformed text.
bool parse_mac(const char *text, std::uint8_t (&out)[6]);

// MAC the CLU emulation reports in discovery, CONFIG.JSON and CONFIG.TXT (Z-869, op. 2026-10-28: the active
// interface, as on the wire and in `ipconfig`): the uplink MAC text of the net snapshot when it parses; else, on a
// board with Ethernet, the Ethernet link MAC text (known before link up); else the Wi-Fi station MAC `sta`.
void pick_report_mac(const char *status_mac, const char *eth_mac, bool has_ethernet, const std::uint8_t (&sta)[6],
                     std::uint8_t (&out)[6]);

// Buffer of an AP name suffix with its terminator: at most 4 characters (since 0.27.0).
inline constexpr std::size_t kApSuffixCap = 5;

// Longest AP name (802.11 SSID: at most 32 bytes).
inline constexpr std::size_t kApSsidMax = 32;

// true when `s` is a usable AP name suffix: 1 to 4 characters, each a letter or a digit.  false for nullptr, empty
// or 5+ characters.
bool ap_suffix_ok(const char *s);

// Writes the MAC suffix of an AP name, "%02X%02X" of the last two bytes of `mac`, into `out`.
void mac_suffix(const std::uint8_t (&mac)[6], char (&out)[kApSuffixCap]);

// Writes the AP name `prefix` + `suffix` into `out` of `cap` bytes.  false and `out` empty (when `cap` > 0) when a
// part is nullptr, the name does not fit `cap` or is longer than kApSsidMax characters.
bool ap_ssid(const char *prefix, const char *suffix, char *out, std::size_t cap);

// Owner of a radio scan (since 0.32.0): the AP channel survey, the settings page, the reconnect, the roaming, the
// Wi-Fi setup trial.
enum class ScanOwner : std::uint8_t
{
  Survey,
  Page,
  Reconnect,
  Roam,
  Trial,
};

// Log name of a scan owner: "survey", "page", "reconnect", "roam", "trial"; "?" for a value outside the enum.
const char *scan_owner_name(ScanOwner owner);

// Log name of an ESP-IDF Wi-Fi mode (wifi_mode_t): 0 "off", 1 "STA", 2 "AP", 3 "AP+STA", else "?".
const char *wifi_mode_name(std::uint8_t mode);

// Log name of an ESP-IDF power save type (wifi_ps_type_t): 0 "none", 1 "min-modem", 2 "max-modem", else "?".
const char *ps_name(std::uint8_t ps);

// Wi-Fi protocol bits of esp_wifi_get_protocol (since 0.32.0; WIFI_PROTOCOL_11B 1, 11G 2, 11N 4, LR 8, 11A 0x10,
// 11AC 0x20, 11AX 0x40 in esp_wifi_types_generic.h, IDF 5.5).
constexpr std::uint8_t kProto11b = 0x01;
constexpr std::uint8_t kProto11g = 0x02;
constexpr std::uint8_t kProto11n = 0x04;
constexpr std::uint8_t kProtoLr = 0x08;
constexpr std::uint8_t kProto11a = 0x10;
constexpr std::uint8_t kProto11ac = 0x20;
constexpr std::uint8_t kProto11ax = 0x40;
// Buffer of protocol_text: "b/g/n/LR/a/ac/ax" with the NUL.
constexpr std::size_t kProtocolCap = 20;

// Writes the protocol bits as "b/g/n" (order b g n LR a ac ax; "none" without a bit) into `out`; false and "" (when
// cap > 0) when cap < kProtocolCap or `out` is nullptr.
bool protocol_text(std::uint8_t bits, char *out, std::size_t cap);

// Log name of an ESP-IDF auth mode (wifi_auth_mode_t, IDF 5.5 values 0-16), e.g. "open", "WPA2-PSK"; else "?".
const char *auth_name(std::uint8_t mode);

} // namespace net_text

// Broker URL of the MQTT settings.  Own namespace: an image without MQTT links none of it
// (project_config.SYMBOL_RULES, Z-927).
namespace net_broker
{

// Longest host name of a broker URL (RFC 1035 name length).
constexpr std::size_t kHostMax = 63;

// Broker address: the URL always names the port ("mqtt://host:port", "mqtts://host:port"; operator
// decision 2026-10-12, docs/clu-plugins.md 10); there is no default port.
struct BrokerUrl
{
  bool tls = false;               // "mqtts://"
  char host[kHostMax + 1] = {};   // host name or IPv4 address
  uint16_t port = 0;              // 1-65535
};

// Parses "mqtt://host:port" or "mqtts://host:port".  The host is letters, digits, '-' and '.', not
// empty, at most kHostMax characters; the port is 1-65535 without leading zeros.  Nothing may
// follow the port.  Returns false for anything else; `out` is then unspecified.
bool parse_broker_url(const char *url, BrokerUrl &out);

} // namespace net_broker
