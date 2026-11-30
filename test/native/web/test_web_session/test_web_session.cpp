// Native tests of lib/web/web_session: password rule boundaries, hash, lockout, sessions, the session cookie and the
// success texts, CSRF, access matrix, route access, refusal log. The primitives are simple fakes: this library decides,
// it does not do crypto. Run: pio test -e native -f native/web/test_web_session

#include <unity.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "web_session.h"

using namespace web_session;

namespace
{
// Peer addresses of the lockout tests (network order does not matter to the guard).
constexpr uint32_t kIpA = 0x0A000001u;
constexpr uint32_t kIpB = 0x0B000001u;
constexpr uint32_t kIpC = 0x0C000001u;

// Fails logins of `source` at `now` until its lockout starts (at most kMaxFailedLogins tries).
void lock_out(LoginGuard &guard, uint32_t source, uint64_t now)
{
  for (int i = 0; i < kMaxFailedLogins && !guard.failed(source, now); ++i)
  {
  }
}


bool s_fail_primitive = false;
uint8_t s_random_byte = 1;

// Deterministic mix of password, salt and iterations.
bool fake_pbkdf2(std::string_view password, const uint8_t *salt, size_t salt_length, uint32_t iterations, uint8_t *out,
                 size_t out_length)
{
  if (s_fail_primitive)
  {
    return false;
  }
  for (size_t i = 0; i < out_length; ++i)
  {
    uint8_t value = static_cast<uint8_t>(i + iterations);
    for (const char c : password)
    {
      value = static_cast<uint8_t>(value * 31 + static_cast<uint8_t>(c));
    }
    out[i] = static_cast<uint8_t>(value ^ salt[i % salt_length]);
  }
  return true;
}

// Deterministic mix of key and data.
bool fake_hmac(const uint8_t *key, size_t key_length, const uint8_t *data, size_t length, uint8_t *out)
{
  if (s_fail_primitive)
  {
    return false;
  }
  for (size_t i = 0; i < kMacBytes; ++i)
  {
    out[i] = static_cast<uint8_t>(key[i % key_length] ^ data[i % length] ^ i);
  }
  return true;
}

// Different bytes each call.
void fake_random(uint8_t *out, size_t length)
{
  for (size_t i = 0; i < length; ++i)
  {
    out[i] = s_random_byte++;
  }
}

// A fake NVS namespace that outlives the store objects: the stored bytes, their size, and failures to inject.
struct FakeBlob
{
  std::vector<uint8_t> bytes;
  bool present = false;
  bool fail_read = false;
  bool fail_write = false;
  int reads = 0;
};

// HashBackend::read over a FakeBlob: NotFound without a value, Failed when asked, else the stored bytes.
StoreRead fake_read(void *context, StoredHash &out, size_t &size)
{
  auto *blob = static_cast<FakeBlob *>(context);
  ++blob->reads;
  if (blob->fail_read)
  {
    return StoreRead::Failed;
  }
  if (!blob->present)
  {
    return StoreRead::NotFound;
  }
  size = blob->bytes.size();
  std::memcpy(&out, blob->bytes.data(), std::min(size, sizeof out));
  return StoreRead::Ok;
}

// HashBackend::write over a FakeBlob; false when asked to fail.
bool fake_write(void *context, const StoredHash &hash)
{
  auto *blob = static_cast<FakeBlob *>(context);
  if (blob->fail_write)
  {
    return false;
  }
  const auto *raw = reinterpret_cast<const uint8_t *>(&hash);
  blob->bytes.assign(raw, raw + sizeof hash);
  blob->present = true;
  return true;
}

// A backend over `blob`.
HashBackend backend_of(FakeBlob &blob)
{
  return HashBackend{ fake_read, fake_write, &blob };
}

} // namespace

// Resets the fakes.
void setUp()
{
  s_fail_primitive = false;
  s_random_byte = 1;
}

// Nothing to remove.
void tearDown()
{
}

// The rule at its boundaries: 7 and 8 characters, without digit, without special, 256 and 257.
void test_password_rule()
{
  TEST_ASSERT_TRUE(password_problem("abcde1!") == PasswordProblem::TooShort);
  TEST_ASSERT_TRUE(password_problem("abcdef1!") == PasswordProblem::None);
  TEST_ASSERT_TRUE(password_problem("abcdefg!") == PasswordProblem::NoDigit);
  TEST_ASSERT_TRUE(password_problem("abcdefg1") == PasswordProblem::NoSpecial);
  TEST_ASSERT_TRUE(password_problem("abcdef 1") == PasswordProblem::NoSpecial);
  TEST_ASSERT_TRUE(password_problem(std::string(254, 'a') + "1!") == PasswordProblem::None);
  TEST_ASSERT_TRUE(password_problem(std::string(255, 'a') + "1!") == PasswordProblem::TooLong);
  TEST_ASSERT_TRUE(password_problem("") == PasswordProblem::TooShort);
}

// UTF-8: characters count, not bytes; non-ASCII letters are no special, symbols are.
void test_password_utf8()
{
  TEST_ASSERT_TRUE(password_problem("ąęćł1!") == PasswordProblem::TooShort);
  TEST_ASSERT_TRUE(password_problem("ąęćłńóś1") == PasswordProblem::NoSpecial);
  TEST_ASSERT_TRUE(password_problem("abcdefg1€") == PasswordProblem::None);
  TEST_ASSERT_TRUE(password_problem("abcdefg1¿") == PasswordProblem::None);
  TEST_ASSERT_TRUE(password_problem("abcdefg1\xF0\x9F\x98\x80") == PasswordProblem::None);
  TEST_ASSERT_TRUE(password_problem("abcdefg1\xE2\x80\xA8") == PasswordProblem::NoSpecial);
}

