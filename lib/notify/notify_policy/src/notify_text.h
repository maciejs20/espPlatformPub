#pragma once

// Text of the fault notifications (sms-alerts.md §Aggregation): UTF-8 folded to printable ASCII so the text stays GSM
// 7-bit, the length counted in GSM septets (the extension characters count twice) against 160 per segment, 153 per
// segment when more than one, and the list cut with the product's "more" text. Every word comes from the product's
// Texts; the library holds no user-language literal. Pure: any task.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "notify_catalog.h"
#include "notify_config.h"

namespace notify
{

// One fault of an alert text.
struct TextItem
{
  std::string hhmm;   // local time it was first seen
  std::string text;   // catalogue text
  std::string source; // source name, "" = none
};

// Folds UTF-8 to printable ASCII: Latin letters lose their marks (canonical decomposition, as a table of the 497 code
// points that do not become `?`), anything else outside ASCII becomes `?`; an invalid UTF-8 byte is one `?`.
std::string fold_text(std::string_view text);
// Length of folded text in GSM 7-bit septets.
std::size_t septets(std::string_view text);
// Septet budget of a message of `segments` segments.
std::size_t budget(int segments);

// Alert text `<Name> <TAG> <n>: <HH:MM> <text> [<source>]; ...` in the given order, the tail that does not fit
// replaced by `texts.more` (its `<k>` = the number left out), `texts.daily_limit` at the end when `cap_marker`;
// folded, within the budget. A recovery message (`recovery`) has `texts.recovery_tag` instead of its severity's tag.
std::string compose_alert(std::string_view name, Severity severity, const std::vector<TextItem> &items, int segments,
                          bool cap_marker, bool recovery, const Texts &texts);
// Test notification text: `texts.test` with `<Name>` and `<HH:MM>` replaced, folded.
std::string compose_test(std::string_view name, std::string_view hhmm, const Texts &texts);

} // namespace notify
