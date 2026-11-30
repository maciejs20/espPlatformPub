// The fixture's definitions the shared web code expects from a product (docs/contract.md, "Hooks" and "Login"): route
// registration, the link-time hooks and the two hooks of the shared login (an in-RAM password store).  httpd task.

#include <esp_http_server.h>

#include "web/auth.h"
#include "web/hooks.h"
#include "web/http_server.h"
#include "web/http_util.h"
#include "web/routes.h"
#include "web/wifi_setup.h"

namespace web
{

namespace
{

// GET /health/live: 200 without login (docs/contract.md).
esp_err_t handle_live(httpd_req_t *req)
{
  httpd_resp_set_type(req, "application/json");
  set_nosniff(req);
  return httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
}

// The fixture's password store: RAM only, so the fixture starts in setup after every boot (it has no user data).
struct RamHash
{
  bool present = false;
  web_session::StoredHash hash{};
};
RamHash s_ram_hash;

// web_session::HashBackend::read over s_ram_hash: NotFound until a password is set.
web_session::StoreRead ram_read(void *, web_session::StoredHash &out, size_t &size)
{
  if (!s_ram_hash.present)
  {
    return web_session::StoreRead::NotFound;
  }
  out = s_ram_hash.hash;
  size = sizeof out;
  return web_session::StoreRead::Ok;
}

// web_session::HashBackend::write over s_ram_hash; never fails.
bool ram_write(void *, const web_session::StoredHash &hash)
{
  s_ram_hash.hash = hash;
  s_ram_hash.present = true;
  return true;
}

} // namespace

// Registers the health route.
void register_health(httpd_handle_t server)
{
  static const httpd_uri_t kLive{"/health/live", HTTP_GET, handle_live, nullptr};
  register_route(server, kLive);
}

// See web/routes.h.
void register_all_routes(httpd_handle_t server)
{
  register_health(server);
  register_auth(server);
  register_system(server);
  register_coredump(server);
  register_ota(server);
  register_memory(server);
  register_wifi_setup(server);
  register_notify(server);
  register_assets(server);
}

// See web/hooks.h: the fixture has no screen, no sleep and no own memory pool.
void upload_progress(int)
{
}

// See web/hooks.h.
void upload_finished(bool)
{
}

// See web/hooks.h.
void upload_inhibit_sleep(bool)
{
}

// See web/hooks.h.
void memory_extra_pool(JsonReply &)
{
}

// See web/hooks.h.
void memory_extra_objects(JsonDocument &)
{
}

// See web/auth.h: the in-RAM store.
web_session::HashBackend auth_backend()
{
  return web_session::HashBackend{ram_read, ram_write, nullptr};
}

// See web/auth.h: the fixture adds no field.
void auth_extra(JsonDocument &)
{
}

// See web/auth.h: the fixture derives nothing from the password.
void auth_password_known(std::string_view)
{
}

} // namespace web
