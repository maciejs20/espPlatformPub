#pragma once

// The fixture's HTTP routes and the route count of its image (docs/contract.md, "Hooks"); internal to web/.

#include <cstdint>

#include "web/routes.h"
#include "web/wifi_setup.h"

namespace web
{

void register_health(httpd_handle_t server); // GET /health/live
constexpr std::uint8_t kHealthRoutes = 1;

// Routes the server registers.
constexpr std::uint8_t kRouteCount =
    kHealthRoutes + kAuthRoutes + kSystemRoutes + kCoredumpRoutes + kOtaRoutes + kMemoryRoutes + kWifiSetupRoutes +
    kAssetsRoutes;

} // namespace web
