// Boot markers (boot_marker.h): an NVS key in the namespace "panel_boot" and a file on LittleFS, both written after a
// successful start, read and classified by boot_mark::classify() at the next start.

#include "core/boot_marker/boot_marker.h"

#include <LittleFS.h>
#include <nvs.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "app/app_config.h"
#include "core/flash_writes.h"
#include "core/fs/fs.h"
#include "core/log.h"

namespace boot_marker
{
namespace
{
constexpr const char *kTag = "boot";

// NVS namespace and key of the marker: its own namespace, apart from the settings (Z-870).
constexpr const char *kNvsNamespace = cfg::kBootMarkNvsNamespace;
constexpr const char *kNvsKey = "mark";
// Marker file on LittleFS (core_fs path, not the VFS path).
constexpr const char *kFsMarkPath = cfg::kBootMarkFsPath;

// Written once by check() in setup(), read by any task.
std::atomic<std::uint8_t> s_state{static_cast<std::uint8_t>(boot_mark::State::FirstStart)};
// Which markers check() found (setup only).
bool s_nvs_found = false;
bool s_fs_found = false;

// True when the NVS marker key exists.
bool nvs_mark_present()
{
  nvs_handle_t h;
  if (nvs_open(kNvsNamespace, NVS_READONLY, &h) != ESP_OK)
  {
    return false;
  }
  std::uint8_t v = 0;
  const bool found = nvs_get_u8(h, kNvsKey, &v) == ESP_OK;
  nvs_close(h);
  return found;
}

// Writes the NVS marker key; false on any NVS error (logged).
bool write_nvs_mark()
{
  nvs_handle_t h;
  esp_err_t err = nvs_open(kNvsNamespace, NVS_READWRITE, &h);
  if (err == ESP_OK)
  {
    err = nvs_set_u8(h, kNvsKey, 1);
    if (err == ESP_OK)
    {
      err = nvs_commit(h);
    }
    nvs_close(h);
  }
  if (err != ESP_OK)
  {
    LOGW(kTag, "NVS marker not written: %s", esp_err_to_name(err));
    return false;
  }
  flash_writes::note("boot_marker", 1);
  return true;
}

// Writes the marker file; false when LittleFS is not mounted or the write fails.
bool write_fs_mark()
{
  if (!core_fs::is_mounted())
  {
    return false;
  }
  File f = LittleFS.open(kFsMarkPath, "w");
  if (!f)
  {
    LOGW(kTag, "file marker not written");
    return false;
  }
  const std::size_t written = f.write(static_cast<std::uint8_t>('1'));
  f.close();
  flash_writes::note("boot_marker", written);
  return true;
}
} // namespace

// Reads the markers and stores the classification.
void check()
{
  s_nvs_found = nvs_mark_present();
  const bool mounted = core_fs::is_mounted();
  s_fs_found = mounted && LittleFS.exists(kFsMarkPath);
  const boot_mark::State st = boot_mark::classify(s_nvs_found, s_fs_found, core_fs::formatted_at_boot(), mounted);
  s_state.store(static_cast<std::uint8_t>(st), std::memory_order_release);
  if (st == boot_mark::State::NvsErased)
  {
    LOGE(kTag, "NVS was erased: settings and keys of this panel were lost (files kept)");
  }
  else
  {
    LOGI(kTag, "start: %s", boot_mark::state_name(st));
  }
}

// Writes only the markers check() did not find (no flash write on a normal start).
void mark_started()
{
  if (!s_nvs_found)
  {
    s_nvs_found = write_nvs_mark();
  }
  if (!s_fs_found)
  {
    s_fs_found = write_fs_mark();
  }
}

// The stored classification.
boot_mark::State state()
{
  return static_cast<boot_mark::State>(s_state.load(std::memory_order_acquire));
}

} // namespace boot_marker
