// Settings values of the fault notifier (notify_settings.h).

#include "notify_settings.h"

#include "text_blank.h"
#include "utf8.h"

namespace notify
{

namespace
{

constexpr int kMinutesPerDay = 1440;
constexpr int32_t kKelvinSign = 0x212a;
constexpr int32_t kEnDash = 0x2013;
constexpr uint32_t kMinuteS = 60;
constexpr uint32_t kHourS = 3600;

// Reads two ASCII digits at `pos`; false when they are not there.
bool two_digits(std::string_view text, std::size_t &pos, int &out)
{
  if (pos + 2 > text.size() || text[pos] < '0' || text[pos] > '9' || text[pos + 1] < '0' || text[pos + 1] > '9')
  {
    return false;
  }
  out = (text[pos] - '0') * 10 + (text[pos + 1] - '0');
  pos += 2;
  return true;
}

// Reads `HH:MM` at `pos` into hours and minutes.
bool clock_at(std::string_view text, std::size_t &pos, int &hours, int &minutes)
{
  if (!two_digits(text, pos, hours) || pos >= text.size() || text[pos] != ':')
  {
    return false;
  }
  ++pos;
  return two_digits(text, pos, minutes);
}

// Skips JavaScript `\s*` at `pos`.
void skip_spaces(std::string_view text, std::size_t &pos)
{
  while (pos < text.size())
  {
    std::size_t next = pos;
    if (!core_text::is_js_blank(static_cast<uint32_t>(next_code_point(text, next))))
    {
      return;
    }
    pos = next;
  }
}

// Minutes of the day of HH:MM (24:00 only as an end), or -1.
int day_minutes(int hours, int minutes, bool end)
{
  const int value = hours * 60 + minutes;
  if (minutes > 59)
  {
    return -1;
  }
  return value < kMinutesPerDay || (end && value == kMinutesPerDay) ? value : -1;
}

// Settings of one severity with a single window.
SeveritySettings one_window(uint16_t start, uint16_t end, uint32_t gather_s, uint32_t repeat_s, uint16_t cap)
{
  SeveritySettings settings;
  settings.windows[0] = { start, end };
  settings.window_count = 1;
  settings.gather_s = gather_s;
  settings.repeat_s = repeat_s;
  settings.daily_cap = cap;
  return settings;
}

} // namespace

// See notify_settings.h.
Settings defaults(const Config &config)
{
  Settings settings;
  settings.name = config.default_name;
  settings.prefix = config.default_prefix;
  settings.contract = default_contract(config);
  settings.severities[rank(Severity::Critical)] = one_window(0, kMinutesPerDay, kMinuteS, 2 * kHourS, 10);
  settings.severities[rank(Severity::Error)] = one_window(7 * 60, 22 * 60, 5 * kMinuteS, 8 * kHourS, 5);
  settings.severities[rank(Severity::Warning)] = one_window(8 * 60, 20 * 60, 15 * kMinuteS, 0, 3);
  return settings;
}

// See notify_settings.h.
std::string window_text(const Window &window)
{
  const auto two = [](unsigned value) {
    return std::string{ static_cast<char>('0' + value / 10 % 10), static_cast<char>('0' + value % 10) };
  };
  return two(window.start / 60u) + ":" + two(window.start % 60u) + "-" + two(window.end / 60u) + ":" +
         two(window.end % 60u);
}

// See notify_settings.h.
bool parse_window(std::string_view text, Window &out)
{
  const std::string_view trimmed = core_text::trim_js_view(text);
  std::size_t pos = 0;
  int h1 = 0;
  int m1 = 0;
  int h2 = 0;
  int m2 = 0;
  if (!clock_at(trimmed, pos, h1, m1))
  {
    return false;
  }
  skip_spaces(trimmed, pos);
  if (pos >= trimmed.size())
  {
    return false;
  }
  const int32_t dash = next_code_point(trimmed, pos);
  if (dash != '-' && dash != kEnDash)
  {
    return false;
  }
  skip_spaces(trimmed, pos);
  if (!clock_at(trimmed, pos, h2, m2) || pos != trimmed.size())
  {
    return false;
  }
  const int start = day_minutes(h1, m1, false);
  const int end = day_minutes(h2, m2, true);
  if (start < 0 || end < 0 || start == end)
  {
    return false;
  }
  out = { static_cast<uint16_t>(start), static_cast<uint16_t>(end) };
  return true;
}

// See notify_settings.h.
bool is_recipient(std::string_view text)
{
  if (text.empty() || text.size() > kRecipientMax)
  {
    return false;
  }
  for (const char c : text)
  {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
    {
      return false;
    }
  }
  return true;
}

// See notify_settings.h.
std::string recipient_form(std::string_view text)
{
  const std::string_view trimmed = core_text::trim_js_view(text);
  std::string out;
  for (std::size_t pos = 0; pos < trimmed.size();)
  {
    const std::size_t start = pos;
    const int32_t c = next_code_point(trimmed, pos);
    if (c >= 'A' && c <= 'Z')
    {
      out += static_cast<char>(c - 'A' + 'a');
    }
    else if (c == kKelvinSign)
    {
      out += 'k';
    }
    else
    {
      out.append(trimmed.substr(start, pos - start));
    }
  }
  return out;
}

// See notify_settings.h.
int32_t next_code_point(std::string_view text, std::size_t &pos)
{
  std::uint32_t code_point = 0;
  if (core_text::utf8_next(text, pos, code_point))
  {
    return static_cast<int32_t>(code_point);
  }
  ++pos;
  return -1;
}

} // namespace notify
