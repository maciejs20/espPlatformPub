// Decisions of the WebSocket status push (ws_push_rules.h): client table, handshake, origin, liveness, push due,
// client frames, frame header and the log-once flags.  Pure logic.

#include "ws_push_rules.h"

#include "captive_host.h"

namespace ws_push
{

namespace
{

// Bit of `e` in EventLog.
constexpr std::uint16_t bit(Event e)
{
  return static_cast<std::uint16_t>(1u << static_cast<unsigned>(e));
}

// The refusal kinds and the kinds a complete push clears.
constexpr std::uint16_t kRefusals = bit(Event::Disabled) | bit(Event::CrossOrigin) | bit(Event::Full);
constexpr std::uint16_t kDrops =
    bit(Event::TooBig) | bit(Event::Stalled) | bit(Event::Dead) | bit(Event::SendFailed) | bit(Event::BuildFailed);
static_assert(static_cast<unsigned>(Event::Count) <= 16, "EventLog keeps one bit per kind in 16 bits");

// FIN bit of the first header byte (RFC 6455 5.2): every server frame is whole.
constexpr std::uint8_t kFin = 0x80;
// Length codes of the second header byte: 16-bit and 64-bit extended length.
constexpr std::uint8_t kLen16 = 126;
constexpr std::uint8_t kLen64 = 127;
// Longest length of the 7-bit and the 16-bit form.
constexpr std::uint64_t kLen7Max = 125;
constexpr std::uint64_t kLen16Max = 0xFFFF;

} // namespace

// The places start free; `slots` holds `cap` entries.
ClientTable::ClientTable(Client *slots, std::uint8_t cap) : slots_(slots), cap_(slots != nullptr ? cap : 0)
{
}

// A free place for a new socket, never a second entry for one.
bool ClientTable::add(int fd, std::uint32_t now_ms)
{
  if (fd < 0 || find(fd) != nullptr)
  {
    return false;
  }
  for (std::uint8_t i = 0; i < cap_; ++i)
  {
    if (slots_[i].fd < 0)
    {
      slots_[i] = Client{fd, now_ms, now_ms, false};
      ++count_;
      return true;
    }
  }
  return false;
}

// The place of `fd` becomes free.
bool ClientTable::remove(int fd)
{
  Client *c = find(fd);
  if (c == nullptr)
  {
    return false;
  }
  *c = Client{};
  --count_;
  return true;
}

// Linear search: a handful of places.
Client *ClientTable::find(int fd)
{
  for (std::uint8_t i = 0; fd >= 0 && i < cap_; ++i)
  {
    if (slots_[i].fd == fd)
    {
      return &slots_[i];
    }
  }
  return nullptr;
}

// Any frame proves the client alive and answers its ping.
bool ClientTable::seen(int fd, std::uint32_t now_ms)
{
  Client *c = find(fd);
  if (c == nullptr)
  {
    return false;
  }
  c->seen_ms = now_ms;
  c->pinged = false;
  return true;
}

// Switch, origin, cap in this order: a switched-off push says so even to a foreign page or a full table.
Handshake handshake(bool enabled, bool origin_ok, std::uint8_t clients, std::uint8_t cap)
{
  if (!enabled)
  {
    return Handshake::Disabled;
  }
  if (!origin_ok)
  {
    return Handshake::CrossOrigin;
  }
  return clients < cap ? Handshake::Accept : Handshake::Full;
}

// One code per refusal (RFC 6455 7.4.1).
std::uint16_t close_code(Handshake verdict)
{
  switch (verdict)
  {
  case Handshake::Disabled:
    return kCloseGoingAway;
  case Handshake::CrossOrigin:
    return kClosePolicy;
  case Handshake::Full:
    return kCloseTryLater;
  case Handshake::Accept:
    break;
  }
  return 0;
}

// Origin required, then the same-origin rule of plain state changes.
bool origin_allowed(const char *origin, const char *host, const char *fetch_site)
{
  return origin != nullptr && origin[0] != '\0' && captive::same_origin_request(origin, host, fetch_site);
}

// The timeout first: a client silent that long is dropped even when a ping is due.
Liveness liveness(const Client &c, std::uint32_t now_ms, std::uint32_t ping_every_ms, std::uint32_t timeout_ms)
{
  const std::uint32_t silent = now_ms - c.seen_ms;
  if (silent >= timeout_ms)
  {
    return Liveness::Drop;
  }
  if (silent >= ping_every_ms && (!c.pinged || now_ms - c.ping_ms >= ping_every_ms))
  {
    return Liveness::Ping;
  }
  return Liveness::Alive;
}

// The next ping waits a full period.
void note_ping(Client &c, std::uint32_t now_ms)
{
  c.ping_ms = now_ms;
  c.pinged = true;
}

// Nothing for nobody, one push at a time.
bool push_due(std::uint8_t clients, bool queued, bool joined, bool pushed, std::uint32_t now_ms, std::uint32_t last_ms,
              std::uint32_t interval_ms)
{
  if (clients == 0 || queued)
  {
    return false;
  }
  return joined || !pushed || now_ms - last_ms >= interval_ms;
}

// The size limit first: a frame above it is never read.
ClientFrame client_frame(std::uint8_t opcode, std::uint64_t len)
{
  if (len > kClientFrameMax)
  {
    return ClientFrame::TooBig;
  }
  switch (opcode)
  {
  case kOpPing:
    return ClientFrame::Pong;
  case kOpClose:
    return ClientFrame::Close;
  default:
    return ClientFrame::Ignore;
  }
}

// RFC 6455 5.2: FIN + opcode, then the length in the shortest form, big-endian, no mask bit.
std::size_t frame_header(std::uint8_t opcode, std::uint64_t len, std::uint8_t *out)
{
  out[0] = static_cast<std::uint8_t>(kFin | (opcode & 0x0F));
  if (len <= kLen7Max)
  {
    out[1] = static_cast<std::uint8_t>(len);
    return 2;
  }
  if (len <= kLen16Max)
  {
    out[1] = kLen16;
    out[2] = static_cast<std::uint8_t>(len >> 8);
    out[3] = static_cast<std::uint8_t>(len);
    return 4;
  }
  out[1] = kLen64;
  for (std::size_t i = 0; i < 8; ++i)
  {
    out[2 + i] = static_cast<std::uint8_t>(len >> (8 * (7 - i)));
  }
  return kHeaderMax;
}

// Set the bit; true when it was clear.
bool EventLog::first(Event e)
{
  const std::uint16_t b = bit(e);
  const bool was_clear = (logged_ & b) == 0;
  logged_ = static_cast<std::uint16_t>(logged_ | b);
  return was_clear;
}

// Admitted client: refusals log again.
void EventLog::clear_refusals()
{
  logged_ = static_cast<std::uint16_t>(logged_ & ~kRefusals);
}

// Complete push: drops and the build failure log again.
void EventLog::clear_drops()
{
  logged_ = static_cast<std::uint16_t>(logged_ & ~kDrops);
}

} // namespace ws_push
