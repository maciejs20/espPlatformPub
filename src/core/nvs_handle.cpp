// NVS handle, entry probe and namespace erase (core/nvs_handle.h).

#include "core/nvs_handle.h"

namespace core_nvs
{

// Closes what is still open.
Handle::~Handle()
{
  close();
}

// Closes a previous handle, then opens.
esp_err_t Handle::open(const char *ns, Mode mode)
{
  close();
  const esp_err_t err = nvs_open(ns, mode == Mode::ReadWrite ? NVS_READWRITE : NVS_READONLY, &handle_);
  open_ = err == ESP_OK;
  return err;
}

// nvs_close once.
void Handle::close()
{
  if (open_)
  {
    nvs_close(handle_);
    open_ = false;
  }
}

// nvs_entry_find on the default partition; the iterator is released in every case (nullptr is allowed).
bool has_entries(const char *ns)
{
  nvs_iterator_t it = nullptr;
  const esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, ns, NVS_TYPE_ANY, &it);
  nvs_release_iterator(it);
  return err == ESP_OK;
}

// Probe first, so an absent namespace is not created by the read-write open.
esp_err_t erase_namespace(const char *ns)
{
  if (!has_entries(ns))
  {
    return ESP_OK;
  }
  Handle h;
  esp_err_t err = h.open(ns, Mode::ReadWrite);
  if (err == ESP_OK)
  {
    err = nvs_erase_all(h.get());
  }
  if (err == ESP_OK)
  {
    err = nvs_commit(h.get());
  }
  return err;
}

} // namespace core_nvs
