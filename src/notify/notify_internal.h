#pragma once

// Internal header of src/notify/ (not for products): the product's service and API types, the stored-file helpers and
// the calls between the settings store, the state file and the runtime. Included only under
// `__has_include("notify/notify_product.h")`. The HTTPS channels (docs/contract.md §31, since 0.43.0) are compiled only
// with the product's notify/notify_https_product.h; without it the https_* calls below are made only in discarded
// `if constexpr (kHttpsOn)` branches and are defined nowhere.

#include <ArduinoJson.h>

#include <string>
#include <string_view>

#include "core/build_switch.h"
#include "notify/notify.h"
#include "notify/notify_product.h"
#include "notify_api.h"
#include "notify_service.h"
#include "notify_transport.h"

#if __has_include("notify/notify_https_product.h")
#include "https_api.h"
#include "https_settings.h"
#include "https_transport.h"
#include "notify/notify_https_product.h"
#define NOTIFY_HTTPS_ON 1
#else
#define NOTIFY_HTTPS_ON 0
#endif

namespace notify::internal
{

// Whether the product has the HTTPS channels (its notify/notify_https_product.h); it must agree with kHttpsChannels.
inline constexpr bool kHttpsOn = NOTIFY_HTTPS_ON == 1;
static_assert(kHttpsOn == kHttpsChannels,
              "kHttpsChannels true needs notify/notify_https_product.h, false needs it absent (contract 31)");

// The zteBridge format of this build: kZteFormat in a private build, else nullptr, so a public image references
// nothing of notify_zte.cpp (op. 2026-11-26, Z-983).
consteval const ZteFormat *build_zte()
{
  if constexpr (build_switch::kPrivateBuild)
  {
    return &kZteFormat;
  }
  else
  {
    return nullptr;
  }
}

// The product's configuration with the zteBridge format of this build; every runtime part reads this one.
inline constexpr Config kBuildConfig = with_zte(kConfig, build_zte());

using ProductService = Service<kBuildConfig>;
using ProductApi = Api<kBuildConfig>;

// Removes a temp file a cut write left next to `path` (file_replace::recover_temp on its VFS path). Start, before the
// first read of `path`.
void recover(const char *path);
// Reads the JSON file `path` into `doc` (PSRAM allocator) and tells what the read found; `doc` is an object only for
// Loaded. Any task that may use the file system.
FileState read_file(const char *path, JsonDocument &doc);
// Renames a damaged `path` to `<path>.bad` (an older .bad replaced), logged. Same task as the read.
void keep_bad(const char *path);
// Writes `doc` to `path` through a temp file and a rename; `name` is the flash write counter's name. False, logged
// once per failure streak by the caller, when not stored.
bool write_file(const char *path, const JsonDocument &doc, const char *name);

// Loads the settings file into the copy (see notify::init).
void init_settings();
// Creates the lock of the published state and warnings (see notify::init).
void init_publish();
// Loads the state file into `service`; a damaged file is kept as .bad, an unread one refuses saves. Owner task.
void load_state(ProductService &service);
// Writes the state file of `service`; false when refused (unread at start) or not stored. Owner task.
bool save_state(const ProductService &service);

// The HTTPS channels (only with kHttpsOn; notify_https_store.cpp, notify_https_task.cpp).

// Result of a channel part of a settings save.
struct HttpsPatch
{
  bool ok = true;
  std::string field;          // the refused key, "" when ok
  const char *text = nullptr; // its Polish refusal text
};
// Answer of a connection check route.
struct HttpsCheck
{
  RequestReply reply{ 200, nullptr, nullptr }; // a refusal or 404 (its field in `field`), else 200 with ok, detail
  bool ok = false;
  std::string detail;
  std::string field; // the refused key of a 400, "" otherwise
};

// Start: the protected values read from NVS over the settings file object `file`, the channel settings loaded key by
// key from it (a refused key logged); a file that held protected values has them moved to NVS and is written again
// without them by `rewrite` (the notifier keys of the caller plus the channel file part). Start task.
void https_load(JsonObject file, bool (*rewrite)());
// Adds the channel keys of the current (or, with `candidate`, the patched) channel settings in settings file form
// (no protected value). Any task holding no notifier lock.
void https_file_json(JsonObject out, bool candidate);
// Patches the channel keys of `request` over the current channel settings into the candidate, or with `whole` over
// the channel defaults (a missing key, a secret too, takes its default). httpd task.
HttpsPatch https_patch(JsonObjectConst request, bool whole);
// Adds every channel key of the current channel settings in stored form, the protected values in clear (the product's
// backup file only, never an API reply or a log); false when the lock stayed busy. Any task holding no notifier lock.
bool https_stored_json(JsonObject out);
// Writes the protected values of the candidate that differ from NVS; false, logged, when not stored. httpd task.
bool https_store_protected();
// The candidate becomes the current channel settings; false, logged, when the lock stayed busy (the stored values
// take effect at the next start). httpd task, after the save was stored.
bool https_take_candidate();
// Adds the channel key names to the page facts object `page`. Any task.
void https_page_json(JsonObject page);
// Adds the public channel keys (protected values as `<key>Set`). Any task.
void https_public_json(JsonObject settings);
// Whether a request key is a channel key (notify_api passes it). Any task.
bool https_key(std::string_view key);
// The channel hook of the owner task. Owner task only.
ChannelHook *https_hook();
// Before the step of a pass: the hook follows the channel settings and the product `name`, a check request of httpd
// is started. Owner task only.
void https_before_step(std::string_view name, int64_t mono_ms);
// After the pump of a pass: the hook's retry note logged, a check result handed to httpd. Owner task only.
void https_after_pump();
// The connection check route: validates `body` over the stored channel settings, hands it to the owner task and waits
// at most kCheckTimeoutMs and two owner passes under the request watchdog guard. httpd task.
HttpsCheck https_check(JsonObjectConst body);
#if NOTIFY_HTTPS_ON
// A copy of the current channel settings; false when the lock stayed busy. Any task.
bool https_channel(https::ChannelSettings &out);
// The port of the HTTPS task (notify_https_task.cpp) the hook sends through. Any task (a reference only).
https::HttpPort &https_port();
// Creates the lock of the check hand-over. start_https(), before the owner task runs.
void https_init_check();
#endif

} // namespace notify::internal
