// The one recipient of the fault notifier in its settings JSON (notify_api.h, since 0.47.0): the top-level key, and
// the migration of settings stored before it, when every severity had its own recipient; the MQTT format setting
// (since 0.49.0). Pure: any task.

#include <array>

#include "notify_api.h"

namespace notify
{

namespace
{

// The member of a severity object that held its recipient before 0.47.0.
constexpr const char *kOldRecipientField = "recipient";
// The order the migration takes the old recipients in (docs/contract.md §31).
constexpr std::array<Severity, 3> kMigrationOrder = { Severity::Critical, Severity::Error, Severity::Warning };

} // namespace

// See notify_api.h.
std::string migrated_recipient(JsonObjectConst stored, const Keys &keys)
{
  const JsonObjectConst severities = stored[keys.severities].as<JsonObjectConst>();
  for (const Severity severity : kMigrationOrder)
  {
    const JsonVariantConst value = severities[severity_name(severity)][kOldRecipientField];
    if (!value.is<const char *>())
    {
      continue;
    }
    const std::string id = recipient_form(value.as<const char *>());
    if (!id.empty() && is_recipient(id))
    {
      return id;
    }
  }
  return "";
}

namespace detail
{

// See notify_api.h.
bool recipient_setting(JsonObjectConst raw, const Keys &keys, std::string &out)
{
  const JsonVariantConst value = raw[keys.recipient];
  if (value.isUnbound())
  {
    out = migrated_recipient(raw, keys);
    return true;
  }
  if (!value.is<const char *>())
  {
    return false;
  }
  const std::string id = recipient_form(value.as<const char *>());
  if (!id.empty() && !is_recipient(id))
  {
    return false;
  }
  out = id;
  return true;
}

// See notify_api.h.
void migrate_recipient(JsonObject full, const Keys &keys)
{
  if (full[keys.recipient].isUnbound())
  {
    full[keys.recipient] = migrated_recipient(full, keys);
  }
  JsonObject severities = full[keys.severities].as<JsonObject>();
  for (JsonPair severity : severities)
  {
    if (severity.value().is<JsonObject>())
    {
      severity.value().as<JsonObject>().remove(kOldRecipientField);
    }
  }
}

// See notify_api.h.
const char *contract_name(Contract contract, const ZteFormat &zte)
{
  return contract == Contract::ZteOrder ? zte.name : "generic";
}

// See notify_api.h.
bool contract_of(JsonVariantConst value, Contract fallback, const ZteFormat &zte, Contract &out)
{
  if (value.isUnbound())
  {
    out = fallback;
    return true;
  }
  if (!value.is<const char *>())
  {
    return false;
  }
  const std::string_view text = value.as<const char *>();
  if (text != contract_name(Contract::Generic, zte) && text != zte.name)
  {
    return false;
  }
  out = text == zte.name ? Contract::ZteOrder : Contract::Generic;
  return true;
}

} // namespace detail

} // namespace notify
