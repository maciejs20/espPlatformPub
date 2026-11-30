#pragma once

// Web lines of configuration-AP clients (since 0.28.0, op. 2026-11-20, Z-936 of the product it grew in): which TCP
// connections and HTTP requests of an AP client reach the web server and what it answered, so an AP setup problem
// shows whether the client's traffic arrives at all.  A small budget of lines per client address keeps a looping
// captive-portal probe from flooding the log.  Pure logic without hardware; src/web/http_server.cpp reads the peer
// address, asks the Budget and logs the lines.
//
// Kept apart from captive_host (Host and origin checks, a security decision): this library only decides what is
// logged, and reuses captive::HostVerdict for the verdict text.
//
// Threads: the formatters are pure; Budget has one owner, the httpd task (not thread-safe).

#include <cstddef>
#include <cstdint>

#include "captive_host.h"

namespace ap_diag
{

// Lines per client address and AP run: a phone's captive-portal check opens a few connections and requests; 8 lines
// show its first attempt in full without flooding the log (op. 2026-11-20).
constexpr std::uint8_t kApWebLinesPerClient = 8;
constexpr std::uint8_t kClients = 4;        // addresses followed at once; the AP admits 4 (Arduino softAP default)
constexpr std::size_t kPathMax = 64;        // longest logged path (characters), the rest is cut
constexpr std::size_t kHostMax = 64;        // longest logged Host (characters), the rest is cut
constexpr std::size_t kLineCap = 192;       // longest line incl. NUL (test_request_longest_fits)

// IPv4 address and port of a client socket.
struct Peer
{
  std::uint8_t ip[4] = {};
  std::uint16_t port = 0;
};

// What to do with a line of a client: log it, log the suppression line instead (once, when the budget just ended),
// or drop it.
enum class Decision : std::uint8_t
{
  Log,
  Suppressed,
  Drop,
};

// Line budget per client address for one AP run; the oldest followed address is replaced by a new one.
class Budget
{
public:
  // Starts counting anew when `run` (the AP run number of the net snapshot) differs from the last one seen.
  void sync_run(std::uint16_t run);
  // Returns the decision for one more line of the client `ip` and counts it.
  Decision take(const std::uint8_t (&ip)[4]);

private:
  struct Entry
  {
    std::uint8_t ip[4] = {};
    std::uint8_t used = 0;   // lines taken, kApWebLinesPerClient + 1 once the suppression line went out
    std::uint32_t order = 0; // insertion number, 0 = free
  };
  Entry entries_[kClients];
  std::uint32_t next_order_ = 1;
  std::uint16_t run_ = 0;
  bool run_known_ = false;
};

// Writes `AP web: <ip>:<port> connected (fd <fd>, clients <n> of <limit>)`; returns false and "" (cap > 0) when it
// does not fit.
bool format_connected(const Peer &p, int fd, unsigned clients, unsigned limit, char *out, std::size_t cap);
// Writes `AP web: <ip>:<port> refused: no free web session (limit <limit>)`; false as above.
bool format_refused(const Peer &p, unsigned limit, char *out, std::size_t cap);
// Writes `AP web: <ip> <method> <path> host <host> -> <verdict>`; `path` has `path_len` characters (no query), cut
// at kPathMax; `host` nullptr = `-`, cut at kHostMax.  False as above.
bool format_request(const std::uint8_t (&ip)[4], const char *method, const char *path, std::size_t path_len,
                    const char *host, captive::HostVerdict verdict, char *out, std::size_t cap);
// Writes `AP web: <ip> further lines suppressed until the AP restarts`; false as above.
bool format_suppressed(const std::uint8_t (&ip)[4], char *out, std::size_t cap);

} // namespace ap_diag
