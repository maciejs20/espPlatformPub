// Parser of the ESP-IDF power management "Mode stats" and "Lock stats" tables and their "clock" JSON (see pm_stats.h).

#include "pm_stats.h"

#include <cstring>
#include <limits>

namespace pmstats
{

namespace
{

constexpr std::string_view kTableMark = "Mode stats:\n";
constexpr std::string_view kHeaderStart = "Mode";

// Cursor over one line: the helpers advance `pos` and return false on a mismatch.
struct Line
{
  std::string_view s;
  size_t pos = 0;
  bool at_end() const { return pos >= s.size(); }
  char peek() const { return at_end() ? '\0' : s[pos]; }
};

// Skips one or more spaces; false when there is none.
bool spaces(Line &l)
{
  const size_t start = l.pos;
  while (l.peek() == ' ')
  {
    ++l.pos;
  }
  return l.pos > start;
}

// Reads a decimal number into `out`; false without a digit or when it exceeds 64 bits (`overflow` set).
bool number(Line &l, uint64_t &out, bool &overflow)
{
  constexpr uint64_t kMax = std::numeric_limits<uint64_t>::max();
  const size_t start = l.pos;
  out = 0;
  while (l.peek() >= '0' && l.peek() <= '9')
  {
    const uint64_t digit = static_cast<uint64_t>(l.peek() - '0');
    if (out > (kMax - digit) / 10)
    {
      overflow = true;
      return false;
    }
    out = out * 10 + digit;
    ++l.pos;
  }
  return l.pos > start;
}

// Reads the mode name ('A'-'Z' and '_', 1 to kModeNameMax characters) into `m`.
bool mode_name(Line &l, Mode &m)
{
  size_t n = 0;
  while ((l.peek() >= 'A' && l.peek() <= 'Z') || l.peek() == '_')
  {
    if (n == kModeNameMax)
    {
      return false;
    }
    m.name[n++] = l.peek();
    ++l.pos;
  }
  m.name[n] = '\0';
  return n > 0;
}

// Expects character `c` at the cursor after optional spaces (the printf field widths pad "80 M" and "5 %").
bool expect(Line &l, char c)
{
  spaces(l);
  if (l.peek() != c)
  {
    return false;
  }
  ++l.pos;
  return true;
}

// Parses one row into `m` (e.g. "APB_MAX   80 M        98765432    5 %"); Error::Ok, BadRow or Overflow.
Error parse_row(std::string_view text, Mode &m)
{
  Line l{text};
  uint64_t mhz = 0;
  uint64_t percent = 0;
  bool overflow = false;
  const bool ok = mode_name(l, m) && spaces(l) && number(l, mhz, overflow) && mhz <= kMaxMhz && expect(l, 'M') &&
                  spaces(l) && number(l, m.time_us, overflow) && spaces(l) && number(l, percent, overflow) &&
                  expect(l, '%');
  if (overflow)
  {
    return Error::Overflow;
  }
  if (!ok)
  {
    return Error::BadRow;
  }
  spaces(l);
  if (!l.at_end())
  {
    return Error::BadRow;
  }
  m.mhz = static_cast<uint16_t>(mhz);
  return Error::Ok;
}

// Next line of `text` from `pos` (without its '\n'); advances `pos` past it.
std::string_view next_line(std::string_view text, size_t &pos)
{
  const size_t end = text.find('\n', pos);
  const size_t stop = end == std::string_view::npos ? text.size() : end;
  const std::string_view line = text.substr(pos, stop - pos);
  pos = end == std::string_view::npos ? text.size() : end + 1;
  return line;
}

// Rows of the table from `pos` (after the header) into `s` up to an empty line or the end; the first error.
Error parse_rows(std::string_view text, size_t pos, Stats &s)
{
  while (pos < text.size())
  {
    const std::string_view line = next_line(text, pos);
    if (line.empty())
    {
      break;
    }
    if (s.count == kMaxModes)
    {
      return Error::TooMany;
    }
    const Error e = parse_row(line, s.modes[s.count]);
    if (e != Error::Ok)
    {
      return e;
    }
    ++s.count;
  }
  return s.count == 0 ? Error::NoRows : Error::Ok;
}

// Sum of the times into s.total_us and the per-mille share of each row; Overflow or ZeroTime on failure.  The share
// is computed in double: time * 1000 may exceed 64 bits, and a per mille needs only 10 bits of precision.
Error shares(Stats &s)
{
  uint64_t total = 0;
  for (size_t i = 0; i < s.count; ++i)
  {
    if (s.modes[i].time_us > std::numeric_limits<uint64_t>::max() - total)
    {
      return Error::Overflow;
    }
    total += s.modes[i].time_us;
  }
  if (total == 0)
  {
    return Error::ZeroTime;
  }
  s.total_us = total;
  for (size_t i = 0; i < s.count; ++i)
  {
    const double share = static_cast<double>(s.modes[i].time_us) * 1000.0 / static_cast<double>(total);
    s.modes[i].permille = static_cast<uint16_t>(share > 1000.0 ? 1000.0 : share);
  }
  return Error::Ok;
}

} // namespace

// Finds the table, skips its header, parses the rows and computes the shares; the result carries the first error.
Stats parse(std::string_view text)
{
  Stats s;
  const size_t mark = text.find(kTableMark);
  if (mark == std::string_view::npos)
  {
    return s;
  }
  size_t pos = mark + kTableMark.size();
  if (!next_line(text, pos).starts_with(kHeaderStart))
  {
    return s;
  }
  s.error = parse_rows(text, pos, s);
  if (s.error == Error::Ok)
  {
    s.error = shares(s);
  }
  if (!s.valid())
  {
    s.count = 0;
  }
  return s;
}

// English name of the error for the device log.
const char *error_name(Error e)
{
  switch (e)
  {
  case Error::Ok:
    return "ok";
  case Error::NoTable:
    return "no mode table";
  case Error::BadRow:
    return "malformed row";
  case Error::TooMany:
    return "too many rows";
  case Error::NoRows:
    return "no rows";
  case Error::Overflow:
    return "time overflow";
  case Error::ZeroTime:
    return "zero total time";
  }
  return "unknown";
}

// The "clock" object of a valid parse; nothing otherwise.
void fill_json(JsonObject o, const Stats &s)
{
  if (o.isNull() || !s.valid())
  {
    return;
  }
  o["since_ms"] = s.total_us / 1000u;
  JsonArray modes = o["modes"].to<JsonArray>();
  for (size_t i = 0; i < s.count; ++i)
  {
    const Mode &m = s.modes[i];
    JsonObject row = modes.add<JsonObject>();
    row["mode"] = static_cast<const char *>(m.name);
    row["mhz"] = m.mhz;
    row["ms"] = m.time_us / 1000u;
    row["permille"] = m.permille;
  }
}

namespace
{

constexpr std::string_view kLockMark = "Lock stats:\n";
constexpr std::string_view kLockHeaderStart = "Name";
constexpr std::string_view kUptimeMark = "Time since bootup: ";
// Lock types in the order of esp_pm_lock_type_t (s_lock_type_names of esp_pm/pm_locks.c, ESP-IDF v5.5.4).
constexpr std::string_view kLockTypes[] = {"CPU_FREQ_MAX", "APB_FREQ_MAX", "NO_LIGHT_SLEEP"};
// Largest value of the counters, printed with %d from an int.
constexpr uint64_t kIntMax = 2147483647u;

// Copies at most `cap` characters of `src` into `dst` and terminates it.
void copy_text(char *dst, size_t cap, std::string_view src)
{
  const size_t n = src.size() < cap ? src.size() : cap;
  std::memcpy(dst, src.data(), n);
  dst[n] = '\0';
}

// Reads the name field: exactly kLockNameMax characters then one space; trailing padding removed, not empty.
bool lock_name(Line &l, Lock &out)
{
  if (l.s.size() <= kLockNameMax || l.s[kLockNameMax] != ' ')
  {
    return false;
  }
  std::string_view name = l.s.substr(0, kLockNameMax);
  while (!name.empty() && name.back() == ' ')
  {
    name.remove_suffix(1);
  }
  copy_text(out.name, kLockNameMax, name);
  l.pos = kLockNameMax + 1;
  return !name.empty();
}

// Reads the type word ('A'-'Z' and '_') into `out`; BadRow without one, BadType when it is not a known type.
LockError lock_type(Line &l, Lock &out)
{
  const size_t start = l.pos;
  while ((l.peek() >= 'A' && l.peek() <= 'Z') || l.peek() == '_')
  {
    ++l.pos;
  }
  const std::string_view word = l.s.substr(start, l.pos - start);
  if (word.empty())
  {
    return LockError::BadRow;
  }
  for (const std::string_view known : kLockTypes)
  {
    if (word == known)
    {
      copy_text(out.type, kLockTypeMax, word);
      return LockError::Ok;
    }
  }
  return LockError::BadType;
}

// Reads the signed int argument (printed with %d, not reported); false without a digit or out of the int range.
bool lock_arg(Line &l, bool &overflow)
{
  const bool negative = l.peek() == '-';
  if (negative)
  {
    ++l.pos;
  }
  uint64_t arg = 0;
  if (!number(l, arg, overflow))
  {
    return false;
  }
  overflow = overflow || arg > kIntMax + (negative ? 1u : 0u);
  return !overflow;
}

// Reads an int counter (printed with %d) into `out`; false without a digit or above the int range (`overflow`).
bool counter(Line &l, uint32_t &out, bool &overflow)
{
  uint64_t v = 0;
  if (!number(l, v, overflow))
  {
    return false;
  }
  if (v > kIntMax)
  {
    overflow = true;
    return false;
  }
  out = static_cast<uint32_t>(v);
  return true;
}

// Parses the fields after the type: arg, count, times taken, time held, percent and '%'.
bool lock_numbers(Line &l, Lock &out, bool &overflow)
{
  uint64_t percent = 0;
  return spaces(l) && lock_arg(l, overflow) && spaces(l) && counter(l, out.count, overflow) && spaces(l) &&
         counter(l, out.taken, overflow) && spaces(l) && number(l, out.held_us, overflow) && spaces(l) &&
         number(l, percent, overflow) && expect(l, '%');
}

// Parses one row of the lock table into `out` (share from `since_us`, which is not 0).
LockError parse_lock(std::string_view text, uint64_t since_us, Lock &out)
{
  Line l{text};
  out = Lock{};
  if (!lock_name(l, out))
  {
    return LockError::BadRow;
  }
  const LockError type = lock_type(l, out);
  if (type != LockError::Ok)
  {
    return type;
  }
  bool overflow = false;
  const bool ok = lock_numbers(l, out, overflow);
  if (overflow)
  {
    return LockError::Overflow;
  }
  spaces(l);
  if (!ok || !l.at_end())
  {
    return LockError::BadRow;
  }
  const double share = static_cast<double>(out.held_us) * 1000.0 / static_cast<double>(since_us);
  out.permille = static_cast<uint16_t>(share > 1000.0 ? 1000.0 : share);
  return LockError::Ok;
}

// Reads "Time since bootup: <n> us" into `out`; NoUptime when the line is missing or malformed, Overflow above 64
// bits, ZeroTime for 0.
LockError uptime(std::string_view text, uint64_t &out)
{
  const size_t mark = text.find(kUptimeMark);
  if (mark == std::string_view::npos)
  {
    return LockError::NoUptime;
  }
  size_t pos = mark + kUptimeMark.size();
  Line l{next_line(text, pos)};
  bool overflow = false;
  const bool ok = number(l, out, overflow) && spaces(l) && l.s.substr(l.pos) == "us";
  if (overflow)
  {
    return LockError::Overflow;
  }
  if (!ok)
  {
    return LockError::NoUptime;
  }
  return out == 0 ? LockError::ZeroTime : LockError::Ok;
}

// Checks every row from `pos` up to an empty line or the end; sets t.rows and t.count; the first error.
LockError check_rows(std::string_view text, size_t pos, Locks &t)
{
  const size_t start = pos;
  size_t end = pos;
  Lock row;
  while (pos < text.size())
  {
    const std::string_view line = next_line(text, pos);
    if (line.empty())
    {
      break;
    }
    const LockError e = parse_lock(line, t.since_us, row);
    if (e != LockError::Ok)
    {
      return e;
    }
    ++t.count;
    end = pos;
  }
  t.rows = text.substr(start, end - start);
  return LockError::Ok;
}

} // namespace

// Finds the uptime and the table, skips its header and checks every row; the result carries the first error.
Locks find_locks(std::string_view text)
{
  Locks t;
  const size_t mark = text.find(kLockMark);
  if (mark == std::string_view::npos)
  {
    return t;
  }
  size_t pos = mark + kLockMark.size();
  if (!next_line(text, pos).starts_with(kLockHeaderStart))
  {
    return t;
  }
  t.error = uptime(text, t.since_us);
  if (t.error == LockError::Ok)
  {
    t.error = check_rows(text, pos, t);
  }
  if (!t.valid())
  {
    t.rows = {};
    t.count = 0;
  }
  return t;
}

// Parses the row at `pos` of the checked rows; the rows were checked by find_locks, so a row parses.
bool next_lock(const Locks &t, size_t &pos, Lock &out)
{
  if (!t.valid() || pos >= t.rows.size())
  {
    return false;
  }
  return parse_lock(next_line(t.rows, pos), t.since_us, out) == LockError::Ok;
}

// English name of the lock table error for the device log.
const char *lock_error_name(LockError e)
{
  switch (e)
  {
  case LockError::Ok:
    return "ok";
  case LockError::NoTable:
    return "no lock table";
  case LockError::NoUptime:
    return "no time since boot";
  case LockError::BadRow:
    return "malformed lock row";
  case LockError::BadType:
    return "unknown lock type";
  case LockError::Overflow:
    return "lock number overflow";
  case LockError::ZeroTime:
    return "zero time since boot";
  }
  return "unknown";
}

// The "locks" array of a valid table; nothing otherwise.
void fill_locks_json(JsonObject clock, const Locks &t)
{
  if (clock.isNull() || !t.valid())
  {
    return;
  }
  JsonArray locks = clock["locks"].to<JsonArray>();
  size_t pos = 0;
  Lock l;
  while (next_lock(t, pos, l))
  {
    JsonObject row = locks.add<JsonObject>();
    row["name"] = static_cast<const char *>(l.name);
    row["type"] = static_cast<const char *>(l.type);
    row["count"] = l.count;
    row["taken"] = l.taken;
    row["held_ms"] = l.held_us / 1000u;
    row["permille"] = l.permille;
  }
}

} // namespace pmstats
