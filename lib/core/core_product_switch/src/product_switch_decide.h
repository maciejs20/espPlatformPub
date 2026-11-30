#pragma once

// Cross-product switch (op. 2026-11-02, both products): when the other product is installed by OTA, the first boot
// after the switch erases the previous product's data (its NVS namespaces and LittleFS paths); an update within one
// product keeps all data.  The running product's id is kept in its own NVS namespace (kIdNamespace / kIdKey) and
// written only after every erase step succeeded, so a reset or failure midway repeats the erase at the next boot.
//
// This library holds the decision and the compile-time check of the product data (docs/contract.md, "Cross-product
// switch"); the NVS and file calls are in src/core/product_switch.  Pure logic, no shared state: any task.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace product_switch
{

// NVS namespace and key of the running product's id; owned by the shared code, never a product's namespace.
inline constexpr const char *kIdNamespace = "plat_id";
inline constexpr const char *kIdKey = "product";
// Longest product id: the stored id is read into a buffer of kIdMaxLen + 1 bytes.
inline constexpr std::size_t kIdMaxLen = 31;
// Longest NVS namespace name: NVS_KEY_NAME_MAX_SIZE (16) of ESP-IDF minus the terminating NUL.
inline constexpr std::size_t kNamespaceMaxLen = 15;
// Longest file system path of a product: well below core_fs::kVfsPathCap (128) minus the mount point, so the
// recursive removal has room for the names below it.
inline constexpr std::size_t kPathMaxLen = 32;
// Other products a product can name: one bit each in Decision::erase_mask.
inline constexpr std::size_t kMaxOthers = 32;
// Bounds of the recursive removal of one path: directory depth and entries removed in one boot.  A product's files
// are a few hundred at most; a bound reached is a failed step, the id stays unwritten and the next boot goes on.
inline constexpr std::uint8_t kMaxRemoveDepth = 8;
inline constexpr std::uint32_t kMaxRemoveEntries = 4096;

// Another product's data: its id and everything it stores (NVS namespaces, LittleFS paths removed recursively).
struct Product
{
  const char *id;
  std::span<const char *const> namespaces;
  std::span<const char *const> paths;
};

// What the start read from the id key.
enum class Stored : std::uint8_t
{
  None,       // no id stored (first install, an update from a version without the id, or NVS erased)
  Id,         // an id was read
  Unreadable, // NVS error other than "not found": cannot tell
};

// What the start does.
enum class Action : std::uint8_t
{
  Keep,    // the stored id is ours: nothing to do
  WriteId, // no data of another product: write our id, erase nothing
  Erase,   // erase the products of Decision::erase_mask, then write our id when every step succeeded
  Retry,   // the stored id could not be read: change nothing, try again at the next boot
};

// The decision: the action and, for Erase, one bit per index of the other products to erase.
struct Decision
{
  Action action = Action::Keep;
  std::uint32_t erase_mask = 0;
  // Index of the other product the stored id names (a switch from a version with the id); -1 otherwise.
  std::int8_t stored_other = -1;
};

// Decides one start.  `stored` / `stored_id` = what the id key held (`stored_id` used only for Stored::Id); `own_id` =
// this product; `others` = the other products; `present_mask` = bit i set when any NVS namespace of others[i] holds
// an entry.  Stored id ours: Keep.  Stored id of others[i]: Erase that product.  No id, or an id no product has:
// Erase every product of `present_mask`, or WriteId when it is 0.  Unreadable: Retry.
Decision decide(Stored stored, std::string_view stored_id, std::string_view own_id, std::span<const Product> others,
                std::uint32_t present_mask);

// API name of `action` for the log: "keep", "write_id", "erase", "retry".
const char *action_name(Action action);

// True when `id` is a usable product id: 1..kIdMaxLen characters.
constexpr bool valid_id(const char *id)
{
  if (id == nullptr)
  {
    return false;
  }
  const std::string_view v(id);
  return !v.empty() && v.size() <= kIdMaxLen;
}

// True when `ns` is a usable NVS namespace of another product: 1..kNamespaceMaxLen characters and not kIdNamespace.
constexpr bool valid_namespace(const char *ns)
{
  if (ns == nullptr)
  {
    return false;
  }
  const std::string_view v(ns);
  return !v.empty() && v.size() <= kNamespaceMaxLen && v != std::string_view(kIdNamespace);
}

// True when `path` is a usable file system path: starts with "/", names something below the root (not "/" itself),
// at most kPathMaxLen characters, no ".." and no "//".
constexpr bool valid_path(const char *path)
{
  if (path == nullptr)
  {
    return false;
  }
  const std::string_view v(path);
  return v.size() >= 2 && v.size() <= kPathMaxLen && v.front() == '/' && v.find("..") == std::string_view::npos &&
         v.find("//") == std::string_view::npos;
}

// True when every name of `p` is valid (valid_namespace, valid_path) and its id differs from `own_id`.
constexpr bool valid_product(const Product &p, std::string_view own_id)
{
  if (!valid_id(p.id) || std::string_view(p.id) == own_id)
  {
    return false;
  }
  for (const char *ns : p.namespaces)
  {
    if (!valid_namespace(ns))
    {
      return false;
    }
  }
  for (const char *path : p.paths)
  {
    if (!valid_path(path))
    {
      return false;
    }
  }
  return true;
}

// Compile-time check of a product's data (static_assert in src/core/product_switch): a valid own id, at most
// kMaxOthers other products, each valid and with an id no other entry has.
constexpr bool valid_products(const char *own_id, std::span<const Product> others)
{
  if (!valid_id(own_id) || others.size() > kMaxOthers)
  {
    return false;
  }
  for (std::size_t i = 0; i < others.size(); ++i)
  {
    if (!valid_product(others[i], own_id))
    {
      return false;
    }
    for (std::size_t j = 0; j < i; ++j)
    {
      if (std::string_view(others[i].id) == std::string_view(others[j].id))
      {
        return false;
      }
    }
  }
  return true;
}

} // namespace product_switch
