#pragma once

// The fixture's fault notifier (docs/contract.md §31): a two-entry catalogue, the generic MQTT contract and, per env,
// the HTTPS channels on or off, so the two fixture builds compile both paths of src/notify/ (the fixture has no MQTT
// owner task: nothing calls notify::pass()). Product data only; any task.

#include <array>
#include <vector>

#include "notify_api.h"
#include "notify_config.h"
#include "notify_policy.h"

namespace notify
{

// The HTTPS channels szybkisms.pl and Pushover are compiled in exactly when the env puts fixture/https (their data:
// notify/notify_https_product.h) on the include path: fixture-s3-n16r8 does, fixture-s3-n16r8-nohttps does not and
// compiles the notifier without them.
#if __has_include("notify/notify_https_product.h")
inline constexpr bool kHttpsChannels = true;
#else
inline constexpr bool kHttpsChannels = false;
#endif

inline constexpr std::array<CatalogEntry, 2> kFixtureCatalogue = { {
    { "LINK_DOWN", Severity::Critical, "brak połączenia", "fixture", true, true },
    { "DISK_FULL", Severity::Warning, "pełny dysk", "fixture", true, true },
} };
inline constexpr Texts kFixtureTexts = { { "KRYT", "BLAD", "UWAGA" },
                                         " +<k> innych",
                                         " (limit dzienny)",
                                         "NAPRAWIONE",
                                         "Test <Name>: powiadomienia dzialaja, <HH:MM>" };
inline constexpr Config kConfig = { kFixtureCatalogue, kFixtureTexts, 1, true, false, false, 20, "Fixture", "fixture" };
inline constexpr Keys kKeys = { "notifyEnabled",  "notifyPrefix", "notifyName",  "notifyDailyCap",
                                "notifySegments", "notifyLevels", "notifyCodes", "notifyAnswer",
                                "notifyRecipient", "notifyMqttFormat" };
static_assert(keys_valid(kKeys));
inline constexpr Routes kRoutes = { "/api/notify", "/api/notify/catalog", "/api/settings/notify", "/api/notify/test",
                                    "/api/notify/check" };
inline constexpr const char *kSettingsPath = "/data/notify_settings.json";
inline constexpr const char *kStatePath = "/data/notify_state.json";

// The fixture's fault model: no fault. Owner task.
void collect(std::vector<Fault> &faults, bool &settled);
// The fixture's zone rule: UTC. Any task.
const char *zone_rule();
// Whether the wall clock is set (after 2020). Any task.
bool clock_set();

} // namespace notify