// Non-ASCII characters judged as the Unicode rule /[^\p{L}\p{N}\s\p{C}]/u does, each with its Unicode class.
void test_password_special_classes()
{
  const auto problem = [](const char *character) { return password_problem(std::string("abcdefg1") + character); };
  for (const char *letter_or_number : { "\xC2\xAA", "\xC2\xBA", "\xC2\xB5", "\xC2\xB2", "\xC2\xB3", "\xC2\xB9",
                                        "\xC2\xBC", "\xC2\xBE", "\xE2\x81\xB0", "\xE2\x85\xA0", "\xE2\x91\xA0",
                                        "\xC5\x82" })
  {
    TEST_ASSERT_TRUE_MESSAGE(problem(letter_or_number) == PasswordProblem::NoSpecial, letter_or_number);
  }
  for (const char *space_or_format : { "\xE2\x80\x80", "\xE2\x80\x8B", "\xE2\x80\xA8", "\xE2\x80\xAF", "\xE2\x81\x9F",
                                       "\xE2\x81\xA0", "\xC2\xA0", "\xC2\xAD", "\xE3\x80\x80", "\xEF\xBB\xBF" })
  {
    TEST_ASSERT_TRUE_MESSAGE(problem(space_or_format) == PasswordProblem::NoSpecial, space_or_format);
  }
  for (const char *symbol : { "\xC2\xA1", "\xC2\xA7", "\xC3\x97", "\xC3\xB7", "\xE2\x82\xAC", "\xE2\x80\x93",
                              "\xE2\x86\x92", "\xF0\x9F\x98\x80" })
  {
    TEST_ASSERT_TRUE_MESSAGE(problem(symbol) == PasswordProblem::None, symbol);
  }
}

// Hash and check: right, wrong, salt differs per password, nothing stored, failing primitive.
void test_hash_and_verify()
{
  StoredHash stored;
  TEST_ASSERT_TRUE(verify_password("abcdef1!", stored, fake_pbkdf2) == Verify::Unavailable);
  TEST_ASSERT_FALSE(hash_password("short", fake_pbkdf2, fake_random, stored));
  TEST_ASSERT_TRUE(hash_password("abcdef1!", fake_pbkdf2, fake_random, stored));
  TEST_ASSERT_EQUAL_UINT32(kIterations, stored.iterations);
  TEST_ASSERT_TRUE(verify_password("abcdef1!", stored, fake_pbkdf2) == Verify::Ok);
  TEST_ASSERT_TRUE(verify_password("abcdef2!", stored, fake_pbkdf2) == Verify::Wrong);
  TEST_ASSERT_TRUE(verify_password(std::string(2000, 'a'), stored, fake_pbkdf2) == Verify::Wrong);
  StoredHash second;
  hash_password("abcdef1!", fake_pbkdf2, fake_random, second);
  TEST_ASSERT_FALSE(stored.salt == second.salt);
  s_fail_primitive = true;
  TEST_ASSERT_TRUE(verify_password("abcdef1!", stored, fake_pbkdf2) == Verify::Unavailable);
  TEST_ASSERT_FALSE(hash_password("abcdef1!", fake_pbkdf2, fake_random, second));
}

// A weak stored value is refused, so a compiled-in hash with few iterations cannot pass.
void test_weak_stored_refused()
{
  StoredHash stored;
  hash_password("abcdef1!", fake_pbkdf2, fake_random, stored);
  stored.iterations = kIterations - 1;
  TEST_ASSERT_TRUE(verify_password("abcdef1!", stored, fake_pbkdf2) == Verify::Unavailable);
}

// Lockout: the 5th failure of one source locks it for 5 minutes; a success clears the count.
void test_lockout()
{
  LoginGuard guard;
  for (int i = 0; i < kMaxFailedLogins - 1; ++i)
  {
    TEST_ASSERT_FALSE(guard.failed(kIpA, 1000));
  }
  guard.succeeded(kIpA);
  for (int i = 0; i < kMaxFailedLogins - 1; ++i)
  {
    TEST_ASSERT_FALSE(guard.failed(kIpA, 1000));
  }
  TEST_ASSERT_FALSE(guard.locked(kIpA, 1000));
  TEST_ASSERT_TRUE(guard.failed(kIpA, 1000));
  TEST_ASSERT_TRUE(guard.locked(kIpA, 1000 + kLockoutMs - 1));
  TEST_ASSERT_FALSE(guard.locked(kIpA, 1000 + kLockoutMs));
}

// Seconds left of a lockout: the full time at its start, rounded up inside the last second, 0 at its end and for an
// unlocked source.
void test_lockout_seconds_left()
{
  LoginGuard guard;
  TEST_ASSERT_EQUAL_UINT32(0, guard.locked_for_s(kIpA, 1000));
  lock_out(guard, kIpA, 1000);
  TEST_ASSERT_EQUAL_UINT32(kLockoutMs / 1000, guard.locked_for_s(kIpA, 1000));
  TEST_ASSERT_EQUAL_UINT32(1, guard.locked_for_s(kIpA, 1000 + kLockoutMs - 1));
  TEST_ASSERT_EQUAL_UINT32(1, guard.locked_for_s(kIpA, 1000 + kLockoutMs - 1000));
  TEST_ASSERT_EQUAL_UINT32(2, guard.locked_for_s(kIpA, 1000 + kLockoutMs - 1001));
  TEST_ASSERT_EQUAL_UINT32(0, guard.locked_for_s(kIpA, 1000 + kLockoutMs));
  TEST_ASSERT_EQUAL_UINT32(0, guard.locked_for_s(kIpB, 1000));
}

// A locked source does not lock another one .
void test_lockout_per_source()
{
  LoginGuard guard;
  lock_out(guard, kIpA, 1000);
  TEST_ASSERT_TRUE(guard.locked(kIpA, 1000));
  TEST_ASSERT_FALSE(guard.locked(kIpB, 1000));
  TEST_ASSERT_FALSE(guard.failed(kIpB, 1000));
}

