// startupPortal discovery over mDNS: the query bytes and the answer check (see portal_mdns.h).  Every read of the
// message is bounds-checked; names are compared label by label in place, never copied.

#include "portal_mdns.h"

#include <cstdio>
#include <cstring>

namespace portal_reg
{

namespace
{

// DNS message layout (RFC 1035 section 4.1).
constexpr size_t kHeaderBytes = 12;
constexpr size_t kQuestionTail = 4;   // type + class after a question name
constexpr size_t kRecordFixed = 10;   // type + class + TTL + data length after a record name
constexpr size_t kSrvFixed = 6;       // priority + weight + port before the SRV target (RFC 2782)
constexpr size_t kARecordBytes = 4;   // IPv4 address
constexpr uint8_t kResponseFlag = 0x80; // QR bit in the first flags byte
constexpr uint16_t kTypeA = 1;
constexpr uint16_t kTypePtr = 12;
constexpr uint16_t kTypeSrv = 33;
constexpr uint16_t kClassIn = 1;
// The top class bit is the mDNS cache-flush / unicast-response bit (RFC 6762 sections 5.4 and 10.2), not the class.
constexpr uint16_t kClassMask = 0x7fff;
// Name limits (RFC 1035 section 2.3.4) and the compression pointer tag (section 4.1.4).
constexpr uint8_t kLabelMax = 63;
constexpr size_t kNameMax = 255;
constexpr uint8_t kPointerTag = 0xc0;
// Compression pointers followed in one name; more means a loop (a valid name of 255 bytes needs far fewer).
constexpr uint8_t kMaxJumps = 16;
// Labels of kMdnsService ("_startup-portal", "_tcp", "local").
constexpr size_t kServiceLabels = 3;

// Big-endian 16-bit value at `p`.
uint16_t be16(const uint8_t *p)
{
  return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

// Walks one encoded name label by label, following compression pointers.
struct Cursor
{
  const uint8_t *msg;
  size_t len;
  size_t pos;
  size_t end = 0;      // position after the name where it starts (valid once the walk reached the end)
  size_t total = 0;    // name length so far, with a length byte per label
  uint8_t jumps = 0;
  bool bad = false;
};

// Follows the compression pointer at c.pos; false (bad) for a truncated pointer or too many jumps.
bool follow_pointer(Cursor &c)
{
  if (c.pos + 1 >= c.len || ++c.jumps > kMaxJumps)
  {
    c.bad = true;
    return false;
  }
  if (c.end == 0)
  {
    c.end = c.pos + 2;
  }
  c.pos = (static_cast<size_t>(c.msg[c.pos] & ~kPointerTag) << 8) | c.msg[c.pos + 1];
  return true;
}

// Moves to the next label of the name: returns its length and its first byte in `at`, 0 at the end of the name, -1
// (c.bad set) for a malformed name.
int next_label(Cursor &c, size_t &at)
{
  for (;;)
  {
    if (c.bad || c.pos >= c.len)
    {
      c.bad = true;
      return -1;
    }
    const uint8_t b = c.msg[c.pos];
    if ((b & kPointerTag) == kPointerTag)
    {
      if (!follow_pointer(c))
      {
        return -1;
      }
      continue;
    }
    if (b == 0)
    {
      c.end = c.end == 0 ? c.pos + 1 : c.end;
      return 0;
    }
    c.total += 1U + b;
    if (b > kLabelMax || c.pos + 1 + b > c.len || c.total > kNameMax)
    {
      c.bad = true;
      return -1;
    }
    at = c.pos + 1;
    c.pos += 1U + b;
    return b;
  }
}

// Number of labels of the name at `pos`, and the position after it in place in `end`; -1 for a malformed name.
int count_labels(const uint8_t *msg, size_t len, size_t pos, size_t &end)
{
  Cursor c{msg, len, pos};
  int n = 0;
  size_t at = 0;
  for (int l = next_label(c, at); l != 0; l = next_label(c, at))
  {
    if (l < 0)
    {
      return -1;
    }
    ++n;
  }
  end = c.end;
  return n;
}

// Lower-case ASCII.
char lower(char ch)
{
  return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
}

// True when `n` bytes at `a` equal `n` bytes at `b`, ignoring ASCII case (DNS names, RFC 4343).
bool same_text(const char *a, const char *b, size_t n)
{
  for (size_t i = 0; i < n; ++i)
  {
    if (lower(a[i]) != lower(b[i]))
    {
      return false;
    }
  }
  return true;
}

// True when the name at `pos` is "<one or more labels>._startup-portal._tcp.local" (kMdnsService), ignoring case.
bool is_service_instance(const uint8_t *msg, size_t len, size_t pos)
{
  size_t end = 0;
  const int n = count_labels(msg, len, pos, end);
  if (n <= static_cast<int>(kServiceLabels))
  {
    return false;
  }
  Cursor c{msg, len, pos};
  size_t at = 0;
  for (int i = 0; i < n - static_cast<int>(kServiceLabels); ++i)
  {
    next_label(c, at);
  }
  const char *text = kMdnsService;
  for (int l = next_label(c, at); l > 0; l = next_label(c, at))
  {
    const char *dot = std::strchr(text, '.');
    const size_t tl = dot != nullptr ? static_cast<size_t>(dot - text) : std::strlen(text);
    if (static_cast<size_t>(l) != tl || !same_text(reinterpret_cast<const char *>(msg + at), text, tl))
    {
      return false;
    }
    text += dot != nullptr ? tl + 1 : tl;
  }
  return !c.bad && *text == '\0';
}

// True when the names at `a` and `b` are equal, ignoring case.
bool same_name(const uint8_t *msg, size_t len, size_t a, size_t b)
{
  Cursor ca{msg, len, a};
  Cursor cb{msg, len, b};
  size_t at_a = 0;
  size_t at_b = 0;
  for (;;)
  {
    const int la = next_label(ca, at_a);
    const int lb = next_label(cb, at_b);
    if (la < 0 || la != lb)
    {
      return false;
    }
    if (la == 0)
    {
      return true;
    }
    if (!same_text(reinterpret_cast<const char *>(msg + at_a), reinterpret_cast<const char *>(msg + at_b),
                   static_cast<size_t>(la)))
    {
      return false;
    }
  }
}

// One resource record: owner name position, type, class without the mDNS bit, data position and length.
struct Record
{
  size_t name = 0;
  uint16_t type = 0;
  uint16_t cls = 0;
  size_t data = 0;
  uint16_t data_len = 0;
};

// Reads the record at `pos` into `r` and the position after it into `next`; false when it is malformed or runs past
// the message.
bool read_record(const uint8_t *msg, size_t len, size_t pos, Record &r, size_t &next)
{
  size_t end = 0;
  if (count_labels(msg, len, pos, end) < 0 || end + kRecordFixed > len)
  {
    return false;
  }
  r.name = pos;
  r.type = be16(msg + end);
  r.cls = static_cast<uint16_t>(be16(msg + end + 2) & kClassMask);
  r.data_len = be16(msg + end + 8);
  r.data = end + kRecordFixed;
  next = r.data + r.data_len;
  return next <= len;
}

// Skips `count` questions from `pos`; the position after them in `pos`.  False for a malformed one.
bool skip_questions(const uint8_t *msg, size_t len, uint16_t count, size_t &pos)
{
  for (uint16_t i = 0; i < count; ++i)
  {
    size_t end = 0;
    if (count_labels(msg, len, pos, end) < 0 || end + kQuestionTail > len)
    {
      return false;
    }
    pos = end + kQuestionTail;
  }
  return true;
}

// True when all `count` records from `pos` are well formed.
bool records_valid(const uint8_t *msg, size_t len, size_t pos, size_t count)
{
  Record r;
  for (size_t i = 0; i < count; ++i)
  {
    if (!read_record(msg, len, pos, r, pos))
    {
      return false;
    }
  }
  return true;
}

// The first SRV record (class IN) of a portal instance among `count` valid records from `pos`: its port and the
// position of its target name.  False when there is none or its data is too short or its target malformed.
bool find_srv(const uint8_t *msg, size_t len, size_t pos, size_t count, uint16_t &port, size_t &target)
{
  Record r;
  for (size_t i = 0; i < count; ++i)
  {
    read_record(msg, len, pos, r, pos);
    if (r.type != kTypeSrv || r.cls != kClassIn || !is_service_instance(msg, len, r.name))
    {
      continue;
    }
    size_t end = 0;
    if (r.data_len <= kSrvFixed || count_labels(msg, len, r.data + kSrvFixed, end) < 0 ||
        end > r.data + r.data_len)
    {
      return false;
    }
    port = be16(msg + r.data + 4);
    target = r.data + kSrvFixed;
    return true;
  }
  return false;
}

// The address of the first A record (class IN, 4 bytes) owned by the name at `target` among `count` valid records
// from `pos`; false when there is none.
bool find_a(const uint8_t *msg, size_t len, size_t pos, size_t count, size_t target, uint32_t &ip)
{
  Record r;
  for (size_t i = 0; i < count; ++i)
  {
    read_record(msg, len, pos, r, pos);
    if (r.type == kTypeA && r.cls == kClassIn && r.data_len == kARecordBytes && same_name(msg, len, r.name, target))
    {
      const uint8_t *p = msg + r.data;
      ip = (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
      return true;
    }
  }
  return false;
}

} // namespace

// Header (id 0, flags 0, one question), the service name as labels, type PTR, class IN.
size_t build_mdns_query(uint8_t *buf, size_t len)
{
  if (buf == nullptr || len < kMdnsQueryBytes)
  {
    return 0;
  }
  std::memset(buf, 0, kHeaderBytes);
  buf[5] = 1;
  size_t pos = kHeaderBytes;
  const char *text = kMdnsService;
  while (*text != '\0')
  {
    const char *dot = std::strchr(text, '.');
    const size_t n = dot != nullptr ? static_cast<size_t>(dot - text) : std::strlen(text);
    buf[pos++] = static_cast<uint8_t>(n);
    std::memcpy(buf + pos, text, n);
    pos += n;
    text += dot != nullptr ? n + 1 : n;
  }
  buf[pos++] = 0;
  buf[pos++] = 0;
  buf[pos++] = kTypePtr;
  buf[pos++] = 0;
  buf[pos++] = kClassIn;
  return pos;
}

// RFC 1918 only: private_ipv4() without loopback.
bool mdns_address_valid(uint32_t ip)
{
  return private_ipv4(ip) && (ip >> 24) != 127;
}

// Header, questions, every record checked, then the SRV record of the portal and the A record of its target.
bool parse_mdns_answer(const uint8_t *msg, size_t len, uint32_t source_ip, RegistryUrl &out)
{
  if (msg == nullptr || len < kHeaderBytes || (msg[2] & kResponseFlag) == 0)
  {
    return false;
  }
  const size_t records = static_cast<size_t>(be16(msg + 6)) + be16(msg + 8) + be16(msg + 10);
  size_t pos = kHeaderBytes;
  if (!skip_questions(msg, len, be16(msg + 4), pos) || !records_valid(msg, len, pos, records))
  {
    return false;
  }
  uint16_t port = 0;
  size_t target = 0;
  if (!find_srv(msg, len, pos, records, port, target) || port == 0)
  {
    return false;
  }
  uint32_t ip = source_ip;
  find_a(msg, len, pos, records, target, ip);
  if (!mdns_address_valid(ip))
  {
    return false;
  }
  std::snprintf(out.host, sizeof out.host, "%u.%u.%u.%u", static_cast<unsigned>(ip >> 24),
                static_cast<unsigned>((ip >> 16) & 0xffu), static_cast<unsigned>((ip >> 8) & 0xffu),
                static_cast<unsigned>(ip & 0xffu));
  out.port = port;
  return true;
}

} // namespace portal_reg
