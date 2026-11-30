// Flash write counter table: find-or-add by name, saturating counters, JSON (docs/contract.md section 22).

#include "flash_writes_table.h"

#include <cstring>
#include <limits>

namespace flash_writes_table
{
namespace
{
// Index of the row named `name`, or t.count when there is none.
std::size_t find(const Table &t, const char *name)
{
  for (std::size_t i = 0; i < t.count; ++i)
  {
    if (std::strcmp(t.rows[i].name, name) == 0)
    {
      return i;
    }
  }
  return t.count;
}

// Index of the row for `name`, adding it (or the kOtherName row when the writer rows are used up).
std::size_t find_or_add(Table &t, const char *name)
{
  std::size_t i = find(t, name);
  if (i < t.count)
  {
    return i;
  }
  if (t.count >= kMaxWriters)
  {
    t.full = true;
    i = find(t, kOtherName);
    if (i < t.count)
    {
      return i;
    }
    name = kOtherName;
  }
  t.rows[t.count] = Writer{};
  t.rows[t.count].name = name;
  return t.count++;
}

// a + b, held at the maximum of T.
template <typename T> T add_sat(T a, T b)
{
  return a > std::numeric_limits<T>::max() - b ? std::numeric_limits<T>::max() : static_cast<T>(a + b);
}
} // namespace

// Counts one write; see the header.
std::size_t note(Table &t, const char *name, std::size_t bytes, std::uint32_t now_ms)
{
  const std::size_t i = find_or_add(t, name != nullptr ? name : kOtherName);
  Writer &w = t.rows[i];
  w.ops = add_sat<std::uint32_t>(w.ops, 1);
  w.bytes = add_sat<std::uint64_t>(w.bytes, static_cast<std::uint64_t>(bytes));
  w.last_ms = now_ms;
  return i;
}

// Sum of bytes; see the header.
std::uint64_t total_bytes(const Table &t)
{
  std::uint64_t sum = 0;
  for (std::size_t i = 0; i < t.count; ++i)
  {
    sum = add_sat(sum, t.rows[i].bytes);
  }
  return sum;
}

// Sum of operations; see the header.
std::uint32_t total_ops(const Table &t)
{
  std::uint32_t sum = 0;
  for (std::size_t i = 0; i < t.count; ++i)
  {
    sum = add_sat(sum, t.rows[i].ops);
  }
  return sum;
}

// JSON object; see the header.
void to_json(const Table &t, JsonObject out)
{
  out["total_bytes"] = total_bytes(t);
  out["total_ops"] = total_ops(t);
  JsonArray arr = out["writers"].to<JsonArray>();
  for (std::size_t i = 0; i < t.count; ++i)
  {
    JsonObject o = arr.add<JsonObject>();
    o["name"] = t.rows[i].name;
    o["ops"] = t.rows[i].ops;
    o["bytes"] = t.rows[i].bytes;
    o["last_ms"] = t.rows[i].last_ms;
  }
  out["full"] = t.full;
}

} // namespace flash_writes_table
