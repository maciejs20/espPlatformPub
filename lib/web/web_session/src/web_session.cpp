// Shared login logic of the device web panel, pure part (web_session.h); not thread-safe, one owning task (httpd).

#include "web_session.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace web_session
{

namespace
{

// Reads one UTF-8 character; advances `position`. Invalid bytes count as one character each.
uint32_t next_code_point(std::string_view text, size_t &position)
{
  const uint8_t lead = static_cast<uint8_t>(text[position++]);
  int extra = 0;
  uint32_t value = lead;
  if ((lead & 0xE0) == 0xC0)
  {
    extra = 1;
    value = lead & 0x1Fu;
  }
  else if ((lead & 0xF0) == 0xE0)
  {
    extra = 2;
    value = lead & 0x0Fu;
  }
  else if ((lead & 0xF8) == 0xF0)
  {
    extra = 3;
    value = lead & 0x07u;
  }
  for (; extra > 0 && position < text.size(); --extra)
  {
    value = (value << 6) | (static_cast<uint8_t>(text[position++]) & 0x3Fu);
  }
  return value;
}

// Non-ASCII ranges that are special under the Unicode rule /[^\p{L}\p{N}\s\p{C}]/u: punctuation, symbols, marks of the
// common blocks, derived from that regular expression and checked against it code point by code point. Anything else
// counts as a letter, so the device can refuse a rare symbol but never accepts what that rule refuses.
struct CodeRange
{
  uint32_t first;
  uint32_t last;
};

constexpr CodeRange kSpecialRanges[] = {
  { 0xA1, 0xA9 },       { 0xAB, 0xAC },       { 0xAE, 0xB1 },       { 0xB4, 0xB4 },       { 0xB6, 0xB8 },
  { 0xBB, 0xBB },       { 0xBF, 0xBF },       { 0xD7, 0xD7 },       { 0xF7, 0xF7 },       { 0x2010, 0x2027 },
  { 0x2030, 0x205E },   { 0x207A, 0x207E },   { 0x208A, 0x208E },   { 0x20A0, 0x20C0 },   { 0x2190, 0x2429 },
  { 0x2440, 0x244A },   { 0x249C, 0x24E9 },   { 0x2500, 0x2775 },   { 0x2794, 0x2B73 },   { 0x2B76, 0x2BFF },
  { 0x1F300, 0x1F6D7 }, { 0x1F900, 0x1FA53 },
};

// Whether a character counts as special under the rule.
bool is_special(uint32_t c)
{
  if (c < 0x80)
  {
    const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    const bool digit = c >= '0' && c <= '9';
    return c > 0x20 && c < 0x7F && !letter && !digit;
  }
  return std::any_of(std::begin(kSpecialRanges), std::end(kSpecialRanges),
                     [c](const CodeRange &range) { return c >= range.first && c <= range.last; });
}

// Same time for any content.
bool equal_bytes(const uint8_t *a, const uint8_t *b, size_t length)
{
  uint8_t difference = 0;
  for (size_t i = 0; i < length; ++i)
  {
    difference = static_cast<uint8_t>(difference | (a[i] ^ b[i]));
  }
  return difference == 0;
}

// Writes bytes as lowercase hex.
void to_hex(const uint8_t *bytes, size_t length, char *out)
{
  constexpr char kDigits[] = "0123456789abcdef";
  for (size_t i = 0; i < length; ++i)
  {
    out[2 * i] = kDigits[bytes[i] >> 4];
    out[2 * i + 1] = kDigits[bytes[i] & 0x0F];
  }
}

// Value of a hex digit, or -1.
int hex_value(char c)
{
  if (c >= '0' && c <= '9')
  {
    return c - '0';
  }
  return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// Reads lowercase hex of an exact length.
bool from_hex(std::string_view text, uint8_t *out, size_t length)
{
  if (text.size() != 2 * length)
  {
    return false;
  }
  for (size_t i = 0; i < length; ++i)
  {
    const int high = hex_value(text[2 * i]);
    const int low = hex_value(text[2 * i + 1]);
    if (high < 0 || low < 0)
    {
      return false;
    }
    out[i] = static_cast<uint8_t>(high << 4 | low);
  }
  return true;
}

// Whether `text` equals the lower-case ASCII `lower` ignoring ASCII case.
bool equal_nocase(std::string_view text, std::string_view lower)
{
  return text.size() == lower.size() &&
         std::equal(text.begin(), text.end(), lower.begin(), [](char a, char b) {
           return (a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a) == b;
         });
}

// The authority part of an origin such as http://host:port.
std::string_view origin_host(std::string_view origin)
{
  const size_t scheme = origin.find("://");
  return scheme == std::string_view::npos ? std::string_view{} : origin.substr(scheme + 3);
}

} // namespace

// Length first, then digit, then special (the order of the line's server services).
PasswordProblem password_problem(std::string_view password)
{
  size_t characters = 0;
  bool digit = false;
  bool special = false;
  for (size_t position = 0; position < password.size();)
  {
    const uint32_t c = next_code_point(password, position);
    ++characters;
    digit = digit || (c >= '0' && c <= '9');
    special = special || is_special(c);
  }
  if (characters < kPasswordMinChars)
  {
    return PasswordProblem::TooShort;
  }
  if (characters > kPasswordMaxChars)
  {
    return PasswordProblem::TooLong;
  }
  if (!digit)
  {
    return PasswordProblem::NoDigit;
  }
  return special ? PasswordProblem::None : PasswordProblem::NoSpecial;
}

// Salt from the random source; `out` changes only on success.
bool hash_any(std::string_view password, Pbkdf2Fn pbkdf2, RandomFn random, StoredHash &out)
{
  StoredHash stored;
  stored.iterations = kIterations;
  random(stored.salt.data(), stored.salt.size());
  if (!pbkdf2(password, stored.salt.data(), stored.salt.size(), stored.iterations, stored.hash.data(),
              stored.hash.size()))
  {
    return false;
  }
  out = stored;
  return true;
}

// The rule first, then the same hashing as hash_any().
bool hash_password(std::string_view password, Pbkdf2Fn pbkdf2, RandomFn random, StoredHash &out)
{
  return password_problem(password) == PasswordProblem::None && hash_any(password, pbkdf2, random, out);
}

// Uses the stored iterations, so a later increase keeps old hashes usable.
Verify verify_password(std::string_view password, const StoredHash &stored, Pbkdf2Fn pbkdf2)
{
  if (stored.iterations < kIterations)
  {
    return Verify::Unavailable;
  }
  if (password.size() > 4 * kPasswordMaxChars)
  {
    return Verify::Wrong;
  }
  std::array<uint8_t, kHashBytes> computed{};
  if (!pbkdf2(password, stored.salt.data(), stored.salt.size(), stored.iterations, computed.data(), computed.size()))
  {
    return Verify::Unavailable;
  }
  return equal_bytes(computed.data(), stored.hash.data(), kHashBytes) ? Verify::Ok : Verify::Wrong;
}

// Index of the slot of `key`, or kLockoutSources.
size_t LoginGuard::find(uint32_t key) const
{
  for (size_t i = 0; i < slots_.size(); ++i)
  {
    if (slots_[i].source == key)
    {
      return i;
    }
  }
  return kLockoutSources;
}

// A free slot, else the unlocked one used longest ago; nullptr when every slot is locked (a locked slot is never
// taken over, or its owner would be freed).
LoginGuard::Slot *LoginGuard::pick(uint64_t now)
{
  Slot *oldest_unlocked = nullptr;
  for (Slot &slot : slots_)
  {
    if (slot.source == 0)
    {
      return &slot;
    }
    if (now >= slot.locked_until && (oldest_unlocked == nullptr || slot.used < oldest_unlocked->used))
    {
      oldest_unlocked = &slot;
    }
  }
  return oldest_unlocked;
}

// The own slot of `key`, else the overflow slot shared by every source without one.
const LoginGuard::Slot &LoginGuard::slot_of(uint32_t key) const
{
  const size_t i = find(key);
  return i < kLockoutSources ? slots_[i] : overflow_;
}

// Locked while the slot counting `source` is inside its lockout.
bool LoginGuard::locked(uint32_t source, uint64_t now) const
{
  return now < slot_of(key_of(source)).locked_until;
}

// Seconds left of the lockout of `source`, rounded up, so a client that waits them is no longer locked; 0 unlocked.
uint32_t LoginGuard::locked_for_s(uint32_t source, uint64_t now) const
{
  const Slot &slot = slot_of(key_of(source));
  if (now >= slot.locked_until)
  {
    return 0;
  }
  return static_cast<uint32_t>((slot.locked_until - now + 999) / 1000);
}

// Counts the failure in the slot of `source` (a newly taken slot starts from zero, the overflow slot when every slot
// is locked); the fifth starts a lockout and clears the count.
bool LoginGuard::failed(uint32_t source, uint64_t now)
{
  const uint32_t key = key_of(source);
  const size_t i = find(key);
  Slot *slot = i < kLockoutSources ? &slots_[i] : pick(now);
  if (slot == nullptr)
  {
    slot = &overflow_;
  }
  else if (i >= kLockoutSources)
  {
    *slot = Slot{};
    slot->source = key;
  }
  slot->used = now;
  if (++slot->failures < kMaxFailedLogins)
  {
    return false;
  }
  slot->failures = 0;
  slot->locked_until = now + kLockoutMs;
  return true;
}

// Frees the slot of `source`.
void LoginGuard::succeeded(uint32_t source)
{
  const size_t i = find(key_of(source));
  if (i < kLockoutSources)
  {
    slots_[i] = Slot{};
  }
}

// The key lives for this boot only.
Sessions::Sessions(HmacFn hmac, RandomFn random) : hmac_(hmac), random_(random)
{
  random_(key_.data(), key_.size());
}

// A dead or the oldest entry gives way.
bool Sessions::create(uint64_t now, char *cookie, size_t capacity)
{
  if (capacity < kCookieBytes)
  {
    return false;
  }
  Entry *slot = &entries_[0];
  for (Entry &entry : entries_)
  {
    if (!entry.used)
    {
      slot = &entry;
      break;
    }
    if (entry.last_seen < slot->last_seen)
    {
      slot = &entry;
    }
  }
  Entry fresh;
  fresh.used = true;
  fresh.created = now;
  fresh.last_seen = now;
  random_(fresh.id.data(), fresh.id.size());
  std::array<uint8_t, kMacBytes> mac{};
  if (!hmac_(key_.data(), key_.size(), fresh.id.data(), fresh.id.size(), mac.data()))
  {
    return false;
  }
  *slot = fresh;
  to_hex(fresh.id.data(), fresh.id.size(), cookie);
  cookie[2 * kSessionIdBytes] = '.';
  to_hex(mac.data(), mac.size(), cookie + 2 * kSessionIdBytes + 1);
  cookie[kCookieBytes - 1] = '\0';
  return true;
}

// Signature first, table second.
Sessions::Entry *Sessions::find(std::string_view cookie)
{
  if (cookie.size() != kCookieBytes - 1 || cookie[2 * kSessionIdBytes] != '.')
  {
    return nullptr;
  }
  std::array<uint8_t, kSessionIdBytes> id{};
  std::array<uint8_t, kMacBytes> mac{};
  std::array<uint8_t, kMacBytes> expected{};
  if (!from_hex(cookie.substr(0, 2 * kSessionIdBytes), id.data(), id.size()) ||
      !from_hex(cookie.substr(2 * kSessionIdBytes + 1), mac.data(), mac.size()) ||
      !hmac_(key_.data(), key_.size(), id.data(), id.size(), expected.data()) ||
      !equal_bytes(mac.data(), expected.data(), kMacBytes))
  {
    return nullptr;
  }
  for (Entry &entry : entries_)
  {
    if (entry.used && entry.id == id)
    {
      return &entry;
    }
  }
  return nullptr;
}

// Expired sessions are removed when met.
bool Sessions::valid(std::string_view cookie, uint64_t now)
{
  Entry *entry = find(cookie);
  if (entry == nullptr)
  {
    return false;
  }
  if (now - entry->created >= kSessionMaxAgeMs || now - entry->last_seen >= kSessionIdleMs)
  {
    entry->used = false;
    return false;
  }
  entry->last_seen = now;
  return true;
}

// Ends one.
void Sessions::end(std::string_view cookie)
{
  Entry *entry = find(cookie);
  if (entry != nullptr)
  {
    entry->used = false;
  }
}

// Ends all.
void Sessions::end_all()
{
  for (Entry &entry : entries_)
  {
    entry.used = false;
  }
}

// Not expired.
size_t Sessions::count(uint64_t now) const
{
  return static_cast<size_t>(std::count_if(entries_.begin(), entries_.end(), [&](const Entry &entry)
                                           {
                                             return entry.used && now - entry.created < kSessionMaxAgeMs &&
                                                    now - entry.last_seen < kSessionIdleMs;
                                           }));
}

// Absent Origin and Sec-Fetch-Site pass; present ones must fit.
bool csrf_ok(const RequestHeaders &headers)
{
  if (headers.truncated || !equal_nocase(headers.requested_with, "fetch"))
  {
    return false;
  }
  if (!headers.origin.empty() && origin_host(headers.origin) != headers.host)
  {
    return false;
  }
  return headers.sec_fetch_site.empty() || headers.sec_fetch_site == "same-origin" || headers.sec_fetch_site == "none";
}

// See web_session.h.
std::string_view session_token(std::string_view cookie_header)
{
  for (size_t start = 0; start < cookie_header.size();)
  {
    while (start < cookie_header.size() && cookie_header[start] == ' ')
    {
      ++start;
    }
    const size_t end = std::min(cookie_header.find(';', start), cookie_header.size());
    const std::string_view pair = cookie_header.substr(start, end - start);
    if (pair.size() > kCookieName.size() && pair.substr(0, kCookieName.size()) == kCookieName &&
        pair[kCookieName.size()] == '=')
    {
      return pair.substr(kCookieName.size() + 1);
    }
    start = end + 1;
  }
  return {};
}

// See web_session.h.
bool set_cookie_text(std::string_view token, char *out, size_t capacity)
{
  const int written = std::snprintf(out, capacity, "%.*s=%.*s; Path=/; Max-Age=%llu; HttpOnly; SameSite=Strict",
                                    static_cast<int>(kCookieName.size()), kCookieName.data(),
                                    static_cast<int>(token.size()), token.data(),
                                    static_cast<unsigned long long>(token.empty() ? 0 : kCookieMaxAgeS));
  return written >= 0 && static_cast<size_t>(written) < capacity;
}

// Order of checks: setup state, CSRF, session.
Decision decide(Access access, bool state_changing, bool password_set, bool session_valid, bool csrf_passed)
{
  if (access == Access::Public && !state_changing)
  {
    return Decision::Allow;
  }
  if (state_changing && !csrf_passed)
  {
    return Decision::Forbidden;
  }
  if (access == Access::Setup)
  {
    return password_set ? Decision::AlreadySet : Decision::Allow;
  }
  if (access == Access::Public)
  {
    return Decision::Allow;
  }
  if (!password_set)
  {
    return Decision::SetupRequired;
  }
  if (access == Access::Session || (access == Access::OpenRead && state_changing))
  {
    return session_valid ? Decision::Allow : Decision::LoginRequired;
  }
  return Decision::Allow;
}

// See web_session.h.
Decision decide(Access access, bool state_changing, PasswordState password, bool session_valid, bool csrf_passed)
{
  if (password == PasswordState::Unknown && access != Access::Public)
  {
    return Decision::Unavailable;
  }
  return decide(access, state_changing, password == PasswordState::Set, session_valid, csrf_passed);
}

// See web_session.h.
bool read_allowed(PasswordState password)
{
  return password == PasswordState::Set;
}

// See web_session.h.
PasswordState password_state(StoreRead read, size_t size, const StoredHash &value, UnreadablePolicy policy)
{
  if (read == StoreRead::NotFound)
  {
    return PasswordState::None;
  }
  if (read != StoreRead::Ok || size != sizeof value)
  {
    return policy == UnreadablePolicy::OpensSetup ? PasswordState::None : PasswordState::Unknown;
  }
  return value.iterations >= kIterations ? PasswordState::Set : PasswordState::None;
}

// See web_session.h.
PasswordState HashStore::state(size_t *size_read)
{
  if (!read_)
  {
    StoredHash value;
    size_t size = sizeof value;
    const StoreRead read = backend_.read(backend_.context, value, size);
    const PasswordState state = password_state(read, size, value);
    if (state == PasswordState::Unknown)
    {
      if (size_read != nullptr)
      {
        *size_read = size;
      }
      if (policy_ == UnreadablePolicy::FailClosed)
      {
        return state;
      }
      unreadable_ = true;
    }
    stored_ = read == StoreRead::Ok && !unreadable_ ? value : StoredHash{};
    read_ = true;
  }
  return stored_.iterations >= kIterations ? PasswordState::Set : PasswordState::None;
}

// See web_session.h.
bool HashStore::save(const StoredHash &hash)
{
  if (!backend_.write(backend_.context, hash))
  {
    return false;
  }
  stored_ = hash;
  read_ = true;
  unreadable_ = false;
  return true;
}

// See web_session.h.
Access route_access(std::string_view uri, bool is_get)
{
  const std::string_view path = uri.substr(0, uri.find('?'));
  constexpr std::string_view kApi = "/api/";
  if (path.substr(0, kApi.size()) != kApi || (is_get && path == "/api/auth"))
  {
    return Access::Public;
  }
  return !is_get && path == "/api/setup" ? Access::Setup : Access::OpenRead;
}

// First refusal at once, later ones together after repeat_ms (unsigned difference: wrap-safe).
uint32_t RefusalLog::refused(uint32_t now_ms, uint32_t repeat_ms)
{
  ++pending_;
  if (logged_ && now_ms - logged_ms_ < repeat_ms)
  {
    return 0;
  }
  const uint32_t n = pending_;
  logged_ = true;
  logged_ms_ = now_ms;
  pending_ = 0;
  return n;
}

// Back to "log the next refusal at once".
void RefusalLog::admitted()
{
  logged_ = false;
  pending_ = 0;
}

} // namespace web_session
