#pragma once

// Host and origin checks of HTTP requests that reach the panel web server.
//
// Captive portal: in AP mode the panel DNS server answers every name with the panel address, so
// OS probes (Android connectivitycheck.gstatic.com/generate_204, Apple captive.apple.com/
// hotspot-detect.html, Windows www.msftconnecttest.com/...) reach the panel web server with a foreign
// Host header. Redirecting such a request to the panel page makes the OS open the setup by itself.
// Recognition is by host name, not by path, so new probes work without changes.
//
// Cross-site requests: Basic auth credentials are sent by the browser automatically, also when
// another page makes the request (CSRF). A state change is accepted only when the browser marks it
// as coming from the panel page itself (Origin equal to Host, Sec-Fetch-Site not cross-site).
//
// DNS rebinding: a page of another site whose name now resolves to the panel is same-origin with its own Host, so
// every request (reads, page files and the WebSocket upgrade too) must name the panel by one of its own names
// (guard_host, op. 2026-11-06).
//
// Pure logic, no threads or state – tested natively (test/native/web/test_captive_host).

#include <cstddef>
#include <cstdint>

namespace captive
{

// true = `host` (Host header value, may contain ":port" and a trailing dot) points to the panel:
// equal (case-insensitive) to one of the names in `own` (IP addresses, host name, name.local;
// empty entries and nullptr are skipped). A missing header (nullptr/empty) and an IPv6 literal
// ("[...]") also count as the panel – there is no ground for a redirect.
bool is_own_host(const char *host, const char *const *own, size_t own_count);

// true = `host` is exactly one of the panel's own names in `own` (Z-871, op. 2026-10-28: the DNS-rebinding guard of
// state changes while no admin password is set).  Same name rules as is_own_host() (case-insensitive, ":port" and a
// trailing dot stripped, empty entries skipped), but a missing or empty Host, an empty name and an IPv6 literal
// ("[...]") are refused: only an exact own address or name passes.
bool is_panel_host(const char *host, const char *const *own, size_t own_count);

// true = a request whose socket has the local address `local_addr` arrived on the configuration AP whose address is
// `ap_addr` (both dotted IPv4 text): only such a request may be redirected to the setup page, never one that came over
// the uplink while the AP still runs.  An empty or missing address of either is false (no ground for a redirect).
bool arrived_on_ap(const char *local_addr, const char *ap_addr);

// true = a state-changing request with these headers may come from the panel page.
// `origin`, `host`, `fetch_site` are the values of Origin, Host and Sec-Fetch-Site; nullptr when
// the header is missing. Rules:
//  - Sec-Fetch-Site "cross-site" or "same-site" → false (another site or another host of it);
//  - Origin present → it must be "http://<host>" or "https://<host>" with exactly the Host value
//    (case-insensitive); "null" (sandboxed or file page) and a missing Host → false;
//  - no Origin and no cross-site mark → true (non-browser clients: curl, scripts, older browsers).
bool same_origin_request(const char *origin, const char *host, const char *fetch_site);

// true = `vhost` is the name startupPortal gave this device at its last answered registration (`registered`) and has
// the form "<hostname>.<domain>": `hostname` (not empty) first, a dot, then a domain of lower-case letters, digits,
// '-' and '.' with at least one inner dot, no leading, trailing or double dot.  Anything else is not an own name.
bool portal_vhost_ok(bool registered, const char *vhost, const char *hostname);

// Verdict of the DNS-rebinding guard of every request (op. 2026-11-06, audit W-06).
enum class HostVerdict : std::uint8_t
{
  Allow,    // serve the request
  Redirect, // a foreign name on the configuration AP: redirect a GET to the setup page (captive portal)
  Refuse,   // a foreign, missing or IPv6-literal Host: refuse (a rebound name of another site)
};

// Guard of every request: `path` (URI without the query; nullptr = "") under "/health/" or equal to "/health" →
// Allow (the startupPortal probe is exempt whatever Host it sends); `host` exactly one of `own` (is_panel_host) →
// Allow; otherwise a GET (`is_get`) that arrived on the configuration AP (`on_ap`, arrived_on_ap) → Redirect, else
// Refuse.
HostVerdict guard_host(const char *path, const char *host, const char *const *own, size_t own_count, bool is_get,
                       bool on_ap);

// The guard's verdict after the product's extra names (contract section 4.1, host_allowed_extra): a Refuse or Redirect
// becomes Allow when `host` is not nullptr and `extra(host)` is true; Allow stays.  `extra` (nullptr = no extra names)
// is called only for a verdict it can change.
HostVerdict allow_extra_host(HostVerdict verdict, const char *host, bool (*extra)(const char *));

} // namespace captive
