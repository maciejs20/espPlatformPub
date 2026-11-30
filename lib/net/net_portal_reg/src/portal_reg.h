#pragma once

// startupPortal registration contract of the panel (hardware-free).
//
// The panel registers itself at startupPortal like the Node portalAgent does for a Docker app (rule
// "startup-portal.md", section "ESP32 devices", op. 2026-10-25; portal sources startupPortal agent/index.cjs and
// src/web/routes/register.js): POST <registry>/api/register with a JSON body, 200 or 409 = registered, discovery
// through GET /api/register/ping at the product's fixed portal name, then at the address a one-shot mDNS query names
// (portal_mdns.h; op. 2026-11-02: the portal is never assumed on the MQTT broker host), heartbeat every 300 s with
// +-10 % jitter, backoff after failures.  This library holds the texts, checks and the schedule; the net task
// (src/net/startup_portal/) runs the schedule and the portal task the exchanges.
//
// Threads: the free functions are pure and callable from any task.  A Scheduler object has no lock: one owner task
// (the net task) calls it.

#include <ArduinoJson.h>

#include <cstddef>
#include <cstdint>

namespace portal_reg
{

// --- contract values (startupPortal agent/index.cjs, rule "startup-portal.md") ---

// Registration API port of startupPortal (PORTAL_REGISTRY_PORT default; the default port of a registry URL setting).
constexpr uint16_t kRegistryPort = 8098;
// Heartbeat interval (PORTAL_INTERVAL_MS default); the portal marks an entry stale after its TTL.
constexpr uint32_t kHeartbeatMs = 300000;
// First attempt after the uplink came up (INITIAL_DELAY_MS of portalAgent; "2 s after the STA link is up").
constexpr uint32_t kFirstDelayMs = 2000;
// Backoff after failures: kBackoffBaseMs * 2^(n-1), the exponent capped at kBackoffMaxShift, the delay capped at
// kHeartbeatMs (portalAgent schedule()).
constexpr uint32_t kBackoffBaseMs = 5000;
constexpr uint8_t kBackoffMaxShift = 6;
// A discovered registry is searched again after this many failed registrations (REDISCOVER_AFTER_FAILS).
constexpr uint8_t kRediscoverAfterFails = 3;
// Paths of the registration API.
inline constexpr char kRegisterPath[] = "/api/register";
inline constexpr char kPingPath[] = "/api/register/ping";
// `service` of the ping answer that identifies startupPortal.
inline constexpr char kPingService[] = "startupPortal";

// --- the panel's own entry (rule "startup-portal.md", ESP32 devices) ---

// Health probe path of the portal: GET /health/live answers 200 {"status":"ok"} without login (src/web/api_status.cpp).
inline constexpr char kHealthPath[] = "/health/live";
// Tile group and icon (the rule's icon list; `home` for a house controller).
inline constexpr char kGroup[] = "Dom";
inline constexpr char kIcon[] = "home";
// Port of the panel's web server (the portal proxy target).
constexpr uint16_t kPanelPort = 80;

// --- limits ---

// Longest registry URL setting ("http://" + host (63) + ":" + port (5) + "/" fits).
constexpr size_t kUrlMax = 96;
// Longest host name of a registry URL (RFC 1035 name length).
constexpr size_t kHostMax = 63;
// Longest Bearer token.
constexpr size_t kTokenMax = 64;
// Longest slug: `^[a-z0-9][a-z0-9-]{0,30}$` (the portal's vhost label rule).
constexpr size_t kSlugMax = 31;
// Longest vhost name of a registration answer kept for the status (`<slug>.<portal domain>`).
constexpr size_t kVhostMax = 95;
// Token value of a settings patch that removes the stored token (an empty value keeps it).
inline constexpr char kTokenRemove[] = "-";

// Parsed registry address.  Only plain http without path is accepted: the registration API is LAN-only.
struct RegistryUrl
{
  char host[kHostMax + 1] = {};
  uint16_t port = kRegistryPort;
};

// Fields of one registration; every pointer must be non-null.
struct Registration
{
  const char *slug;
  const char *name;
  const char *target_host; // the panel's own uplink address (dotted IPv4)
  const char *version;     // firmware version (meta.version)
  const char *description; // tile description, a product contract value (net::portal_description() of
                           // net/product_net.h, since 0.9.31)
};

// True when `slug` fits `^[a-z0-9][a-z0-9-]{0,30}$` (the panel's host name used as slug).
bool slug_valid(const char *slug);

// Parses "http://host[:port][/]": host letters, digits, '.', '-' (1..kHostMax); port 1..65535, default
// kRegistryPort.  False for anything else (another scheme, a path, a query, user info, over kUrlMax); `out` is then
// unspecified.
bool parse_registry_url(const char *url, RegistryUrl &out);

// True for a registry URL setting: empty (discovery) or a URL parse_registry_url() accepts.
bool url_setting_valid(const char *url);

// True for a token setting: empty (no token) or 1..kTokenMax printable ASCII characters without space (0x21..0x7E).
bool token_setting_valid(const char *token);

// True when the Bearer token goes with a request: a token is set and the registry is the configured URL.  A registry
// found by discovery gets none, since any LAN host can answer the ping or forge an mDNS announcement.
bool send_token(bool url_configured, bool token_set);

// Writes "http://host:port" into `buf`.  Returns its length; 0 and `buf` empty (when `len` > 0) when it does not fit.
size_t format_base_url(const RegistryUrl &url, char *buf, size_t len);

// First discovery candidate: the fixed portal name the product supplies (net::portal_discovery_host() of
// net/product_net.h) with port kRegistryPort.  False when `host` is null, empty, longer than kHostMax or has a
// character other than a letter, digit, '.' or '-' (the name step is skipped then; mDNS follows).
bool discovery_candidate(const char *host, RegistryUrl &out);

// True for an address the portal accepts as a target: loopback 127/8 or RFC 1918 (10/8, 172.16/12, 192.168/16).
// `ip` in host order (first octet in the top byte).
bool private_ipv4(uint32_t ip);

// Writes the POST /api/register body with the portalAgent fields (slug, name, description, group, icon,
// target{scheme,host,port}, health{mode,path}, link, route, meta{version,container}) into `buf`, without heap.
// Returns the JSON length; 0 and `buf` empty (when `len` > 0) when it does not fit or a value would need a JSON
// escape (a control character, quote or backslash).
size_t build_register_body(const Registration &reg, char *buf, size_t len);

// True when a GET /api/register/ping answer of `len` bytes identifies startupPortal ({"service":"startupPortal"}).
bool is_portal_ping(const char *body, size_t len, ArduinoJson::Allocator *alloc);

// Copies `hostname` (or `record.hostname`) of a registration answer into `out` (portalAgent register()).  False and
// `out` empty when the answer is not JSON, has neither field, or the name does not fit.
bool extract_vhost(const char *body, size_t len, char *out, size_t out_len, ArduinoJson::Allocator *alloc);

// True for the statuses that mean "registered": 200, and 409 (a static entry of the portal shadows the slug).
bool is_registered_status(int status);

// True for the answers retrying soon will not change: 400 validation, 401 token, 403 source network, 503 portal
// without a configured token.  The next try waits the full heartbeat interval.
bool is_permanent_status(int status);

// Delay before the next attempt: kHeartbeatMs with no failure, else the backoff of `fail_count` failures (capped at
// kHeartbeatMs); both +-10 % from `random32` (any uniformly distributed 32-bit value).
uint32_t next_delay_ms(uint32_t fail_count, uint32_t random32);

// State of the registration (status snapshot, `portalState` of /api/status).
enum class State : uint8_t
{
  Disabled,   // switched off in the settings
  Waiting,    // no uplink address, or access point / service mode: no registration
  BadSlug,    // the host name does not fit the slug rule
  BadAddress, // the own uplink address is neither loopback nor RFC 1918
  Searching,  // the first attempt is pending, or a discovery found the portal and the registration follows
  NotFound,   // no registry URL, and no portal answered at the product's fixed name nor through mDNS
  Registered, // the last registration was answered 200 or 409
  Rejected,   // the last answer was 400, 401, 403 or 503: next try after the full interval
  Error,      // transport error or another HTTP status: backoff
};

// API name of a state ("disabled", "waiting", "bad_slug", "bad_address", "searching", "not_found", "registered",
// "rejected", "error").
const char *state_name(State s);

// Inputs of one Scheduler::poll().
struct Input
{
  bool enabled = false;        // portal_enabled
  bool uplink_up = false;      // the uplink has an address and the panel runs in normal mode (no AP / service)
  uint32_t ip = 0;             // own uplink address, host order
  bool slug_ok = false;        // slug_valid() of the host name
  bool url_configured = false; // portal_url is set (no discovery)
};

// What the owner does after a poll.
enum class Action : uint8_t
{
  None,
  Discover, // GET /api/register/ping at the fixed name, then at the mDNS answer; then discovery_done()
  Register, // POST /api/register at the configured or discovered registry, then register_done()
};

// Heartbeat schedule of portalAgent: the first attempt kFirstDelayMs after the uplink came up, a heartbeat every
// kHeartbeatMs (+-10 %), backoff after failures, permanent errors wait the full interval, a discovered registry is
// searched again after kRediscoverAfterFails failures, a changed own address registers again at once.  Without the
// conditions (switched off, no uplink, bad slug or address) it forgets everything, so their return starts anew.
//
// Transitions (S = state):
//   poll, disabled                 -> S Disabled, idle
//   poll, no uplink / ip 0         -> S Waiting, idle
//   poll, slug invalid             -> S BadSlug, idle
//   poll, address not private      -> S BadAddress, idle
//   poll, conditions met, idle     -> S Searching, armed, attempt at now + kFirstDelayMs
//   poll, armed, own address moved -> attempt at now
//   poll, armed, attempt due       -> Discover (no URL, registry unknown) or Register
//   discovery_done(found)          -> registry known, address failures 0, attempt at now (S unchanged)
//   discovery_done(not found)      -> S NotFound, failures + 1, backoff
//   register_done(200 / 409)       -> S Registered, failures and address failures 0, heartbeat
//   register_done(400/401/403/503) -> S Rejected, failures + 1, address failures 0, heartbeat interval
//   register_done(other / < 1)     -> S Error, failures + 1, address failures + 1, backoff by the address
//                                     failures; a discovered registry is forgotten at every
//                                     kRediscoverAfterFails-th address failure (A2-06, Z-861)
//   reset()                        -> idle (settings changed)
// Times are millis() values compared wrap-safe; "armed" is an explicit flag, never a zero deadline.
class Scheduler
{
public:
  // Forgets the registry and the failures (a settings change); the next poll with the conditions met arms the first
  // attempt kFirstDelayMs later.
  void reset();