// An unknown address (0) is one source of its own.
void test_lockout_unknown_source()
{
  LoginGuard guard;
  lock_out(guard, 0, 1000);
  TEST_ASSERT_TRUE(guard.locked(0, 1000));
  TEST_ASSERT_FALSE(guard.locked(kIpA, 1000));
}

// A full table of locked sources: a ninth source fails into the overflow slot, is locked after the same five
// failures, and the first eight stay locked (none is taken over).
void test_lockout_full_table_overflow()
{
  LoginGuard guard;
  for (uint32_t i = 0; i < kLockoutSources; ++i)
  {
    lock_out(guard, kIpA + i, 1000 + i);
  }
  for (int i = 0; i < kMaxFailedLogins - 1; ++i)
  {
    TEST_ASSERT_FALSE(guard.failed(kIpB, 2000));
    TEST_ASSERT_FALSE(guard.locked(kIpB, 2000));
  }
  TEST_ASSERT_TRUE(guard.failed(kIpB, 2000));
  TEST_ASSERT_TRUE(guard.locked(kIpB, 2000));
  TEST_ASSERT_TRUE(guard.locked(kIpC, 2000));
  for (uint32_t i = 0; i < kLockoutSources; ++i)
  {
    TEST_ASSERT_TRUE(guard.locked(kIpA + i, 2000));
  }
}

// The overflow lockout ends after kLockoutMs, like an own slot.
void test_lockout_overflow_expires()
{
  LoginGuard guard;
  for (uint32_t i = 0; i < kLockoutSources; ++i)
  {
    lock_out(guard, kIpA + i, 1000);
  }
  lock_out(guard, kIpB, 2000);
  TEST_ASSERT_TRUE(guard.locked(kIpB, 2000 + kLockoutMs - 1));
  TEST_ASSERT_EQUAL_UINT32(1, guard.locked_for_s(kIpB, 2000 + kLockoutMs - 1));
  TEST_ASSERT_FALSE(guard.locked(kIpB, 2000 + kLockoutMs));
  TEST_ASSERT_EQUAL_UINT32(0, guard.locked_for_s(kIpB, 2000 + kLockoutMs));
}

// A full table with an unlocked slot: the new source takes it and starts from zero failures.
void test_lockout_rekeyed_slot_starts_at_zero()
{
  LoginGuard guard;
  for (uint32_t i = 0; i + 1 < kLockoutSources; ++i)
  {
    lock_out(guard, kIpA + i, 1000 + i);
  }
  const uint32_t last = kIpA + kLockoutSources - 1;
  for (int i = 0; i < kMaxFailedLogins - 1; ++i)
  {
    TEST_ASSERT_FALSE(guard.failed(last, 5000));
  }
  for (int i = 0; i < kMaxFailedLogins - 1; ++i)
  {
    TEST_ASSERT_FALSE(guard.failed(kIpB, 6000));
  }
  TEST_ASSERT_FALSE(guard.locked(kIpB, 6000));
  TEST_ASSERT_TRUE(guard.failed(kIpB, 6000));
  TEST_ASSERT_TRUE(guard.locked(kIpB, 6000));
  TEST_ASSERT_TRUE(guard.locked(kIpA, 6000));
}

// A success frees the slot for a new source.
void test_lockout_success_frees_slot()
{
  LoginGuard guard;
  for (uint32_t i = 0; i < kLockoutSources; ++i)
  {
    TEST_ASSERT_FALSE(guard.failed(kIpA + i, 1000));
  }
  guard.succeeded(kIpA + 3);
  guard.succeeded(kIpC);
  TEST_ASSERT_FALSE(guard.failed(kIpB, 2000));
  lock_out(guard, kIpA, 3000);
  TEST_ASSERT_FALSE(guard.locked(kIpB, 3000));
}

// A session lives until logout; a changed or malformed cookie is refused.
void test_session_cookie()
{
  Sessions sessions(fake_hmac, fake_random);
  char cookie[kCookieBytes];
  TEST_ASSERT_TRUE(sessions.create(0, cookie, sizeof cookie));
  TEST_ASSERT_TRUE(sessions.valid(cookie, 1));
  std::string tampered(cookie);
  tampered[0] = tampered[0] == 'a' ? 'b' : 'a';
  TEST_ASSERT_FALSE(sessions.valid(tampered, 1));
  tampered = cookie;
  tampered.back() = tampered.back() == 'a' ? 'b' : 'a';
  TEST_ASSERT_FALSE(sessions.valid(tampered, 1));
  TEST_ASSERT_FALSE(sessions.valid("", 1));
  TEST_ASSERT_FALSE(sessions.valid(std::string(kCookieBytes - 1, 'a'), 1));
  tampered = cookie;
  tampered[3] = 'G';
  TEST_ASSERT_FALSE(sessions.valid(tampered, 1));
  tampered = cookie;
  tampered.back() = 'G';
  TEST_ASSERT_FALSE(sessions.valid(tampered, 1));
  sessions.end(cookie);
  TEST_ASSERT_FALSE(sessions.valid(cookie, 2));
  sessions.end("nothing");
  char small[4];
  TEST_ASSERT_FALSE(sessions.create(0, small, sizeof small));
}

// Idle and absolute lifetimes at their boundaries; use refreshes idle only.
void test_session_lifetimes()
{
  Sessions sessions(fake_hmac, fake_random);
  char cookie[kCookieBytes];
  sessions.create(0, cookie, sizeof cookie);
  TEST_ASSERT_TRUE(sessions.valid(cookie, kSessionIdleMs - 1));
  TEST_ASSERT_FALSE(sessions.valid(cookie, 2 * kSessionIdleMs - 1));
  sessions.create(0, cookie, sizeof cookie);
  for (uint64_t now = kSessionIdleMs - 1; now < kSessionMaxAgeMs; now += kSessionIdleMs - 1)
  {
    TEST_ASSERT_TRUE(sessions.valid(cookie, now));
  }
  TEST_ASSERT_FALSE(sessions.valid(cookie, kSessionMaxAgeMs));
}

