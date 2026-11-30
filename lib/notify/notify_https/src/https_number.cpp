// Number policy of szybkisms.pl (https_number.h).

#include "https_number.h"

#include <algorithm>
#include <array>

#include "notify_settings.h"
#include "text_blank.h"

namespace notify::https
{

namespace
{

// Prefixes of a Polish number before its 9 digits (POLISH_NUMBER of channels.js); none is also accepted.
constexpr std::array<std::string_view, 2> kPrefixes = { "+48", "0048" };
// Digits of a national number.
constexpr std::size_t kNationalDigits = 9;
// National ranges refused (BLOCKED_PREFIXES of channels.js): 70 premium rate, 30 audiotex, 40 televoting, 80
// freephone and shared cost (UKE numbering plan, zteBridge fact F-06).
constexpr std::array<std::string_view, 4> kBlocked = { "70", "30", "40", "80" };
// The country code of the canonical form.
constexpr std::string_view kCountry = "+48";

// The text without JavaScript white space (`\s`) and dashes, as `replace(/[\s-]/g, '')`; an invalid UTF-8 byte stays.
std::string compact(std::string_view text)
{
  std::string out;
  for (std::size_t pos = 0; pos < text.size();)
  {
    const std::size_t start = pos;
    const int32_t c = next_code_point(text, pos);
    if (c != '-' && !core_text::is_js_blank(static_cast<uint32_t>(c)))
    {
      out.append(text.substr(start, pos - start));
    }
  }
  return out;
}

} // namespace

// See https_number.h.
NumberCheck check_number(std::string_view text)
{
  const std::string plain = compact(text);
  std::string_view national = plain;
  for (const std::string_view prefix : kPrefixes)
  {
    if (national.size() == prefix.size() + kNationalDigits && national.starts_with(prefix))
    {
      national.remove_prefix(prefix.size());
      break;
    }
  }
  NumberCheck result;
  if (national.size() != kNationalDigits || !core_text::all_digits(national))
  {
    return result;
  }
  if (std::find(kBlocked.begin(), kBlocked.end(), national.substr(0, 2)) != kBlocked.end())
  {
    result.reason = "premium";
    return result;
  }
  result.allowed = true;
  result.number = std::string(kCountry) + std::string(national);
  return result;
}

} // namespace notify::https
