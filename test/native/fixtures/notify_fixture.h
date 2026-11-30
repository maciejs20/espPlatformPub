#pragma once

// Fixture of the notifier policy tests (lib/notify/notify_policy): two product configurations, a fake clock and
// helpers. Config A = 1 window, recovery on, recipient required, budget hidden, the pl-PL texts; Config B = 4 windows,
// recovery off, recipient optional, budget visible. Used by test/native/notify/*.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "notify_policy.h"
#include "notify_text.h"

namespace fixture
{

using namespace notify;

// Catalogue of the tests (texts with Polish letters to exercise folding).
inline constexpr std::array<CatalogEntry, 7> kCatalogue = { {
    { "LINK_DOWN", Severity::Critical, "brak połączenia", "controller", true, true },
    { "MODULE_LOST", Severity::Error, "moduł niedostępny", "module", true, true },
    { "SENSOR_SLOW", Severity::Warning, "czujnik wolny", "sensor", true, true },
    { "SENSOR_ODD", Severity::Warning, "czujnik dziwny", "sensor", true, true },
    { "INFO_EVENT", Severity::Never, "zdarzenie", "controller", true, true },
    { "HIDDEN", Severity::Error, "ukryty", "subsystem", false, true },
    { "OPT_IN", Severity::Critical, "opcjonalny", "subsystem", true, false },
} };

// pl-PL texts of sms-alerts.md §Message texts.
inline constexpr Texts kTexts = { { "KRYT", "BLAD", "UWAGA" }, " +<k> innych", " (limit dzienny)", "NAPRAWIONE",
                                  "Test <Name>: powiadomienia dzialaja, <HH:MM>" };

inline constexpr Config kConfigA = { kCatalogue, kTexts, 1, true, true, false, 100, "Fixture", "fixture" };
inline constexpr Config kConfigB = { kCatalogue, kTexts, 4, false, false, true, 50, "Fixture", "fixture" };

using PolicyA = Policy<kConfigA>;
using PolicyB = Policy<kConfigB>;

// Epoch ms of a UTC instant (proleptic Gregorian).
constexpr int64_t utc_ms(int y, int m, int d, int hh, int mm, int ss = 0)
{
  y -= m <= 2 ? 1 : 0;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const int64_t yoe = y - era * 400;
  const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const int64_t days = era * 146097 + doe - 719468;
  return ((days * 24 + hh) * 60 + mm) * 60000 + ss * 1000;
}

inline constexpr int64_t kSecond = 1000;
inline constexpr int64_t kMinute = 60 * kSecond;
inline constexpr int64_t kHour = 60 * kMinute;

// Fake clock: the current time the tests advance.
struct Clock
{
  int64_t now;
  // Advances by `ms` and returns the new time.
  int64_t advance(int64_t ms)
  {
    now += ms;
    return now;
  }
};

// Settings of config A or B with the recipient set to `recipient`.
inline Settings settings_with(const Config &config, const char *recipient)
{
  Settings settings = defaults(config);
  settings.recipient = recipient;
  return settings;
}

// One active fault.
inline Fault fault(const char *code, const char *source, int64_t first_seen_ms)
{
  Fault item;
  item.code = code;
  item.source = source;
  item.first_seen_ms = first_seen_ms;
  return item;
}

} // namespace fixture