// Password change ends all; a full table drops the oldest; a new boot's key refuses old cookies; failing HMAC refuses.
void test_session_table()
{
  Sessions sessions(fake_hmac, fake_random);
  char first[kCookieBytes];
  sessions.create(0, first, sizeof first);
  char other[kCookieBytes];
  for (size_t i = 1; i < kMaxSessions; ++i)
  {
    sessions.create(i, other, sizeof other);
  }
  TEST_ASSERT_EQUAL_size_t(kMaxSessions, sessions.count(100));
  sessions.create(100, other, sizeof other);
  TEST_ASSERT_FALSE(sessions.valid(first, 101));
  TEST_ASSERT_TRUE(sessions.valid(other, 101));
  Sessions next_boot(fake_hmac, fake_random);
  TEST_ASSERT_FALSE(next_boot.valid(other, 101));
  sessions.end_all();
  TEST_ASSERT_EQUAL_size_t(0, sessions.count(101));
  s_fail_primitive = true;
  TEST_ASSERT_FALSE(sessions.create(0, other, sizeof other));
  TEST_ASSERT_FALSE(sessions.valid(other, 101));
}

// CSRF: the header, Origin, Sec-Fetch-Site.
void test_csrf()
{
  TEST_ASSERT_TRUE(csrf_ok({ "fetch", "", "", "10.0.0.1" }));
  TEST_ASSERT_TRUE(csrf_ok({ "fetch", "http://10.0.0.1", "same-origin", "10.0.0.1" }));
  TEST_ASSERT_TRUE(csrf_ok({ "fetch", "", "none", "10.0.0.1" }));
  TEST_ASSERT_FALSE(csrf_ok({ "", "", "", "10.0.0.1" }));
  TEST_ASSERT_FALSE(csrf_ok({ "XMLHttpRequest", "", "", "10.0.0.1" }));
  TEST_ASSERT_FALSE(csrf_ok({ "fetch", "http://evil", "", "10.0.0.1" }));
  TEST_ASSERT_FALSE(csrf_ok({ "fetch", "garbage", "", "10.0.0.1" }));
  TEST_ASSERT_FALSE(csrf_ok({ "fetch", "", "cross-site", "10.0.0.1" }));
}

// X-Requested-With is compared without case; only the value fetch passes.
void test_csrf_marker_any_case()
{
  for (const char *marker : { "fetch", "Fetch", "FETCH", "fEtCh" })
  {
    TEST_ASSERT_TRUE_MESSAGE(csrf_ok({ marker, "", "", "10.0.0.1" }), marker);
  }
  for (const char *marker : { "fetc", "fetchh", "f etch", "fetch " })
  {
    TEST_ASSERT_FALSE_MESSAGE(csrf_ok({ marker, "", "", "10.0.0.1" }), marker);
  }
  RequestHeaders cut{ "FETCH", "", "", "10.0.0.1" };
  cut.truncated = true;
  TEST_ASSERT_FALSE(csrf_ok(cut));
}

// The token is the value of panelSession alone: at the start or after "; ", never inside another cookie's name.
void test_session_token_from_cookie_header()
{
  TEST_ASSERT_EQUAL_STRING("abc.def", std::string(session_token("panelSession=abc.def")).c_str());
  TEST_ASSERT_EQUAL_STRING("abc.def", std::string(session_token("view=mobile; panelSession=abc.def; x=1")).c_str());
  TEST_ASSERT_EQUAL_STRING("abc", std::string(session_token("a=1;panelSession=abc")).c_str());
  TEST_ASSERT_TRUE(session_token("").empty());
  TEST_ASSERT_TRUE(session_token("view=mobile").empty());
  TEST_ASSERT_TRUE(session_token("panelSession=").empty());
  TEST_ASSERT_TRUE(session_token("xpanelSession=abc").empty());
  TEST_ASSERT_TRUE(session_token("panelSessionX=abc").empty());
  TEST_ASSERT_TRUE(session_token("app_session=abc").empty());
}

// The longest token fits the buffer; a buffer one byte short of the text is refused.
void test_set_cookie_text_capacity()
{
  const std::string token(kCookieBytes - 1, 'a');
  char text[kSetCookieBytes];
  TEST_ASSERT_TRUE(set_cookie_text(token, text, sizeof text));
  const size_t length = std::strlen(text);
  TEST_ASSERT_TRUE(set_cookie_text(token, text, length + 1));
  TEST_ASSERT_FALSE(set_cookie_text(token, text, length));
}

// A header longer than its buffer refuses the request instead of counting as absent.
void test_csrf_truncated_header_refused()
{
  RequestHeaders headers{ "fetch", "", "", "10.0.0.1" };
  TEST_ASSERT_TRUE(csrf_ok(headers));
  headers.truncated = true;
  TEST_ASSERT_FALSE(csrf_ok(headers));
}

// Only a missing hash means no password; a read error or a blob of another size is Unknown.
void test_password_state_from_read()
{
  StoredHash set;
  set.iterations = kIterations;
  StoredHash weak;
  weak.iterations = kIterations - 1;
  TEST_ASSERT_TRUE(password_state(StoreRead::NotFound, 0, set) == PasswordState::None);
  TEST_ASSERT_TRUE(password_state(StoreRead::Ok, sizeof set, set) == PasswordState::Set);
  TEST_ASSERT_TRUE(password_state(StoreRead::Ok, sizeof weak, weak) == PasswordState::None);
  TEST_ASSERT_TRUE(password_state(StoreRead::Failed, sizeof set, set) == PasswordState::Unknown);
  TEST_ASSERT_TRUE(password_state(StoreRead::Ok, sizeof set - 1, set) == PasswordState::Unknown);
}

