// Stored-file helpers of the fault notifier (notify_internal.h): read with the file state of lib/notify/notify_api,
// keep a damaged file as `<path>.bad`, write through file_replace (temp + rename) and count the flash write. Paths are
// file system paths of the product (kSettingsPath, kStatePath), mapped to the VFS here.

#if __has_include("notify/notify_product.h")

#include <cstdio>
#include <cstring>

#include "core/flash_writes.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/psram.h"
#include "file_replace.h"
#include "notify/notify_internal.h"

namespace notify::internal
{

namespace
{

constexpr const char *kTag = "notify";
// Suffix of a damaged file kept for the operator.
constexpr const char *kBadSuffix = ".bad";

// The VFS path of `path` into `out`; false when it does not fit.
bool vfs(const char *path, char (&out)[core_fs::kVfsPathCap])
{
  return core_fs::vfs_path(path, out, sizeof out);
}

// Reads `size` bytes of the VFS file `full` into a PSRAM block; null when it does not open, is short or no memory.
psram::Array<char> read_all(const char *full, std::size_t size)
{
  psram::Array<char> data(static_cast<char *>(psram::allocate(size + 1)));
  FILE *file = data == nullptr ? nullptr : std::fopen(full, "rb");
  if (file == nullptr)
  {
    return nullptr;
  }
  const std::size_t got = std::fread(data.get(), 1, size, file);
  const bool closed = std::fclose(file) == 0;
  if (got != size || !closed)
  {
    return nullptr;
  }
  data[size] = '\0';
  return data;
}

} // namespace

// See notify_internal.h.
void recover(const char *path)
{
  char full[core_fs::kVfsPathCap];
  if (core_fs::is_mounted() && vfs(path, full) &&
      file_replace::recover_temp(full) == file_replace::Recovery::Failed)
  {
    LOGW(kTag, "%s: leftover temp file not removed", path);
  }
}

// See notify_internal.h.
FileState read_file(const char *path, JsonDocument &doc)
{
  const core_fs::Probe probe = core_fs::probe(path);
  if (probe.kind == fs_probe::Kind::Missing)
  {
    return FileState::Missing;
  }
  char full[core_fs::kVfsPathCap];
  psram::Array<char> data;
  if (probe.kind == fs_probe::Kind::File && vfs(path, full))
  {
    data = read_all(full, probe.size);
  }
  if (data == nullptr)
  {
    return FileState::Unread;
  }
  const DeserializationError parsed = deserializeJson(doc, data.get(), probe.size);
  return file_state(true, true, !parsed && doc.is<JsonObject>());
}

// See notify_internal.h.
void keep_bad(const char *path)
{
  char full[core_fs::kVfsPathCap];
  char bad[core_fs::kVfsPathCap + 4];
  if (!vfs(path, full))
  {
    return;
  }
  std::snprintf(bad, sizeof bad, "%s%s", full, kBadSuffix);
  std::remove(bad);
  if (std::rename(full, bad) != 0)
  {
    LOGE(kTag, "%s damaged, not renamed to %s", path, kBadSuffix);
    return;
  }
  LOGE(kTag, "%s damaged, kept as %s%s; defaults in use", path, path, kBadSuffix);
}

// See notify_internal.h.
bool write_file(const char *path, const JsonDocument &doc, const char *name)
{
  char full[core_fs::kVfsPathCap];
  if (!core_fs::is_mounted() || !vfs(path, full) || doc.overflowed())
  {
    return false;
  }
  const std::size_t length = measureJson(doc);
  psram::Array<char> text(static_cast<char *>(psram::allocate(length + 1)));
  if (text == nullptr)
  {
    return false;
  }
  serializeJson(doc, text.get(), length + 1);
  const file_replace::Result result = file_replace::write_replace(full, text.get(), length);
  if (result != file_replace::Result::Ok)
  {
    LOGE(kTag, "%s not stored: %s", path, file_replace::result_name(result));
    return false;
  }
  flash_writes::note(name, length);
  return true;
}

} // namespace notify::internal

#endif