  // Updates the state from `in` and tells whether an attempt is due at `now`.
  Action poll(uint32_t now, const Input &in);

  // Result of a Discover action.  Returns true when it is worth a log line: found, or the first "not found" after
  // another state.
  bool discovery_done(bool found, uint32_t now, uint32_t random32);

  // Result of a Register action: the HTTP status, or a value below 1 when no answer came (transport error, request
  // not built).  Returns true when it is worth a log line: a change of state, a registration after another state, or
  // a failure count that is a power of two (portalAgent logs the same way).
  bool register_done(int http_status, uint32_t now, uint32_t random32);

  State state() const { return state_; }
  // HTTP status of the last registration answer; 0 before one and while idle, negative for a transport error.
  int http_status() const { return http_; }
  uint32_t fail_count() const { return fails_; }
  // True while a discovered registry is in use (cleared by rediscovery, idle and reset()).
  bool registry_known() const { return registry_known_; }

private:
  // Enters an idle state: nothing armed, registry and failures forgotten.
  void idle(State s);

  State state_ = State::Disabled;
  bool armed_ = false;
  bool registry_known_ = false;
  uint32_t next_ms_ = 0;
  uint32_t last_ip_ = 0;
  // Consecutive failures of any kind (discovery backoff, fail_count(), log throttle).
  uint32_t fails_ = 0;
  // Transient registration failures at the current address since it was found, registered or rejected: the
  // registration backoff and the rediscovery rule count only these (A2-06).
  uint32_t addr_fails_ = 0;
  int http_ = 0;
};

} // namespace portal_reg
