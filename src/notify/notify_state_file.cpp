// State file of the fault notifier (notify_internal.h): counters, last message per fault, the waiting queue, the log
// and the path state in the product's kStatePath, so a restart neither repeats a message already sent nor loses a
// waiting one (sms-alerts.md §Policy). Written through a temp file and a rename; a damaged file (or one the service
// refuses) is kept as .bad and the service starts empty; an unread one starts empty and refuses saves until restart.
// Owner task only.

#if __has_include("notify/notify_product.h")

#include "core/log.h"
#include "core/psram.h"
#include "notify/notify_internal.h"

namespace notify::internal
{

namespace
{

constexpr const char *kTag = "notify";

FileState s_state = FileState::Unread; // owner task only
bool s_save_failed = false;            // one error line per failure streak
bool s_refused_logged = false;         // the refusal after Unread is logged once

} // namespace

// See notify_internal.h.
void load_state(ProductService &service)
{
  recover(kStatePath);
  JsonDocument doc(psram::json());
  s_state = read_file(kStatePath, doc);
  if (s_state == FileState::Loaded && !service.load(doc.as<JsonVariantConst>()))
  {
    s_state = FileState::Damaged;
  }
  if (s_state == FileState::Unread)
  {
    LOGE(kTag, "%s not read, starting empty; saves refused until the next start", kStatePath);
  }
  else if (s_state == FileState::Damaged)
  {
    keep_bad(kStatePath);
  }
}

// See notify_internal.h.
bool save_state(const ProductService &service)
{
  if (!save_allowed(s_state))
  {
    if (!s_refused_logged)
    {
      LOGW(kTag, "%s not stored: it was not read at the start", kStatePath);
      s_refused_logged = true;
    }
    return false;
  }
  JsonDocument doc(psram::json());
  service.save(doc.to<JsonObject>());
  const bool stored = write_file(kStatePath, doc, "notify_state");
  if (!stored && !s_save_failed)
  {
    LOGE(kTag, "%s not stored, retried at the next change", kStatePath);
  }
  s_save_failed = !stored;
  return stored;
}

} // namespace notify::internal

#endif