// Not found allows setup; an unreadable store answers 503 to setup and every guarded route, Public stays open.
void test_unknown_password_unavailable()
{
  TEST_ASSERT_TRUE(decide(Access::Setup, true, PasswordState::None, false, true) == Decision::Allow);
  TEST_ASSERT_TRUE(decide(Access::Setup, true, PasswordState::Set, false, true) == Decision::AlreadySet);
  TEST_ASSERT_TRUE(decide(Access::Session, true, PasswordState::Set, true, true) == Decision::Allow);
  for (const Access access : { Access::Setup, Access::OpenRead, Access::Everyday, Access::Session })
  {
    TEST_ASSERT_TRUE(decide(access, true, PasswordState::Unknown, true, true) == Decision::Unavailable);
    TEST_ASSERT_TRUE(decide(access, false, PasswordState::Unknown, true, true) == Decision::Unavailable);
  }
  TEST_ASSERT_TRUE(decide(Access::Public, false, PasswordState::Unknown, false, false) == Decision::Allow);
}

// GET /health/ready, like /health/live, is Public: open without a password, a session or a CSRF proof.
void test_health_routes_are_open()
{
  for (const bool password_set : { false, true })
  {
    TEST_ASSERT_TRUE(decide(Access::Public, false, password_set, false, false) == Decision::Allow);
  }
}

// The shared reads are closed before setup and while the store is unreadable, open once a password is set.
void test_read_gate()
{
  TEST_ASSERT_FALSE(web_session::read_allowed(web_session::PasswordState::None));
  TEST_ASSERT_FALSE(web_session::read_allowed(web_session::PasswordState::Unknown));
  TEST_ASSERT_TRUE(web_session::read_allowed(web_session::PasswordState::Set));
}

// A set password survives a restart: a fresh store on the same backend reads it and verifies it.
void test_password_survives_restart()
{
  FakeBlob blob;
  StoredHash hash;
  TEST_ASSERT_TRUE(hash_password("abcdef1!", fake_pbkdf2, fake_random, hash));
  {
    HashStore before(backend_of(blob));
    TEST_ASSERT_TRUE(before.state() == PasswordState::None);
    TEST_ASSERT_TRUE(before.save(hash));
    TEST_ASSERT_TRUE(before.state() == PasswordState::Set);
  }
  HashStore after(backend_of(blob));
  TEST_ASSERT_TRUE(after.state() == PasswordState::Set);
  TEST_ASSERT_TRUE(verify_password("abcdef1!", after.stored(), fake_pbkdf2) == Verify::Ok);
  TEST_ASSERT_TRUE(verify_password("abcdef2!", after.stored(), fake_pbkdf2) == Verify::Wrong);
}

// A damaged value (wrong size) or a failed read is Unknown with the size read, and read again until it works.
void test_damaged_store_is_unknown_until_read()
{
  FakeBlob blob;
  blob.present = true;
  blob.bytes.assign(5, 0xAB);
  HashStore store(backend_of(blob));
  size_t size = 0;
  TEST_ASSERT_TRUE(store.state(&size) == PasswordState::Unknown);
  TEST_ASSERT_EQUAL_size_t(5, size);
  blob.fail_read = true;
  TEST_ASSERT_TRUE(store.state() == PasswordState::Unknown);
  blob.fail_read = false;
  blob.present = false;
  TEST_ASSERT_TRUE(store.state() == PasswordState::None);
}

// A write the backend refuses changes nothing: the old password still counts, and a fresh store reads the old one.
void test_failed_write_keeps_the_old_password()
{
  FakeBlob blob;
  StoredHash first;
  StoredHash second;
  TEST_ASSERT_TRUE(hash_password("abcdef1!", fake_pbkdf2, fake_random, first));
  TEST_ASSERT_TRUE(hash_password("ghijkl2@", fake_pbkdf2, fake_random, second));
  HashStore store(backend_of(blob));
  TEST_ASSERT_TRUE(store.save(first));
  blob.fail_write = true;
  TEST_ASSERT_FALSE(store.save(second));
  TEST_ASSERT_TRUE(verify_password("abcdef1!", store.stored(), fake_pbkdf2) == Verify::Ok);
  HashStore fresh(backend_of(blob));
  TEST_ASSERT_TRUE(fresh.state() == PasswordState::Set);
  TEST_ASSERT_TRUE(verify_password("abcdef1!", fresh.stored(), fake_pbkdf2) == Verify::Ok);
}

