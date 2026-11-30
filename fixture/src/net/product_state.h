#pragma once

// Product part of the net task (docs/contract.md, "Product headers"): no fields of its own, the hooks as no-ops.  Net
// task only.

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cstdint>

#include "net/product_status.h"

namespace net::internal
{

// No periodic PHY register read, no network shutdown request.
inline constexpr bool kPhyPeriodicRead = false;
inline constexpr bool kNetShutdown = false;

// The product's fields of the task state.
struct ProductCtx
{
};

// Copies the product's fields into the snapshot; `off`: the network is off.
inline void product_status_fill(ProductStatus &, const ProductCtx &, bool)
{
}

// Runs the product's address requests on every pass of the net task.
inline void volatile_step(uint32_t)
{
}
// Applies a product's binding again after the station restarted.
inline void volatile_reapply()
{
}
// Drops a product's binding when the saved settings changed.
inline void volatile_drop()
{
}
// True while a product's binding is in effect instead of the saved settings.
inline bool volatile_active()
{
  return false;
}
// True (once) when the saved settings are the address the product already bound.
inline bool om_bind_covers_saved()
{
  return false;
}
// True while the product keeps the interface without an address.
inline bool volatile_unbound()
{
  return false;
}

// The wait at the end of a net task pass.
inline void net_task_wait(uint32_t period_ms)
{
  vTaskDelay(pdMS_TO_TICKS(period_ms));
}

} // namespace net::internal
