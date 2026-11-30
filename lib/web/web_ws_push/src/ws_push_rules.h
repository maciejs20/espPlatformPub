#pragma once

// Decisions of the WebSocket status push of the web server (operator 2026-11-02, docs/contract.md section 16): the
// table of the connected clients and its cap, the handshake verdict with its close code, the origin rule, when a push
// is due, when a silent client gets a ping or is dropped, what a frame from a client does, the header of a server
// frame (RFC 6455 5.2), the relation of the cap to the web client limit, and the log-once flags per kind.
//
// Pure logic, no sockets, no clock: times are milliseconds since start passed in (wrap-safe within 2^31 ms).  A
// ClientTable and an EventLog belong to one task (the web server task in the firmware), no lock; the free functions
// are callable from any task.

#include <cstddef>
#include <cstdint>

namespace ws_push
{

// Opcodes of RFC 6455 5.2 the push sends or receives.
inline constexpr std::uint8_t kOpContinuation = 0x0;
inline constexpr std::uint8_t kOpText = 0x1;
inline constexpr std::uint8_t kOpBinary = 0x2;
inline constexpr std::uint8_t kOpClose = 0x8;
inline constexpr std::uint8_t kOpPing = 0x9;
inline constexpr std::uint8_t kOpPong = 0xA;

// Close codes of RFC 6455 7.4.1 the server sends: the push is switched off (going away), a cross-site page (policy
// violation), a client frame above kClientFrameMax (message too big), every client place taken (try again later).
inline constexpr std::uint16_t kCloseGoingAway = 1001;
inline constexpr std::uint16_t kClosePolicy = 1008;
inline constexpr std::uint16_t kCloseTooBig = 1009;
inline constexpr std::uint16_t kCloseTryLater = 1013;

// Largest payload of a control frame (RFC 6455 5.5), and so the largest frame a client may send: the page sends none
// of its own, the browser only answers pings and closes.
inline constexpr std::size_t kClientFrameMax = 125;

// Longest header of a server frame: 2 bytes and the 64-bit length (a server frame has no mask, RFC 6455 5.1).
inline constexpr std::size_t kHeaderMax = 10;

// One connected client: its socket (-1 = free place), when it last sent a frame (or its handshake), and when it got
// the last ping while silent.
struct Client
{
  int fd = -1;
  std::uint32_t seen_ms = 0;
  std::uint32_t ping_ms = 0;
  bool pinged = false;
};

// The connected clients over the caller's places (`cap` of them, owned by the caller).  One task only.
class ClientTable
{
public:
  ClientTable(Client *slots, std::uint8_t cap);

