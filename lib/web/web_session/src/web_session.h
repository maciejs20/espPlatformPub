#pragma once

// Shared login logic of the device web panel, pure part of lib/web (web-auth.md, esp32-cpp.md): password rule, PBKDF2
// stored form, lockout, per-boot cookie sessions, CSRF, route access and the refusal log throttle. The PBKDF2 and HMAC
// primitives and the random source are injected, so this library links no crypto. Not thread-safe: one owning task
// (httpd). Time is a 64-bit millisecond uptime, so sessions end at restart; RefusalLog takes the 32-bit wrapping
// clock.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace web_session
{

// Rule of web-auth.md.
constexpr size_t kPasswordMinChars = 8;
// Bounds the hash input only; the same bound as the other web services of the product line.
constexpr size_t kPasswordMaxChars = 256;
// esp32-cpp.md: random 16-byte salt, at least 10 000 iterations.
constexpr uint32_t kIterations = 10000;
constexpr size_t kSaltBytes = 16;
constexpr size_t kHashBytes = 32;
// Lockout (op. 2026-11-06, Z-915 decision 1): 5 failed logins lock that source IPv4 for 5 minutes; enough for typing
// mistakes, too slow for guessing, and a fixed window the admin can wait out.
constexpr uint8_t kMaxFailedLogins = 5;
constexpr uint64_t kLockoutMs = 5ull * 60 * 1000;
// Login sources remembered at once (op. 2026-11-06, Z-915 decision 1): a household has a few browsers.  A new source
// takes a free or unlocked slot with fresh counts; a locked slot is never taken over, and when every slot is locked
// the failures of all other sources share one overflow slot, so rotating addresses never escapes the lockout.
constexpr size_t kLockoutSources = 8;
// Lifetimes of web-gui.md, counted within one boot.
constexpr uint64_t kSessionMaxAgeMs = 4ull * 24 * 60 * 60 * 1000;
constexpr uint64_t kSessionIdleMs = 24ull * 60 * 60 * 1000;
// One household: a few browsers; the oldest session makes room.
constexpr size_t kMaxSessions = 8;
constexpr size_t kSessionIdBytes = 16;
constexpr size_t kMacBytes = 32;
// Cookie value: hex of id and mac, with a point between them, and a NUL.
constexpr size_t kCookieBytes = 2 * kSessionIdBytes + 1 + 2 * kMacBytes + 1;
// Session cookie name, the same in every web service of the product line, so one browser login form fits them all.
inline constexpr std::string_view kCookieName = "panelSession";
// Max-Age of the cookie: the absolute session lifetime; the browser keeps it after it is closed.
constexpr uint64_t kCookieMaxAgeS = kSessionMaxAgeMs / 1000;
// Set-Cookie text of the longest token: name, '=', value, the attributes and the digits of Max-Age.
constexpr size_t kSetCookieBytes = kCookieBytes + 64;

// Success messages of the access routes (user texts, Polish), the same texts as the other web services of the line.
inline constexpr const char *kSetupDoneText = "Hasło ustawione. Jesteś zalogowany.";
inline constexpr const char *kLoginDoneText = "Zalogowano.";
inline constexpr const char *kPasswordChangedText = "Hasło zmienione.";
inline constexpr const char *kLoggedOutText = "Wylogowano.";

// Why a password is refused.
enum class PasswordProblem : uint8_t
{
  None,
  TooShort,
  TooLong,
  NoDigit,
  NoSpecial,
};

// The one rule of setup and password change. Length counts UTF-8 characters. Special: printable ASCII that is no letter
// or digit, or a non-ASCII character in the table of punctuation and symbol ranges. Those ranges are a subset of the
// Unicode rule /[^\p{L}\p{N}\s\p{C}]/u used by the line's server services, so whatever passes here also passes there;
// other non-ASCII counts as a letter.
PasswordProblem password_problem(std::string_view password);

// PBKDF2-HMAC-SHA256; true on success.
using Pbkdf2Fn = bool (*)(std::string_view password, const uint8_t *salt, size_t salt_length, uint32_t iterations,
                          uint8_t *out, size_t out_length);
// HMAC-SHA256 into 32 bytes; true on success.
using HmacFn = bool (*)(const uint8_t *key, size_t key_length, const uint8_t *data, size_t length, uint8_t *out);
// Fills bytes with random data.
using RandomFn = void (*)(uint8_t *out, size_t length);

// Stored password; a value with 0 iterations means none is set.
struct StoredHash
{
  uint32_t iterations = 0;
  std::array<uint8_t, kSaltBytes> salt{};
  std::array<uint8_t, kHashBytes> hash{};
};

// Whether a password is set, as far as the store could be read. Unknown fails closed: setup, login and every guarded
// route answer 503 until a later read succeeds, so a flash read error never reopens setup. A product that chose
// UnreadablePolicy::OpensSetup never sees Unknown: an unreadable value counts as None.
enum class PasswordState : uint8_t
{
  None,
  Set,
  Unknown,
};

// Outcome of reading the stored hash: Ok, NotFound (nothing ever stored) or any other error.
enum class StoreRead : uint8_t
{
  Ok,
  NotFound,
  Failed,
};

// What an unreadable stored value (failed read, blob of another size) means: FailClosed = Unknown (503 until a read
// succeeds), OpensSetup = None (setup opens and writes a fresh hash over it; the product's choice, contract §4).
enum class UnreadablePolicy : uint8_t
{
  FailClosed,
  OpensSetup,
};

// The state after a read of `size` bytes into `value`. Only NotFound means no password; a failed read or a blob of
// another size is Unknown under FailClosed and None under OpensSetup. A stored value below the minimum iterations
// counts as none.
PasswordState password_state(StoreRead read, size_t size, const StoredHash &value,
                             UnreadablePolicy policy = UnreadablePolicy::FailClosed);

// Key-value backend of the stored hash: NVS on the device, a fake in the tests (testing.md "Credentials survive a
// restart"). `read` fills `out` and the size it read; `write` stores and commits the whole value.
struct HashBackend
{
  StoreRead (*read)(void *context, StoredHash &out, size_t &size) = nullptr;
  bool (*write)(void *context, const StoredHash &hash) = nullptr;
  void *context = nullptr;
};

// The stored administrator hash over a backend: read until a read succeeds (Unknown until then), the copy in
// RAM changed only after a good write. Under UnreadablePolicy::OpensSetup an unreadable value settles the store at
// None with that one read (no re-read per request) until save() writes over it. One owning task (httpd).
class HashStore
{
public:
  explicit HashStore(HashBackend backend, UnreadablePolicy policy = UnreadablePolicy::FailClosed)
      : backend_(backend), policy_(policy)
  {
  }
  // The state, reading the backend while it is not read yet. `size_read` (may be nullptr) gets the size of a read that
  // left the state Unknown, for the caller's log line.
  PasswordState state(size_t *size_read = nullptr);
  // The stored hash; valid once state() is not Unknown.
  const StoredHash &stored() const { return stored_; }
  // Writes `hash`; false, with nothing changed in RAM, when the backend refused it.
  bool save(const StoredHash &hash);
  // True while the state was settled from an unreadable value (OpensSetup only); save() clears it.
  bool unreadable() const { return unreadable_; }

private:
  HashBackend backend_;
  UnreadablePolicy policy_;
  StoredHash stored_{};
  bool read_ = false;
  bool unreadable_ = false;
};

// Result of the one password check (web-auth.md §Central verification prepares for another backend).
enum class Verify : uint8_t
{
  Ok,
  Wrong,
  Unavailable,
};

// Hashes any password with a new salt, without the password rule (a product migrating a stored older, weaker
// password: updates keep user data); false when the primitive refuses.
bool hash_any(std::string_view password, Pbkdf2Fn pbkdf2, RandomFn random, StoredHash &out);
// Hashes a password with a new salt after the password rule; false when the rule or the primitive refuses.
bool hash_password(std::string_view password, Pbkdf2Fn pbkdf2, RandomFn random, StoredHash &out);
// Checks a password in constant time over the hash. Unavailable when nothing is stored or the primitive fails. A stored
// value below the minimum iterations counts as nothing stored, so no weak or compiled-in value is accepted.
Verify verify_password(std::string_view password, const StoredHash &stored, Pbkdf2Fn pbkdf2);

// Failed login counter per source address (op. 2026-11-06), so one device on the LAN cannot lock the admin out
// of every other one. A new source takes a free slot, else the unlocked slot used longest ago, else it shares the slot
// used longest ago; a reused slot keeps its failures and lockout (else a fresh address would reset them). A peer
// without a known IPv4 (0) is one source of its own.
class LoginGuard
{
public:
  // Key of a peer whose IPv4 is unknown; 255.255.255.255 is never a TCP peer.
  static constexpr uint32_t kUnknownSource = 0xFFFFFFFFu;

  // Whether logins of `source` (IPv4, 0 = unknown) are locked now.
  bool locked(uint32_t source, uint64_t now) const;
  // Whole seconds left of the lockout of `source`, rounded up; 0 when it is not locked (Retry-After of a 429).
  uint32_t locked_for_s(uint32_t source, uint64_t now) const;
  // Notes a failure of `source`; true when this one started its lockout, for the one log line.
  bool failed(uint32_t source, uint64_t now);
  // A good login of `source` frees its slot.
  void succeeded(uint32_t source);

private:
  // One remembered source.
  struct Slot
  {
    uint32_t source = 0; // key; 0 = free
    uint8_t failures = 0;
    uint64_t locked_until = 0;
    uint64_t used = 0; // last failure
  };
  // Table key of `source`.
  static uint32_t key_of(uint32_t source) { return source == 0 ? kUnknownSource : source; }
  // Index of the slot of `key`, or kLockoutSources.
  size_t find(uint32_t key) const;
  // Slot a new source takes at `now` (a free one, else the unlocked one used longest ago), or nullptr when every
  // slot is locked.
  Slot *pick(uint64_t now);
  // The slot counting `key`: its own, else the shared overflow slot.
  const Slot &slot_of(uint32_t key) const;

  std::array<Slot, kLockoutSources> slots_{};
  Slot overflow_{}; // failures of sources without a slot while every slot is locked
};

// Server-side sessions behind signed cookies. The signing key is random per boot.
class Sessions
{
public:
  Sessions(HmacFn hmac, RandomFn random);
  // Creates a session, the oldest giving way when full; writes the cookie value. False if the primitive fails.
  bool create(uint64_t now, char *cookie, size_t capacity);
  // Whether a cookie names a live session; refreshes its idle time.
  bool valid(std::string_view cookie, uint64_t now);
  // Logout: ends the session of a cookie.
  void end(std::string_view cookie);
  // Password change: ends every session.
  void end_all();
  // Live sessions now.
  size_t count(uint64_t now) const;

private:
  struct Entry
  {
    bool used = false;
    std::array<uint8_t, kSessionIdBytes> id{};
    uint64_t created = 0;
    uint64_t last_seen = 0;
  };

  // Entry of a cookie whose signature holds, or nullptr.
  Entry *find(std::string_view cookie);

  HmacFn hmac_;
  RandomFn random_;
  std::array<uint8_t, kMacBytes> key_{};
  std::array<Entry, kMaxSessions> entries_{};
};

// Request headers of the CSRF check; empty means absent. `truncated` is set when any of them was longer than its
// buffer: such a request is refused, never read as one without the header.
struct RequestHeaders
{
  std::string_view requested_with;
  std::string_view origin;
  std::string_view sec_fetch_site;
  std::string_view host;
  bool truncated = false;
};

// CSRF check of every state-changing request: no header cut short, X-Requested-With fetch in any case (web-auth.md
// names the value only; the line's server services compare it the same way), Origin naming this host, Sec-Fetch-Site
// same-origin or none.
bool csrf_ok(const RequestHeaders &headers);
// The session token in a Cookie header: the value of `panelSession` at the start or after "; ", up to the next ';';
// empty when absent.
std::string_view session_token(std::string_view cookie_header);
// Writes the Set-Cookie text of a session: `panelSession=<token>; Path=/; Max-Age=<kCookieMaxAgeS>;
// HttpOnly; SameSite=Strict`; an empty token clears the cookie with Max-Age=0. False when `capacity` is too small.
bool set_cookie_text(std::string_view token, char *out, size_t capacity);
// Access level of a route (web-auth.md).
enum class Access : uint8_t
{
  Public,   // health, assets, /api/auth, always open
  Setup,    // only while no password is set
  OpenRead, // GET pages and APIs
  Everyday, // household operation: no session, CSRF
  Session,  // every other change
};

// Answer of the access decision.
enum class Decision : uint8_t
{
  Allow,
  SetupRequired,  // no password yet: page redirects to setup, API answers 401
  AlreadySet,     // setup asked with a password set: 409
  Forbidden,      // CSRF check failed: 403
  LoginRequired,  // 401
  Unavailable,    // the stored password could not be read: 503
};

// The route access matrix.
Decision decide(Access access, bool state_changing, bool password_set, bool session_valid, bool csrf_passed);
// The same with the store state: Unknown answers Unavailable for every route but Public.
Decision decide(Access access, bool state_changing, PasswordState password, bool session_valid, bool csrf_passed);
// The read gate of the shared diagnostic reads (web::allow_read, platform contract section 4.1): open to viewers once a
// password is set, closed before setup and while the store cannot be read (web-auth: no API but setup before setup).
bool read_allowed(PasswordState password);
// Access level of a request by its uri (query after '?' ignored): Public for every uri outside /api/ (pages, assets,
// /health, /health/*) and for GET /api/auth, Setup for POST /api/setup, OpenRead for every other /api/ uri. The route
// gate of the web server uses it before a handler adds its own stricter level.
Access route_access(std::string_view uri, bool is_get);

// A client refused again and again must not flush the log ring (a measurement on the smallest board: 8 log entries),
// so refusals of one kind are logged together at most once a minute.
constexpr uint32_t kRefusalLogRepeatMs = 60000;

// Log throttle of refused requests: the first refusal after start or after an admitted request is logged at once, the
// next ones are only counted and logged together at most every `repeat_ms`, so a client that keeps being refused
// cannot flush the log ring. One instance per refusal kind; httpd task only (no lock).
class RefusalLog
{
public:
  // A refusal at `now_ms` (wrap-safe): returns how many refusals the log line written now covers (this one and the
  // silent ones before it), 0 when this refusal is only counted.
  uint32_t refused(uint32_t now_ms, uint32_t repeat_ms);
  // An admitted request: the next refusal is logged at once; refusals counted but not yet logged are dropped.
  void admitted();

private:
  bool logged_ = false;
  uint32_t logged_ms_ = 0;
  uint32_t pending_ = 0;
};

} // namespace web_session
