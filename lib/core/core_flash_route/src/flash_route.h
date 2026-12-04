#pragma once

// Route of one flash partition call (src/core/flash_io, op. 2026-12-04, Z-1014).  On plain ESP32 every flash
// operation disables the cache and ESP-IDF asserts when the calling task's stack is in PSRAM
// (esp_task_stack_is_sane_cache_disabled, spi_flash/cache_utils.c:56,127), reads included (esp_flash_read -> start()
// at esp_flash_api.c:972 -> spi1_start -> cache disable).  Such a call is handed to the flash I/O task, whose stack is
// internal.  On a board that needs no proxy (ESP32-S3, or no PSRAM stack) every call goes straight on.
//
// Pure functions without state: callable from any task and from an interrupt.

#include <cstdint>

namespace flash_route
{

// What the wrapper does with the call.
enum class Route : uint8_t
{
  Direct, // call the ESP-IDF function in the calling task
  Proxy,  // post it to the flash I/O task and wait for its result
  Refuse, // return ESP_ERR_INVALID_STATE without touching flash
};

// The facts the wrapper reads at the call.
struct Context
{
  bool proxy_board;    // the board's placement needs the proxy (board_model::flash_proxy)
  bool stack_external; // the calling task's stack pointer is in external RAM
  bool in_isr;         // called from an interrupt
  bool no_yield;       // interrupts masked (critical section) or the scheduler not running: the caller cannot block
  bool server_running; // the flash I/O task runs
};

// The route of a call in `c`: Direct on a board without the proxy and for every caller on an internal stack; for a
// caller on a PSRAM stack Refuse when it cannot block (interrupt, critical section) or the I/O task is not running,
// otherwise Proxy.
constexpr Route route(const Context &c)
{
  if (!c.proxy_board || !c.stack_external)
  {
    return Route::Direct;
  }
  if (c.in_isr || c.no_yield || !c.server_running)
  {
    return Route::Refuse;
  }
  return Route::Proxy;
}

} // namespace flash_route
