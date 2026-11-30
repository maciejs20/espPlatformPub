// Cross-product switch (product_switch.h): NVS and LittleFS side of lib/core/core_product_switch.  Reads the id key,
// checks which other products left NVS entries, erases what the decision names and writes this product's id.

#include "core/product_switch/product_switch.h"

#include <dirent.h>
#include <nvs.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include "core/flash_writes.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/nvs_handle.h"
#include "core/product_switch_product.h"
#include "core/supervisor.h"
#include "product_switch_decide.h"

static_assert(product_switch::valid_products(product_switch::kOwnId, product_switch::kOthers),
              "core/product_switch_product.h: invalid product id, namespace or path");

namespace product_switch
{
namespace
{
constexpr const char *kTag = "switch";

// The other products of the product header.
constexpr std::span<const Product> kProducts{kOthers};

// Reads the stored id into `out` (kIdMaxLen + 1 bytes).  An id too long for the buffer is no product's id: Id with an
// empty `out`, so the decision treats it like an unknown id.
Stored read_id(char *out, std::size_t cap)
{
  out[0] = '\0';
  nvs_handle_t h;
  esp_err_t err = nvs_open(kIdNamespace, NVS_READONLY, &h);
  if (err == ESP_OK)
  {
    std::size_t len = cap;
    err = nvs_get_str(h, kIdKey, out, &len);
    nvs_close(h);
  }
  if (err == ESP_OK)
  {
    return Stored::Id;
  }
  if (err == ESP_ERR_NVS_NOT_FOUND)
  {
    return Stored::None;
  }
  if (err == ESP_ERR_NVS_INVALID_LENGTH)
  {
    out[0] = '\0';
    return Stored::Id;
  }
  LOGW(kTag, "product id unreadable: %s", esp_err_to_name(err));
  return Stored::Unreadable;
}

// Writes this product's id; false on any NVS error (logged).
bool write_id()
{
  nvs_handle_t h;
  esp_err_t err = nvs_open(kIdNamespace, NVS_READWRITE, &h);
  if (err == ESP_OK)
  {
    err = nvs_set_str(h, kIdKey, kOwnId);
    if (err == ESP_OK)
    {
      err = nvs_commit(h);
    }
    nvs_close(h);
  }
  if (err != ESP_OK)
  {
    LOGE(kTag, "product id '%s' not written: %s", kOwnId, esp_err_to_name(err));
    return false;
  }
  flash_writes::note("product_switch", std::strlen(kOwnId) + 1);
  return true;
}

// Bit i set when any namespace of the other product i holds an entry.
std::uint32_t present_mask()
{
  std::uint32_t mask = 0;
  for (std::size_t i = 0; i < kProducts.size(); ++i)
  {
    for (const char *ns : kProducts[i].namespaces)
    {
      if (core_nvs::has_entries(ns))
      {
        mask |= 1u << i;
        break;
      }
    }
  }
  return mask;
}

// Erases every entry of the namespace `ns` of product `owner` through core_nvs::erase_namespace (an empty or missing
// namespace is left alone and not logged).  Returns false on an NVS error (logged).
bool erase_namespace(const char *ns, const char *owner)
{
  if (!core_nvs::has_entries(ns))
  {
    return true;
  }
  const esp_err_t err = core_nvs::erase_namespace(ns);
  if (err != ESP_OK)
  {
    LOGE(kTag, "NVS namespace '%s' of %s not erased: %s", ns, owner, esp_err_to_name(err));
    return false;
  }
  LOGE(kTag, "erased NVS namespace '%s' of %s", ns, owner);
  flash_writes::note("product_switch", 0);
  return true;
}

// Outcome of looking for the first child of a directory.
enum class Child : std::uint8_t
{
  None,  // the directory is empty
  Found, // its path is appended to the buffer
  Error, // the directory did not open or the child's path does not fit
};

// Appends "/<name>" of the first entry (not "." or "..") of the directory in `buf` (length `len`, room for
// core_fs::kVfsPathCap bytes) and sets `child_len` to the new length.
Child first_child(char *buf, std::size_t len, std::size_t &child_len)
{
  DIR *d = opendir(buf);
  if (d == nullptr)
  {
    return Child::Error;
  }
  const dirent *e = readdir(d);
  while (e != nullptr && (std::strcmp(e->d_name, ".") == 0 || std::strcmp(e->d_name, "..") == 0))
  {
    e = readdir(d);
  }
  Child result = Child::None;
  if (e != nullptr)
  {
    const std::size_t name_len = std::strlen(e->d_name);
    result = len + 1 + name_len < core_fs::kVfsPathCap ? Child::Found : Child::Error;
    if (result == Child::Found)
    {
      buf[len] = '/';
      std::memcpy(buf + len + 1, e->d_name, name_len + 1);
      child_len = len + 1 + name_len;
    }
  }
  closedir(d);
  return result;
}

// Removes the VFS path in `buf` (its length `len`, room for core_fs::kVfsPathCap bytes) and everything below it.
// One removal per entry: a directory is reopened after each removed child, so no entry is skipped by a directory
// changing under readdir().  `budget` counts down the entries this boot may still remove; the watchdog is fed per
// removal.  Returns true when the path is gone (also when it never existed).
bool remove_tree(char *buf, std::size_t len, std::uint8_t depth, std::uint32_t &budget)
{
  struct stat st;
  if (stat(buf, &st) != 0)
  {
    return errno == ENOENT;
  }
  const bool dir = S_ISDIR(st.st_mode);
  if (budget == 0 || (dir && depth >= kMaxRemoveDepth))
  {
    return false;
  }
  // Each pass removes one child or fails, so the budget bounds the loop.
  std::size_t child_len = 0;
  Child c = dir ? first_child(buf, len, child_len) : Child::None;
  while (c == Child::Found)
  {
    const bool removed = remove_tree(buf, child_len, static_cast<std::uint8_t>(depth + 1), budget);
    buf[len] = '\0';
    c = removed ? first_child(buf, len, child_len) : Child::Error;
  }
  if (c == Child::Error)
  {
    return false;
  }
  supervisor::setup_checkpoint();
  --budget;
  return (dir ? rmdir(buf) : unlink(buf)) == 0;
}

// Removes the file system path `path` of product `owner` recursively; a missing path is fine.  Returns false when the
// storage is not mounted or a removal failed (logged).
bool remove_path(const char *path, const char *owner, std::uint32_t &budget)
{
  if (!core_fs::is_mounted())
  {
    LOGE(kTag, "storage not mounted: '%s' of %s not removed", path, owner);
    return false;
  }
  char buf[core_fs::kVfsPathCap];
  if (!core_fs::vfs_path(path, buf, sizeof buf))
  {
    LOGE(kTag, "path '%s' of %s too long", path, owner);
    return false;
  }
  if (!core_fs::present(path))
  {
    return true;
  }
  const std::uint32_t before = budget;
  if (!remove_tree(buf, std::strlen(buf), 0, budget))
  {
    LOGE(kTag, "'%s' of %s not fully removed (errno %d)", path, owner, errno);
    return false;
  }
  LOGE(kTag, "removed '%s' of %s (%u entries)", path, owner, static_cast<unsigned>(before - budget));
  flash_writes::note("product_switch", 0);
  return true;
}

// Erases every namespace and path of the other product `p`; every step runs even after a failure.  Returns true when
// all succeeded.
bool erase_product(const Product &p, std::uint32_t &budget)
{
  bool ok = true;
  for (const char *ns : p.namespaces)
  {
    ok = erase_namespace(ns, p.id) && ok;
  }
  for (const char *path : p.paths)
  {
    ok = remove_path(path, p.id, budget) && ok;
  }
  return ok;
}
} // namespace

// Decides by the stored id and the present namespaces, then erases and writes the id as decided.
void check()
{
  char stored_id[kIdMaxLen + 1];
  const Stored stored = read_id(stored_id, sizeof stored_id);
  const Decision d = decide(stored, stored_id, kOwnId, kProducts, present_mask());
  switch (d.action)
  {
  case Action::Keep:
    return;
  case Action::Retry:
    LOGW(kTag, "product id unreadable: nothing erased, retried at the next boot");
    return;
  case Action::WriteId:
    if (write_id())
    {
      LOGI(kTag, "product id '%s' stored", kOwnId);
    }
    return;
  case Action::Erase:
    break;
  }
  LOGE(kTag, "product switch to '%s' from %s: erasing the previous product's data", kOwnId,
       d.stored_other >= 0 ? kProducts[static_cast<std::size_t>(d.stored_other)].id : "a version without product id");
  std::uint32_t budget = kMaxRemoveEntries;
  bool ok = true;
  for (std::size_t i = 0; i < kProducts.size(); ++i)
  {
    if ((d.erase_mask & (1u << i)) != 0)
    {
      ok = erase_product(kProducts[i], budget) && ok;
    }
  }
  if (ok && write_id())
  {
    LOGE(kTag, "product switch done: product id '%s' stored", kOwnId);
    return;
  }
  LOGE(kTag, "product switch incomplete: the erase is repeated at the next boot");
}

} // namespace product_switch
