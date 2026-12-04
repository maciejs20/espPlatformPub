#pragma once

// Product configuration of the fault notifier: the catalogue, the message texts (the product's language) and the
// fixed product choices (number of allowed-hours windows, recovery messages, recipient required). A product defines
// one `constexpr Config` and instantiates notify::Policy with it; valid() is checked by static_assert there. Pure:
// any task.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "notify_catalog.h"

namespace notify
{

// Longest catalogue text and message text part (sms-alerts.md §Faults and severities: at most 40 characters).
inline constexpr std::size_t kTextMax = 40;
// Longest test text pattern: one segment (the operator's pl-PL test text has 44 characters with its tokens, so the
// 40-character limit of the other parts cannot apply to it).
inline constexpr std::size_t kTestTextMax = 160;
// Most allowed-hours windows per severity (sms-alerts.md §Policy: at most 4 windows).
inline constexpr uint8_t kWindowsMax = 4;

// Most faults listed in one generic message and outbox entries (sms-alerts.md §Transport: at most 20 faults; the
// outbox bound of the service, see notify_service.h).
inline constexpr uint8_t kFaultsMax = 20;
inline constexpr uint8_t kOutboxMax = 16;
// Longest owner pass of Config::owner_pass_ms: well below the 8 s connection check, whose margin it is.
inline constexpr uint16_t kOwnerPassMaxMs = 1000;
// Longest correlation id slug: `<slug>-<13 digit ms>-<n>` stays far below the 64-character ref bound.
inline constexpr std::size_t kRefSlugMax = 20;

// The MQTT contract (sms-alerts.md §Transport): the generic notification (`<prefix>/notify`) or the zteBridge order
// (fixed `/internet/mc889/sms/send` since 0.59.0), allowed only for the operator's own home projects. A user setting
// since 0.49.0; Config::contract is its default. ZteOrder takes effect only with Config::zte set (since 0.51.0).
enum class Contract : uint8_t
{
  Generic,
  ZteOrder,
};

// The zteBridge order format (notify_transport.h): its contract spec, JSON value and texts. Only a private build links
// it (op. 2026-11-26, Z-983); a Config without it offers the generic contract alone and has no format setting.
struct ZteFormat;

// Message texts (sms-alerts.md §Message texts); tokens `<k>`, `<Name>`, `<HH:MM>` are replaced when composed.
struct Texts
{
  std::array<std::string_view, 3> tags; // tag of each sent severity by rank (notify.tag.<severity>)
  std::string_view more;                // tail of a cut list, e.g. " +<k> innych" (notify.more)
  std::string_view daily_limit;         // marker of the last message a cap allows (notify.dailyLimit)
  std::string_view recovery_tag;        // tag of a recovery message
  std::string_view test;                // test text, e.g. "Test <Name>: ..., <HH:MM>" (notify.test)
};

// The fixed configuration of one product.
struct Config
{
  std::span<const CatalogEntry> catalogue;
  Texts texts;
  uint8_t windows;          // allowed-hours windows per severity, 1..kWindowsMax
  bool recovery;            // one recovery message per notified fault once it is gone
  bool recipient_required;  // a severity without recipient sends nothing (zteBridge order)
  bool budget_visible;      // the page shows the length budget setting
  uint16_t log_entries;     // entries of the notification log
  std::string_view default_name;
  std::string_view default_prefix;
  Contract contract = Contract::Generic; // default of the MQTT contract setting (Settings::contract)
  std::string_view ref_slug = "notify";  // slug of the correlation id, 1..kRefSlugMax characters a-z 0-9
  uint8_t faults_max = kFaultsMax;       // faults listed in a generic message, 1..kFaultsMax
  uint8_t outbox = kOutboxMax;           // messages waiting for the transport, 1..kOutboxMax
  // One pass of the notifier's owner task at most, 1..kOwnerPassMaxMs: an HTTPS connection check ends its request this
  // long before its deadline, so the owner takes the outcome by then (source kMqttPubPassMs, 100 ms).
  uint16_t owner_pass_ms = 100;
  // The zteBridge format of a private build (since 0.51.0, last so positional initialisers of products stay valid):
  // the espPlatform runtime sets it from build_switch::kPrivateBuild over the product's Config; nullptr = generic
  // contract only, no format setting.
  const ZteFormat *zte = nullptr;
};

// The default MQTT contract of `config`: Config::contract with the zteBridge format, else Generic.
constexpr Contract default_contract(const Config &config)
{
  return config.zte != nullptr ? config.contract : Contract::Generic;
}

// Whether a message needs a recipient under `contract`: the product requires one (`product_requires`), or the
// zteBridge order is sent (ZteOrder with the format `zte` linked; an order without `to` cannot be delivered, review
// R-17). A direct channel adds its own requirement (Policy::step).
constexpr bool recipient_needed(bool product_requires, const ZteFormat *zte, Contract contract)
{
  return product_requires || (contract == Contract::ZteOrder && zte != nullptr);
}

// recipient_needed of a product configuration.
constexpr bool recipient_needed(const Config &config, Contract contract)
{
  return recipient_needed(config.recipient_required, config.zte, contract);
}

// `config` with the zteBridge format `zte` (nullptr removes it); the runtime's build configuration.
constexpr Config with_zte(const Config &config, const ZteFormat *zte)
{
  Config result = config;
  result.zte = zte;
  return result;
}

namespace detail
{

// Characters (UTF-8 code points) of a text.
consteval std::size_t chars(std::string_view text)
{
  std::size_t count = 0;
  for (const char c : text)
  {
    count += (static_cast<unsigned char>(c) & 0xc0) != 0x80 ? 1 : 0;
  }
  return count;
}

// Whether every message text part has at most kTextMax characters (the test pattern kTestTextMax), tags non-empty.
consteval bool texts_valid(const Texts &texts)
{
  bool ok = chars(texts.more) <= kTextMax && chars(texts.daily_limit) <= kTextMax &&
            chars(texts.recovery_tag) <= kTextMax && !texts.test.empty() && chars(texts.test) <= kTestTextMax;
  for (const std::string_view tag : texts.tags)
  {
    ok = ok && !tag.empty() && chars(tag) <= kTextMax;
  }
  return ok;
}

// Whether the catalogue is non-empty, its codes unique and its texts short.
consteval bool catalogue_valid(std::span<const CatalogEntry> catalogue)
{
  if (catalogue.empty())
  {
    return false;
  }
  for (std::size_t i = 0; i < catalogue.size(); ++i)
  {
    if (catalogue[i].code == nullptr || catalogue[i].text == nullptr || chars(catalogue[i].text) > kTextMax)
    {
      return false;
    }
    for (std::size_t j = i + 1; j < catalogue.size(); ++j)
    {
      if (std::string_view(catalogue[i].code) == std::string_view(catalogue[j].code))
      {
        return false;
      }
    }
  }
  return true;
}

// Whether a ref slug has 1..kRefSlugMax characters a-z 0-9.
consteval bool slug_valid(std::string_view slug)
{
  bool ok = !slug.empty() && slug.size() <= kRefSlugMax;
  for (const char c : slug)
  {
    ok = ok && ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'));
  }
  return ok;
}

} // namespace detail

// Whether a product configuration is usable: windows 1..kWindowsMax, catalogue non-empty with unique codes, texts at
// most kTextMax characters (test pattern kTestTextMax), at least one log entry, faults max 1..kFaultsMax, outbox
// 1..kOutboxMax, ref slug 1..kRefSlugMax characters a-z 0-9, owner pass 1..kOwnerPassMaxMs.
consteval bool valid(const Config &config)
{
  return config.owner_pass_ms >= 1 && config.owner_pass_ms <= kOwnerPassMaxMs && config.windows >= 1 &&
         config.windows <= kWindowsMax && config.log_entries >= 1 &&
         config.faults_max >= 1 && config.faults_max <= kFaultsMax && config.outbox >= 1 &&
         config.outbox <= kOutboxMax && detail::slug_valid(config.ref_slug) &&
         detail::catalogue_valid(config.catalogue) && detail::texts_valid(config.texts);
}

} // namespace notify