  // Adds the client of socket `fd` (>= 0) seen at `now_ms`; false when every place is taken, `fd` is negative or it
  // is already in the table (the table is then unchanged).
  bool add(int fd, std::uint32_t now_ms);
  // Removes the client of `fd`; false when it is not in the table.
  bool remove(int fd);
  // The client of `fd`, nullptr when it is not in the table.
  Client *find(int fd);
  // Notes a frame from the client of `fd` at `now_ms` (it is alive, its ping is answered); false when unknown.
  bool seen(int fd, std::uint32_t now_ms);
  // Clients in the table.
  std::uint8_t count() const
  {
    return count_;
  }
  // Places of the table.
  std::uint8_t capacity() const
  {
    return cap_;
  }
  // Place `i` (< capacity()); a free place has fd -1.
  Client &place(std::uint8_t i)
  {
    return slots_[i];
  }

private:
  Client *slots_;
  std::uint8_t cap_;
  std::uint8_t count_ = 0;
};

// Verdict of a handshake.
enum class Handshake : std::uint8_t
{
  Accept,
  Disabled,    // the product switched the push off (run-time switch)
  CrossOrigin, // Origin missing or not the page's own (origin_allowed())
  Full,        // every client place is taken
};

// Verdict of a new client: the switch first, then the origin, then the cap (`clients` already connected of `cap`).
Handshake handshake(bool enabled, bool origin_ok, std::uint8_t clients, std::uint8_t cap);

// Close code the server sends with a refusal; 0 for Accept (no close).
std::uint16_t close_code(Handshake verdict);

// True when a handshake may come from the device's own page: `origin` (the Origin header) is present, not empty and
// equal to "http://<host>" or "https://<host>" with `host` the Host header (case-insensitive), and `fetch_site` (the
// Sec-Fetch-Site header, nullptr when absent) is not "cross-site" or "same-site" (captive::same_origin_request).
// A browser always sends Origin with a WebSocket handshake, so a missing one is refused, unlike a plain request.
bool origin_allowed(const char *origin, const char *host, const char *fetch_site);

// What the server does with a silent client.
enum class Liveness : std::uint8_t
{
  Alive, // nothing
  Ping,  // send a ping (the browser answers with a pong)
  Drop,  // close the client: nothing came for the timeout
};

// Liveness of `c` at `now_ms`: Drop once nothing came for `timeout_ms`; else Ping once nothing came for `ping_every_ms`
// and no ping went out within the last `ping_every_ms`; else Alive.
Liveness liveness(const Client &c, std::uint32_t now_ms, std::uint32_t ping_every_ms, std::uint32_t timeout_ms);

// Notes the ping sent to `c` at `now_ms`.
void note_ping(Client &c, std::uint32_t now_ms);

// True when a push is due: a client is connected, no push is queued, and either a client joined since the last push
// (`joined`, so a new page gets the state at once), no push went out yet (`pushed` false), or `interval_ms` passed
// since the last one at `last_ms`.
bool push_due(std::uint8_t clients, bool queued, bool joined, bool pushed, std::uint32_t now_ms, std::uint32_t last_ms,
              std::uint32_t interval_ms);

// What the server does with a frame from a client.
enum class ClientFrame : std::uint8_t
{
  Ignore, // data, continuation or pong: nothing changes (no state change over the socket)
  Pong,   // a ping: answer it with a pong of the same payload
  Close,  // a close: answer it with a close
  TooBig, // a payload above kClientFrameMax: close the client with kCloseTooBig
};

// The action for a client frame with `opcode` and payload length `len`.
ClientFrame client_frame(std::uint8_t opcode, std::uint64_t len);

// Writes the header of an unmasked final server frame with `opcode` and payload length `len` into `out` (room for
// kHeaderMax bytes); returns its length: 2 up to 125 bytes, 4 up to 65535, 10 above.
std::size_t frame_header(std::uint8_t opcode, std::uint64_t len, std::uint8_t *out);

// True when a WebSocket client cap leaves the plain web sessions room (checked at compile time by the firmware): at
// least one client, and with every client connected at least two other sessions under the client limit
// `http_clients` (so the server's own least-recently-used purge always finds a plain session older than every
// WebSocket session) and at least one under the file transfer window limit `http_clients_tftp` (the LRU choice of a
// new session always finds a plain one).
constexpr bool cap_fits(std::uint8_t cap, std::uint8_t http_clients, std::uint8_t http_clients_tftp)
{
  return cap >= 1 && cap + 2u <= http_clients && cap + 1u <= http_clients_tftp;
}

// Kinds of refused and dropped clients and of failed pushes, each logged once until it is cleared.
enum class Event : std::uint8_t
{
  Disabled,    // refused: the push is switched off
  CrossOrigin, // refused: foreign or missing Origin
  Full,        // refused: every place taken
  TooBig,      // dropped: a client frame above kClientFrameMax
  Stalled,     // dropped: the client took no frame within the send limit
  Dead,        // dropped: nothing from the client for the timeout
  SendFailed,  // dropped: the socket failed
  BuildFailed, // push skipped: the status document could not be built within its size
  Count,
};

// Log-once flags per Event: the first event of a kind is logged, the next ones of that kind are not until the kind
// is cleared (refusals when a client is admitted, drops and the build failure when a push reached every client).
class EventLog
{
public:
  // True when `e` is the first of its kind since start or since its kind was cleared (log it now).
  bool first(Event e);
  // Clears the refusal kinds (Disabled, CrossOrigin, Full): a client was admitted.
  void clear_refusals();
  // Clears the drop kinds and BuildFailed: a push reached every client.
  void clear_drops();

private:
  std::uint16_t logged_ = 0;
};

} // namespace ws_push
