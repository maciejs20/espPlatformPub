#pragma once

// Number policy of the szybkisms.pl channel, port of checkNumber of the Node channels module, which ports zteBridge
// `src/lib/number-policy.js` (op. 2026-10-25, UKE numbering plan, its fact F-06): only full Polish numbers pass.
// Checked when the setting is saved (https_settings) and again before every request to the gateway
// (https_channels). Checked against the Node vectors by test_notify_https_settings. Pure: any task.

#include <string>
#include <string_view>

namespace notify::https
{

// Result of check_number().
struct NumberCheck
{
  bool allowed = false;
  std::string number;             // canonical `+48` + 9 digits when allowed, else empty
  const char *reason = "format";  // why refused: "format" or "premium" (static text); meaningless when allowed
};

// Checks a number as typed: JavaScript white space and dashes are ignored, then `+48`, `0048` or no prefix and
// exactly 9 ASCII digits; the national ranges 70, 30, 40 and 80 are refused as "premium", every other text as
// "format". Never logs: the number is personal data.
NumberCheck check_number(std::string_view text);

} // namespace notify::https
