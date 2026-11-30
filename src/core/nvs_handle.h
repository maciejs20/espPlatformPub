#pragma once

// NVS access helpers of src/core: an RAII handle that closes itself, the entry probe of a namespace and the erase of a
// whole namespace (used by the cross-product switch, open to products). Wraps the ESP-IDF nvs.h calls on the default
// NVS partition.
//
// Threads: NVS is thread-safe in ESP-IDF; one Handle object belongs to the task that opened it (not shared).

#include <nvs.h>

namespace core_nvs
{

// Access mode of Handle::open().
enum class Mode : unsigned char
{
  ReadOnly,
  ReadWrite,
};

// An open NVS namespace, closed by the destructor (or close()). Not copyable, not movable: it lives in one scope.
class Handle
{
public:
  Handle() = default;
  ~Handle();
  Handle(const Handle &) = delete;
  Handle &operator=(const Handle &) = delete;

  // Opens `ns` in `mode` (a handle still open is closed first) and returns the nvs_open result: ESP_OK, or e.g.
  // ESP_ERR_NVS_NOT_FOUND for a read-only open of a namespace that does not exist. ReadWrite creates the namespace.
  esp_err_t open(const char *ns, Mode mode);
  // Closes the handle (no commit: a writer calls nvs_commit() itself). Nothing when not open.
  void close();
  // True after a successful open() until close().
  bool is_open() const
  {
    return open_;
  }
  // The raw handle for nvs_get_* / nvs_set_* / nvs_commit; only valid while is_open().
  nvs_handle_t get() const
  {
    return handle_;
  }

private:
  nvs_handle_t handle_ = 0;
  bool open_ = false;
};

// True when the namespace `ns` holds at least one entry. An iterator search: it creates nothing.
bool has_entries(const char *ns);

// Erases every entry of the namespace `ns` and commits. A namespace that is empty or missing is left alone (no
// read-write open, which would create it) and gives ESP_OK. Returns the first failing NVS result otherwise. The caller
// logs; nothing is logged here.
esp_err_t erase_namespace(const char *ns);

} // namespace core_nvs