// Set-Cookie of a login and of a logout, exact text: name, Max-Age of 4 days, HttpOnly, Strict.
void test_set_cookie_text_exact()
{
  char text[kSetCookieBytes];
  TEST_ASSERT_TRUE(set_cookie_text("abc.def", text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("panelSession=abc.def; Path=/; Max-Age=345600; HttpOnly; SameSite=Strict", text);
  TEST_ASSERT_TRUE(set_cookie_text("", text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("panelSession=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict", text);
  TEST_ASSERT_EQUAL_UINT64(345600, kCookieMaxAgeS);
}

// The four success messages, exact text.
void test_success_texts_exact()
{
  TEST_ASSERT_EQUAL_STRING("Hasło ustawione. Jesteś zalogowany.", kSetupDoneText);
  TEST_ASSERT_EQUAL_STRING("Zalogowano.", kLoginDoneText);
  TEST_ASSERT_EQUAL_STRING("Hasło zmienione.", kPasswordChangedText);
  TEST_ASSERT_EQUAL_STRING("Wylogowano.", kLoggedOutText);
}

// hash_any skips the rule: a weak password is hashed and verifiable; hash_password refuses it.
void test_hash_any_weak_password()
{
  StoredHash stored;
  TEST_ASSERT_FALSE(hash_password("weak", fake_pbkdf2, fake_random, stored));
  TEST_ASSERT_EQUAL_UINT32(0, stored.iterations);
  TEST_ASSERT_TRUE(hash_any("weak", fake_pbkdf2, fake_random, stored));
  TEST_ASSERT_EQUAL_UINT32(kIterations, stored.iterations);
  TEST_ASSERT_TRUE(verify_password("weak", stored, fake_pbkdf2) == Verify::Ok);
  TEST_ASSERT_TRUE(verify_password("weak2", stored, fake_pbkdf2) == Verify::Wrong);
  s_fail_primitive = true;
  StoredHash untouched;
  TEST_ASSERT_FALSE(hash_any("weak", fake_pbkdf2, fake_random, untouched));
  TEST_ASSERT_EQUAL_UINT32(0, untouched.iterations);
}

// Lockout constants of op. 2026-11-06 (Z-915 decision 1).
void test_lockout_constants()
{
  TEST_ASSERT_EQUAL_UINT8(5, kMaxFailedLogins);
  TEST_ASSERT_EQUAL_UINT64(300000, kLockoutMs);
  TEST_ASSERT_EQUAL_size_t(8, kLockoutSources);
  TEST_ASSERT_EQUAL_UINT32(60000, kRefusalLogRepeatMs);
}

// A session 1 ms before its idle limit lives, at the limit it is gone; the same for the absolute age.
void test_session_limits_exact()
{
  Sessions sessions(fake_hmac, fake_random);
  char cookie[kCookieBytes];
  sessions.create(0, cookie, sizeof cookie);
  TEST_ASSERT_FALSE(sessions.valid(cookie, kSessionIdleMs));
  sessions.create(0, cookie, sizeof cookie);
  TEST_ASSERT_TRUE(sessions.valid(cookie, kSessionIdleMs - 1));
  TEST_ASSERT_EQUAL_size_t(1, sessions.count(kSessionIdleMs - 1));
  TEST_ASSERT_EQUAL_size_t(0, sessions.count(2 * kSessionIdleMs - 1));
  sessions.create(0, cookie, sizeof cookie);
  for (uint64_t now = kSessionIdleMs - 1; now < kSessionMaxAgeMs - 1; now += kSessionIdleMs - 1)
  {
    sessions.valid(cookie, now);
  }
  TEST_ASSERT_TRUE(sessions.valid(cookie, kSessionMaxAgeMs - 1));
  TEST_ASSERT_FALSE(sessions.valid(cookie, kSessionMaxAgeMs));
}

namespace
{
// One row of the access matrix: inputs and the expected decision.
struct MatrixRow
{
  Access access;
  bool state_changing;
  bool password_set;
  bool session_valid;
  bool csrf_passed;
  Decision expected;
};

// Checks one row, with the row number in the failure message.
void check_row(const MatrixRow &row, int number)
{
  char message[16];
  std::snprintf(message, sizeof message, "row %d", number);
  TEST_ASSERT_TRUE_MESSAGE(decide(row.access, row.state_changing, row.password_set, row.session_valid,
                                  row.csrf_passed) == row.expected,
                           message);
}
} // namespace

// Matrix rows of Public (web-auth.md): reads always open, changes need CSRF only.
void test_access_public_rows()
{
  check_row({ Access::Public, false, false, false, false, Decision::Allow }, 1);
  check_row({ Access::Public, false, true, false, false, Decision::Allow }, 2);
  check_row({ Access::Public, true, true, false, true, Decision::Allow }, 3);
  check_row({ Access::Public, true, true, false, false, Decision::Forbidden }, 4);
  check_row({ Access::Public, true, false, false, true, Decision::Allow }, 5);
}

// Matrix rows of Setup: allowed only before a password, CSRF first.
void test_access_setup_rows()
{
  check_row({ Access::Setup, true, false, false, true, Decision::Allow }, 1);
  check_row({ Access::Setup, true, true, false, true, Decision::AlreadySet }, 2);
  check_row({ Access::Setup, true, false, false, false, Decision::Forbidden }, 3);
}

// Matrix rows of OpenRead: setup first, reads open, a change needs a session.
void test_access_open_read_rows()
{
  check_row({ Access::OpenRead, false, false, false, false, Decision::SetupRequired }, 1);
  check_row({ Access::OpenRead, false, true, false, false, Decision::Allow }, 2);
  check_row({ Access::OpenRead, true, true, false, true, Decision::LoginRequired }, 3);
  check_row({ Access::OpenRead, true, true, true, true, Decision::Allow }, 4);
  check_row({ Access::OpenRead, true, true, true, false, Decision::Forbidden }, 5);
}

// Matrix rows of Everyday: no session, CSRF needed, setup first.
void test_access_everyday_rows()
{
  check_row({ Access::Everyday, true, false, false, true, Decision::SetupRequired }, 1);
  check_row({ Access::Everyday, true, true, false, true, Decision::Allow }, 2);
  check_row({ Access::Everyday, true, true, false, false, Decision::Forbidden }, 3);
  check_row({ Access::Everyday, false, true, false, false, Decision::Allow }, 4);
}

// Matrix rows of Session: CSRF, setup, then the session.
void test_access_session_rows()
{
  check_row({ Access::Session, true, true, false, true, Decision::LoginRequired }, 1);
  check_row({ Access::Session, true, true, true, true, Decision::Allow }, 2);
  check_row({ Access::Session, true, true, true, false, Decision::Forbidden }, 3);
  check_row({ Access::Session, false, true, false, false, Decision::LoginRequired }, 4);
  check_row({ Access::Session, false, true, true, false, Decision::Allow }, 5);
  check_row({ Access::Session, true, false, false, true, Decision::SetupRequired }, 6);
}

// Route access by uri: pages and health public, GET /api/auth public, POST /api/setup Setup, other /api/ OpenRead.
void test_route_access()
{
  TEST_ASSERT_TRUE(route_access("/", true) == Access::Public);
  TEST_ASSERT_TRUE(route_access("/index.html", true) == Access::Public);
  TEST_ASSERT_TRUE(route_access("/health", true) == Access::Public);
  TEST_ASSERT_TRUE(route_access("/health/ready", true) == Access::Public);
  TEST_ASSERT_TRUE(route_access("/api/auth", true) == Access::Public);
  TEST_ASSERT_TRUE(route_access("/api/auth?x=1", true) == Access::Public);
  TEST_ASSERT_TRUE(route_access("/api/auth", false) == Access::OpenRead);
  TEST_ASSERT_TRUE(route_access("/api/setup", false) == Access::Setup);
  TEST_ASSERT_TRUE(route_access("/api/setup", true) == Access::OpenRead);
  TEST_ASSERT_TRUE(route_access("/api/status", true) == Access::OpenRead);
  TEST_ASSERT_TRUE(route_access("/api/config?x=1", false) == Access::OpenRead);
  TEST_ASSERT_TRUE(route_access("/apix", true) == Access::Public);
  TEST_ASSERT_TRUE(route_access("/api", true) == Access::Public);
  TEST_ASSERT_TRUE(route_access("", true) == Access::Public);
}

// The first refusal is logged (1), the next ones within repeat_ms only counted (0); at repeat_ms the line covers every
// refusal since the last line (here 3), and the time counts from that line.
void test_refusal_log_first_then_counted()
{
  RefusalLog log;
  TEST_ASSERT_EQUAL_UINT32(1, log.refused(1000, 60000));
  TEST_ASSERT_EQUAL_UINT32(0, log.refused(2000, 60000));
  TEST_ASSERT_EQUAL_UINT32(0, log.refused(60999, 60000));
  TEST_ASSERT_EQUAL_UINT32(3, log.refused(61000, 60000));
  TEST_ASSERT_EQUAL_UINT32(0, log.refused(120999, 60000));
  TEST_ASSERT_EQUAL_UINT32(2, log.refused(121000, 60000));
}

// An admitted request makes the next refusal log at once and drops the silent count; the elapsed time is wrap-safe
// across the millisecond counter overflow.
void test_refusal_log_admitted_and_wrap()
{
  RefusalLog log;
  TEST_ASSERT_EQUAL_UINT32(1, log.refused(0xFFFFFF00U, 60000));
  TEST_ASSERT_EQUAL_UINT32(0, log.refused(100, 60000));
  log.admitted();
  TEST_ASSERT_EQUAL_UINT32(1, log.refused(200, 60000));
  TEST_ASSERT_EQUAL_UINT32(0, log.refused(300, 60000));
  log.admitted();
  log.admitted();
  TEST_ASSERT_EQUAL_UINT32(1, log.refused(400, 60000));
}

// The setup gate of the route trampoline: an open read (GET /api/status) is SetupRequired before setup, Allow after.
void test_setup_gate_of_open_read()
{
  const Access access = route_access("/api/status", true);
  TEST_ASSERT_TRUE(access == Access::OpenRead);
  TEST_ASSERT_TRUE(decide(access, false, PasswordState::None, false, true) == Decision::SetupRequired);
  TEST_ASSERT_TRUE(decide(access, false, PasswordState::Set, false, true) == Decision::Allow);
  TEST_ASSERT_TRUE(decide(access, false, PasswordState::Unknown, false, true) == Decision::Unavailable);
}

// Sessions end at restart: a cookie of one Sessions instance (key of one boot) is refused by a new instance.
void test_cookie_refused_after_restart()
{
  char cookie[kCookieBytes];
  Sessions before(fake_hmac, fake_random);
  TEST_ASSERT_TRUE(before.create(1000, cookie, sizeof cookie));
  TEST_ASSERT_TRUE(before.valid(cookie, 1001));
  Sessions after(fake_hmac, fake_random);
  TEST_ASSERT_FALSE(after.valid(cookie, 1002));
}

// Backup restore (Z-915 decision 2): the restored hash saved through the store, every session ended; an old cookie is
// refused and the restored password verifies.
void test_restored_hash_ends_sessions()
{
  FakeBlob blob;
  StoredHash first;
  StoredHash restored;
  TEST_ASSERT_TRUE(hash_password("abcdef1!", fake_pbkdf2, fake_random, first));
  TEST_ASSERT_TRUE(hash_any("old-pass", fake_pbkdf2, fake_random, restored));
  HashStore store(backend_of(blob));
  TEST_ASSERT_TRUE(store.save(first));
  Sessions sessions(fake_hmac, fake_random);
  char old_cookie[kCookieBytes];
  TEST_ASSERT_TRUE(sessions.create(10, old_cookie, sizeof old_cookie));
  TEST_ASSERT_TRUE(store.save(restored));
  sessions.end_all();
  char new_cookie[kCookieBytes];
  TEST_ASSERT_TRUE(sessions.create(20, new_cookie, sizeof new_cookie));
  TEST_ASSERT_FALSE(sessions.valid(old_cookie, 21));
  TEST_ASSERT_TRUE(sessions.valid(new_cookie, 21));
  TEST_ASSERT_TRUE(verify_password("old-pass", store.stored(), fake_pbkdf2) == Verify::Ok);
  TEST_ASSERT_TRUE(verify_password("abcdef1!", store.stored(), fake_pbkdf2) == Verify::Wrong);
  HashStore fresh(backend_of(blob));
  TEST_ASSERT_TRUE(fresh.state() == PasswordState::Set);
  TEST_ASSERT_TRUE(verify_password("old-pass", fresh.stored(), fake_pbkdf2) == Verify::Ok);
}

// Under OpensSetup a failed read or a blob of another size is None; NotFound, weak and good values as FailClosed.
void test_password_state_opens_setup()
{
  constexpr UnreadablePolicy kOpens = UnreadablePolicy::OpensSetup;
  StoredHash set;
  set.iterations = kIterations;
  StoredHash weak;
  weak.iterations = kIterations - 1;
  TEST_ASSERT_TRUE(password_state(StoreRead::Failed, sizeof set, set, kOpens) == PasswordState::None);
  TEST_ASSERT_TRUE(password_state(StoreRead::Ok, sizeof set - 1, set, kOpens) == PasswordState::None);
  TEST_ASSERT_TRUE(password_state(StoreRead::Ok, sizeof set + 1, set, kOpens) == PasswordState::None);
  TEST_ASSERT_TRUE(password_state(StoreRead::Ok, sizeof weak, weak, kOpens) == PasswordState::None);
  TEST_ASSERT_TRUE(password_state(StoreRead::NotFound, 0, set, kOpens) == PasswordState::None);
  TEST_ASSERT_TRUE(password_state(StoreRead::Ok, sizeof set, set, kOpens) == PasswordState::Set);
}

// Under OpensSetup a failed read settles the store at None with one read and marks it unreadable.
void test_store_unreadable_opens_setup_once()
{
  FakeBlob blob;
  blob.fail_read = true;
  HashStore store(backend_of(blob), UnreadablePolicy::OpensSetup);
  TEST_ASSERT_FALSE(store.unreadable());
  TEST_ASSERT_TRUE(store.state() == PasswordState::None);
  TEST_ASSERT_TRUE(store.unreadable());
  TEST_ASSERT_EQUAL_INT(1, blob.reads);
  TEST_ASSERT_TRUE(store.state() == PasswordState::None);
  TEST_ASSERT_EQUAL_INT(1, blob.reads);
}

// Setup over an unreadable (wrong size) value writes a fresh hash: Set, no longer unreadable, a fresh store reads it.
void test_store_setup_over_unreadable()
{
  FakeBlob blob;
  blob.present = true;
  blob.bytes.assign(5, 0xAB);
  HashStore store(backend_of(blob), UnreadablePolicy::OpensSetup);
  size_t size = 0;
  TEST_ASSERT_TRUE(store.state(&size) == PasswordState::None);
  TEST_ASSERT_EQUAL_size_t(5, size);
  TEST_ASSERT_TRUE(store.unreadable());
  StoredHash hash;
  TEST_ASSERT_TRUE(hash_password("abcdef1!", fake_pbkdf2, fake_random, hash));
  TEST_ASSERT_TRUE(store.save(hash));
  TEST_ASSERT_TRUE(store.state() == PasswordState::Set);
  TEST_ASSERT_FALSE(store.unreadable());
  HashStore fresh(backend_of(blob), UnreadablePolicy::OpensSetup);
  TEST_ASSERT_TRUE(fresh.state() == PasswordState::Set);
  TEST_ASSERT_FALSE(fresh.unreadable());
  TEST_ASSERT_TRUE(verify_password("abcdef1!", fresh.stored(), fake_pbkdf2) == Verify::Ok);
}

// The None of an unreadable value opens setup and gates the shared reads like no password at all.
void test_decide_after_unreadable()
{
  FakeBlob blob;
  blob.fail_read = true;
  HashStore store(backend_of(blob), UnreadablePolicy::OpensSetup);
  const PasswordState state = store.state();
  TEST_ASSERT_TRUE(decide(Access::Setup, true, state, false, true) == Decision::Allow);
  TEST_ASSERT_TRUE(decide(Access::OpenRead, false, state, false, false) == Decision::SetupRequired);
}

// Runs the requirements of this file.
int main()
{
  UNITY_BEGIN();
  RUN_TEST(test_health_routes_are_open);
  RUN_TEST(test_password_rule);
  RUN_TEST(test_password_utf8);
  RUN_TEST(test_password_special_classes);
  RUN_TEST(test_hash_and_verify);
  RUN_TEST(test_weak_stored_refused);
  RUN_TEST(test_lockout);
  RUN_TEST(test_lockout_seconds_left);
  RUN_TEST(test_lockout_per_source);
  RUN_TEST(test_lockout_unknown_source);
  RUN_TEST(test_lockout_full_table_overflow);
  RUN_TEST(test_lockout_overflow_expires);
  RUN_TEST(test_lockout_rekeyed_slot_starts_at_zero);
  RUN_TEST(test_lockout_success_frees_slot);
  RUN_TEST(test_session_cookie);
  RUN_TEST(test_session_lifetimes);
  RUN_TEST(test_session_table);
  RUN_TEST(test_csrf);
  RUN_TEST(test_csrf_marker_any_case);
  RUN_TEST(test_session_token_from_cookie_header);
  RUN_TEST(test_set_cookie_text_capacity);
  RUN_TEST(test_csrf_truncated_header_refused);
  RUN_TEST(test_password_state_from_read);
  RUN_TEST(test_unknown_password_unavailable);
  RUN_TEST(test_read_gate);
  RUN_TEST(test_password_survives_restart);
  RUN_TEST(test_damaged_store_is_unknown_until_read);
  RUN_TEST(test_failed_write_keeps_the_old_password);
  RUN_TEST(test_set_cookie_text_exact);
  RUN_TEST(test_success_texts_exact);
  RUN_TEST(test_hash_any_weak_password);
  RUN_TEST(test_lockout_constants);
  RUN_TEST(test_session_limits_exact);
  RUN_TEST(test_access_public_rows);
  RUN_TEST(test_access_setup_rows);
  RUN_TEST(test_access_open_read_rows);
  RUN_TEST(test_access_everyday_rows);
  RUN_TEST(test_access_session_rows);
  RUN_TEST(test_route_access);
  RUN_TEST(test_refusal_log_first_then_counted);
  RUN_TEST(test_refusal_log_admitted_and_wrap);
  RUN_TEST(test_setup_gate_of_open_read);
  RUN_TEST(test_cookie_refused_after_restart);
  RUN_TEST(test_restored_hash_ends_sessions);
  RUN_TEST(test_password_state_opens_setup);
  RUN_TEST(test_store_unreadable_opens_setup_once);
  RUN_TEST(test_store_setup_over_unreadable);
  RUN_TEST(test_decide_after_unreadable);
  return UNITY_END();
}
