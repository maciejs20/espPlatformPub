#pragma once

// Registration of the HTTP routes by the api_*.cpp files (internal to web/).  This header: the routes any product has;
// web/routes_product.h, included below: the product's routes, the whole registration in order (register_all_routes)
// and the route count.  API description: docs/api.md.  Each group declares its route count next to its function
// (k<Group>Routes); a route added to a group changes that number in the same change.

#include <esp_http_server.h>

#include <cstdint>

namespace web
{

void register_auth(httpd_handle_t server);     // /api/auth, /api/setup, /api/login, /api/logout, /api/password
                                               // (web/auth.h, since 0.9.30)
constexpr std::uint8_t kAuthRoutes = 5;
void register_system(httpd_handle_t server);   // /api/reboot, /api/logs
constexpr std::uint8_t kSystemRoutes = 2;
void register_time(httpd_handle_t server);     // POST /api/time/sync (web/api_time.h, since 0.12.0; optional)
constexpr std::uint8_t kTimeRoutes = 1;
void register_coredump(httpd_handle_t server); // /api/coredump (GET, DELETE)
constexpr std::uint8_t kCoredumpRoutes = 2;
void register_ota(httpd_handle_t server);      // /api/ota (only on a variant with OTA, board::kVariant.ota)
constexpr std::uint8_t kOtaRoutes = 1;
void register_memory(httpd_handle_t server);   // /api/memory, /api/memory/heap
constexpr std::uint8_t kMemoryRoutes = 2;
void register_ws_push(httpd_handle_t server);  // GET /api/ws, the status push (only with web::kWsPush.enabled,
                                               // before register_assets(); ws_push.h)
constexpr std::uint8_t kWsPushRoutes = 1;
void register_notify(httpd_handle_t server);  // the fault notifier: GET status and catalogue, POST settings and test;
                                               // paths from notify::kRoutes (only with notify/notify_product.h,
                                               // before register_assets(); docs/contract.md section 31)
#if __has_include("notify/notify_https_product.h")
constexpr std::uint8_t kNotifyRoutes = 5; // with the HTTPS channels: POST check (since 0.43.0)
#else
constexpr std::uint8_t kNotifyRoutes = 4;
#endif
void register_assets(httpd_handle_t server);   // web page files – registered LAST (pattern "/*")
constexpr std::uint8_t kAssetsRoutes = 1;

// Registers every route of the image in the product's order, the page files last; defined by the product.  Called once
// from the httpd start.
void register_all_routes(httpd_handle_t server);

} // namespace web

#include "web/routes_product.h"
